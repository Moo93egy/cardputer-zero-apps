#include "device.h"

#include <dirent.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#include "render.h"

namespace zk {

// --- Display ---------------------------------------------------------------------

Display::~Display() {
  if (map_) munmap(map_, map_len_);
  if (fd_ >= 0) close(fd_);
}

bool Display::open(std::string& error) {
  const char* env = std::getenv("ZEROKICK_FB");
  // /dev/fb_lcd is the built-in screen; /dev/fb0 may be HDMI.
  const std::string path = env && *env ? env : access("/dev/fb_lcd", F_OK) == 0 ? "/dev/fb_lcd" : "/dev/fb0";
  fd_ = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
  if (fd_ < 0) {
    error = path + ": " + std::strerror(errno);
    return false;
  }
  int bits = 16;
  struct stat st {};
  if (fstat(fd_, &st) == 0 && S_ISREG(st.st_mode)) {  // tests draw into a plain file
    width_ = kScreenW;
    height_ = kScreenH;
    stride_ = kScreenW * 2;
    map_len_ = stride_ * kScreenH;
    if (ftruncate(fd_, static_cast<off_t>(map_len_)) != 0) return false;
  } else {
    fb_var_screeninfo var{};
    fb_fix_screeninfo fix{};
    if (ioctl(fd_, FBIOGET_VSCREENINFO, &var) != 0 || ioctl(fd_, FBIOGET_FSCREENINFO, &fix) != 0) {
      error = path + ": not a framebuffer";
      return false;
    }
    width_ = static_cast<int>(var.xres);
    height_ = static_cast<int>(var.yres);
    bits = static_cast<int>(var.bits_per_pixel);
    stride_ = fix.line_length;
    map_len_ = fix.smem_len;
  }
  bytes_ = bits / 8;
  if ((bits != 16 && bits != 32) || map_len_ < stride_ * static_cast<size_t>(height_)) {
    error = path + ": unsupported screen format";
    return false;
  }
  void* p = mmap(nullptr, map_len_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
  if (p == MAP_FAILED) {
    error = path + ": " + std::strerror(errno);
    return false;
  }
  map_ = static_cast<uint8_t*>(p);
  clear();
  return true;
}

void Display::clear() {
  if (map_) std::memset(map_, 0, stride_ * static_cast<size_t>(height_));
}

void Display::show(const std::vector<uint16_t>& picture) {
  const int w = std::min(width_, kScreenW), h = std::min(height_, kScreenH);
  const size_t left = static_cast<size_t>(width_ - w) / 2, top = static_cast<size_t>(height_ - h) / 2;
  for (int y = 0; y < h; ++y) {
    const uint16_t* from = &picture[static_cast<size_t>(kScreenH - 1 - y) * kScreenW];
    uint8_t* line = map_ + (top + static_cast<size_t>(y)) * stride_ + left * static_cast<size_t>(bytes_);
    if (bytes_ == 2) {
      std::memcpy(line, from, static_cast<size_t>(w) * 2);
    } else {
      auto* to = reinterpret_cast<uint32_t*>(line);
      for (int x = 0; x < w; ++x) to[x] = 0xFF000000u | (from[x] >> 11) << 19 | (from[x] >> 5 & 63u) << 10 | (from[x] & 31u) << 3;
    }
  }
}

// --- Keyboard --------------------------------------------------------------------

namespace {

bool is_keyboard(int fd) {
  constexpr int kBits = static_cast<int>(sizeof(unsigned long) * 8);
  unsigned long bits[KEY_MAX / kBits + 1] = {};
  if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits) < 0) return false;
  const auto has = [&bits](int code) { return (bits[code / kBits] >> (code % kBits) & 1) != 0; };
  return has(KEY_ENTER) || has(KEY_A);
}

bool is_arrow(unsigned code) {
  for (const unsigned k : {key::kF, key::kZ, key::kX, key::kC, key::kUp, key::kLeft, key::kRight, key::kDown})
    if (code == k) return true;
  return false;
}

}  // namespace

Keyboard::Keyboard() { scan(); }

Keyboard::~Keyboard() {
  for (const Device& d : devices_) close(d.fd);
}

void Keyboard::scan() {
  std::vector<std::string> paths;
  const char* env = std::getenv("ZEROKICK_INPUT");  // tests write input_event structs to a FIFO
  if (env && *env) {
    paths.push_back(env);
  } else if (DIR* dir = opendir("/dev/input")) {
    while (const dirent* e = readdir(dir))
      if (std::strncmp(e->d_name, "event", 5) == 0) paths.push_back(std::string("/dev/input/") + e->d_name);
    closedir(dir);
  }
  for (const std::string& path : paths) {
    if (std::any_of(devices_.begin(), devices_.end(), [&](const Device& d) { return d.path == path; })) continue;
    const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) continue;
    if (env || is_keyboard(fd)) devices_.push_back({fd, path, {}});
    else close(fd);
  }
}

void Keyboard::poll(double now, std::vector<unsigned>& pressed) {
  if (now - scanned_ > 3) {  // a USB keyboard may have been plugged in
    scanned_ = now;
    scan();
  }
  tapped_.clear();
  for (size_t i = 0; i < devices_.size();) {
    Device& d = devices_[i];
    input_event ev{};
    ssize_t n;
    while ((n = read(d.fd, &ev, sizeof ev)) == static_cast<ssize_t>(sizeof ev)) {
      if (ev.type == EV_SYN && ev.code == SYN_DROPPED) d.held.clear();
      if (ev.type != EV_KEY) continue;
      if (ev.value == 1 || (ev.value == 2 && is_arrow(ev.code))) pressed.push_back(ev.code);
      if (ev.value == 1) d.held.push_back(ev.code), tapped_.push_back(ev.code);
      if (ev.value == 0) d.held.erase(std::remove(d.held.begin(), d.held.end(), ev.code), d.held.end());
    }
    if (n < 0 && errno == ENODEV) {  // unplugged
      close(d.fd);
      devices_.erase(devices_.begin() + static_cast<long>(i));
    } else {
      ++i;
    }
  }
}

bool Keyboard::held(unsigned code) const {
  if (std::find(tapped_.begin(), tapped_.end(), code) != tapped_.end()) return true;
  return std::any_of(devices_.begin(), devices_.end(),
                     [code](const Device& d) { return std::find(d.held.begin(), d.held.end(), code) != d.held.end(); });
}

}  // namespace zk
