#include "tv.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace tv {

// --- Frames ------------------------------------------------------------------------

bool Frames::make(int width, int height, bool share, bool plain) {
  drop();
  while (glGetError()) {}
  w = width, h = height, shared = share;
  for (Frame& f : all) {
    if (share) {
      if (!make_shared(f.shared, w, h, plain)) break;
    } else {
      glGenTextures(1, &f.shared.texture);
      glBindTexture(GL_TEXTURE_2D, f.shared.texture);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &f.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, f.shared.texture, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) break;
    if (&f != &all.back()) continue;
    if (glGetError() || !room_left()) break;
    // Mesa can hand over the bytes in the order of the screen.
    const char* extensions = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    blue_first_ = extensions && std::strstr(extensions, "GL_EXT_read_format_bgra");
    return true;
  }
  drop();
  return false;
}

void Frames::drop() {
  for (Frame& f : all) {
    if (f.fbo) glDeleteFramebuffers(1, &f.fbo);
    drop_shared(f.shared);
    f = {};
  }
}

void Frames::read(const Frame& f, uint8_t* to, size_t stride) {
  constexpr GLenum kBgra = 0x80E1;
  const size_t row = static_cast<size_t>(w) * 4;
  glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
  if (blue_first_ && stride == row) {
    glReadPixels(0, 0, w, h, kBgra, GL_UNSIGNED_BYTE, to);
    return;
  }
  rows_.resize(row * static_cast<size_t>(h));
  glReadPixels(0, 0, w, h, blue_first_ ? kBgra : GL_RGBA, GL_UNSIGNED_BYTE, rows_.data());
  for (int y = 0; y < h; ++y) {
    const uint8_t* from = &rows_[row * static_cast<size_t>(y)];
    uint8_t* line = to + stride * static_cast<size_t>(y);
    if (blue_first_) {
      std::memcpy(line, from, row);
      continue;
    }
    for (size_t x = 0; x < row; x += 4) line[x] = from[x + 2], line[x + 1] = from[x + 1], line[x + 2] = from[x], line[x + 3] = 255;
  }
}

// --- Finding the monitor -------------------------------------------------------------

namespace {

namespace fs = std::filesystem;

const char* env(const char* name, const char* other) {
  const char* e = std::getenv(name);
  return e && *e ? e : other;
}

// "card0-HDMI-A-1" of the first connected monitor. The tests point to another folder and connector.
bool find_monitor(std::string& card, std::string& connector) {
  const std::string kind = env("RETROZERO_CONNECTOR", "HDMI-A-");
  std::error_code ec;
  for (fs::directory_iterator it(env("RETROZERO_DRM_DIR", "/sys/class/drm"), ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    const size_t dash = name.find('-');
    if (name.rfind("card", 0) != 0 || dash == std::string::npos || name.compare(dash + 1, kind.size(), kind) != 0) continue;
    std::string status;
    std::ifstream(it->path() / "status") >> status;
    if (status != "connected") continue;
    card = "/dev/dri/" + name.substr(0, dash);
    connector = name.substr(dash + 1);
    return true;
  }
  return false;
}

std::vector<std::string> desktops() {
  const std::string folder = env("XDG_RUNTIME_DIR", ("/run/user/" + std::to_string(getuid())).c_str());
  std::vector<std::string> out;
  std::error_code ec, ec2;
  for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if (name.rfind("wayland-", 0) == 0 && fs::is_socket(it->status(ec2)) && access(it->path().c_str(), R_OK | W_OK) == 0) out.push_back(it->path().string());
  }
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace

bool Tv::plugged() {
  std::string card, connector;
  return find_monitor(card, connector);
}

void Tv::look(double now) {
  std::string card, connector;
  const bool there = find_monitor(card, connector);
  if (there && !connected_) since_ = now, retry_ = 0;
  connected_ = there;
  if (!there) {
    close();
    status_.clear();
    return;
  }
  if (out_ || now < retry_) return;
  retry_ = now + 5;
  std::string error;
  for (const std::string& socket : desktops())
    if ((out_ = open_wayland(socket, error))) break;
  // Plugging in a monitor starts the desktop, which takes a while. Taking the screen now would stop it from starting.
  const bool desktop_comes = access("/etc/systemd/system/display-manager.service", F_OK) == 0 && now - since_ < 20;
  if (!out_ && desktop_comes) {
    status_ = "HDMI: waiting for the desktop";
    return;
  }
  const std::string desktop = error;  // says more than the next one, which fails anyway while a desktop holds the monitor
  if (!out_) out_ = open_kms(card, connector, error);
  if (!out_) {
    if (!desktop.empty()) error = desktop;
    if (error != error_) std::fprintf(stderr, "tv: HDMI: %s\n", error.c_str());
    error_ = error;
    status_ = "HDMI: " + error;
    return;
  }
  measured_ = now + 5, shown_ = offered_ = slow_ = 0;  // the desktop may still be busy
  describe();
  std::fprintf(stderr, "tv: HDMI: %s\n", status_.c_str());
}

void Tv::describe() {
  status_ = std::to_string(out_->width()) + "x" + std::to_string(out_->height()) + ", " + out_->name() + speed_;
}

void Tv::measure(double now) {
  if (now < measured_) {
    shown_ = out_->seen, offered_ = 0;
    return;
  }
  if (now - measured_ < 3) return;
  const float rate = static_cast<float>((out_->seen - shown_) / (now - measured_)), wanted = static_cast<float>(offered_ / (now - measured_));
  measured_ = now, shown_ = out_->seen, offered_ = 0;
  if (wanted > 15 && rate < .7f * std::min(wanted, out_->refresh())) ++slow_;
  else slow_ = 0;
  if (slow_ >= 2 && out_->smaller()) slow_ = 0, measured_ = now + 1;
  // The settings are a menu, so they show how the last game went.
  if (wanted > 28 && std::fabs(wanted - before_) < 3) speed_ = ", " + std::to_string(std::lround(rate)) + " of " + std::to_string(std::lround(wanted)) + " pictures/s";
  before_ = wanted;
  describe();
  if (std::getenv("RETROZERO_FPS")) std::fprintf(stderr, "tv: HDMI: %s; now %.1f of %.1f\n", status_.c_str(), rate, wanted);
}

void Tv::poll(double now, bool wanted) {
  if (out_ && (!wanted || !out_->alive())) {
    if (wanted) std::fprintf(stderr, "tv: HDMI: the screen went away\n");
    close();
    retry_ = now + 2;
  }
  if (now - looked_ > 1.5) {
    looked_ = now;
    if (wanted) {
      look(now);
    } else {
      std::string a, b;
      connected_ = find_monitor(a, b);
      status_ = connected_ ? "HDMI monitor connected" : "";
    }
  }
  if (out_) measure(now);
}

void Tv::close() {
  frame_ = nullptr;
  out_.reset();
}

bool Tv::next() {
  frame_ = out_->next();
  return frame_ != nullptr;
}

void Tv::show() {
  out_->show(*frame_);
}

}  // namespace tv
