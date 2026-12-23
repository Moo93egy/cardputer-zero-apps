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
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace dirtduel {

// --- Display -----------------------------------------------------------------

Display::~Display() {
  if (map_) munmap(map_, map_len_);
  if (fd_ >= 0) close(fd_);
}

bool Display::open(std::string& error) {
  const char* env = std::getenv("DIRTDUEL_FB");
  // /dev/fb_lcd is the built-in screen; /dev/fb0 may be HDMI.
  const std::string path = env && *env ? env : access("/dev/fb_lcd", F_OK) == 0 ? "/dev/fb_lcd" : "/dev/fb0";
  fd_ = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
  if (fd_ < 0) {
    error = path + ": " + std::strerror(errno);
    return false;
  }
  fb_var_screeninfo var{};
  fb_fix_screeninfo fix{};
  struct stat st {};
  if (fstat(fd_, &st) == 0 && S_ISREG(st.st_mode)) {  // tests draw into a plain file
    width_ = kScreenW;
    height_ = kScreenH;
    bpp_ = 16;
    stride_ = kScreenW * 2;
    map_len_ = stride_ * kScreenH;
    if (ftruncate(fd_, static_cast<off_t>(map_len_)) != 0) return false;
  } else {
    if (ioctl(fd_, FBIOGET_VSCREENINFO, &var) != 0 || ioctl(fd_, FBIOGET_FSCREENINFO, &fix) != 0) {
      error = path + ": not a framebuffer";
      return false;
    }
    width_ = static_cast<int>(var.xres);
    height_ = static_cast<int>(var.yres);
    bpp_ = static_cast<int>(var.bits_per_pixel);
    stride_ = fix.line_length;
    map_len_ = fix.smem_len;
  }
  if ((bpp_ != 16 && bpp_ != 32) || map_len_ < stride_ * static_cast<size_t>(height_)) {
    error = path + ": unsupported screen format";
    return false;
  }
  void* p = mmap(nullptr, map_len_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
  if (p == MAP_FAILED) {
    error = path + ": " + std::strerror(errno);
    return false;
  }
  map_ = static_cast<uint8_t*>(p);
  std::memset(map_, 0, stride_ * static_cast<size_t>(height_));
  return true;
}

void Display::show(const Canvas& canvas) {
  const bool all = shown_.empty();
  if (all) shown_.resize(static_cast<size_t>(kScreenW) * kScreenH);
  const int w = std::min(width_, kScreenW), h = std::min(height_, kScreenH);
  const size_t left = static_cast<size_t>(width_ - w) / 2, top = static_cast<size_t>(height_ - h) / 2;
  for (int y = 0; y < h; ++y) {
    const Color* src = canvas.data() + static_cast<size_t>(y) * kScreenW;
    Color* old = shown_.data() + static_cast<size_t>(y) * kScreenW;
    if (!all && std::memcmp(src, old, kScreenW * sizeof(Color)) == 0) continue;
    std::memcpy(old, src, kScreenW * sizeof(Color));
    uint8_t* line = map_ + (top + static_cast<size_t>(y)) * stride_ + left * static_cast<size_t>(bpp_ / 8);
    if (bpp_ == 32) {
      uint32_t* dst = reinterpret_cast<uint32_t*>(line);
      for (int x = 0; x < w; ++x) dst[x] = 0xFF000000u | src[x];
    } else {
      // Ordered dithering: without it the dark gradients show steps in 16-bit colour.
      static constexpr uint32_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
      uint16_t* dst = reinterpret_cast<uint16_t*>(line);
      for (int x = 0; x < w; ++x) {
        const uint32_t d = kBayer[y & 3][x & 3], p = src[x];
        const uint32_t r = std::min((p >> 16 & 255) + d / 2, 255u), g = std::min((p >> 8 & 255) + d / 4, 255u),
                       b = std::min((p & 255) + d / 2, 255u);
        dst[x] = static_cast<uint16_t>((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3);
      }
    }
  }
}

// --- Keyboard ----------------------------------------------------------------

namespace {

bool has_key(int fd, int code) {
  constexpr int kBits = static_cast<int>(sizeof(unsigned long) * 8);
  unsigned long bits[KEY_MAX / kBits + 1] = {};
  if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits) < 0) return false;
  return (bits[code / kBits] >> (code % kBits) & 1) != 0;
}

ui::KeyLayout layout_of(int fd) {
  char name[64] = {};
  if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) > 0 && std::strstr(name, "tca8418")) return ui::KeyLayout::Cp0;
  return has_key(fd, 383) ? ui::KeyLayout::Cp0 : ui::KeyLayout::Us;
}

// 0 = up, 1 = down, 2 = left, 3 = right, -1 = another key. F X Z C are the arrow keys without fn.
int direction_key(const ui::KeyEvent& e) {
  switch (ui::translate_navigation_key(e).key) {
    case ui::Key::Up: return 0;
    case ui::Key::Down: return 1;
    case ui::Key::Left: return 2;
    case ui::Key::Right: return 3;
    default: return -1;
  }
}

}  // namespace

Keyboard::Keyboard() { scan(); }

Keyboard::~Keyboard() {
  for (Device& d : devices_) close(d.fd);
}

void Keyboard::scan() {
  std::vector<std::string> paths;
  const char* env = std::getenv("DIRTDUEL_INPUT");  // tests write input_event structs to a FIFO
  if (env && *env) {
    paths.push_back(env);
  } else if (DIR* dir = opendir("/dev/input")) {
    while (const dirent* e = readdir(dir)) {
      if (std::strncmp(e->d_name, "event", 5) == 0) paths.push_back(std::string("/dev/input/") + e->d_name);
    }
    closedir(dir);
  }
  for (const std::string& path : paths) {
    if (std::any_of(devices_.begin(), devices_.end(), [&](const Device& d) { return d.path == path; })) continue;
    const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) continue;
    if (env || has_key(fd, KEY_ENTER) || has_key(fd, KEY_A)) {
      devices_.push_back({fd, path, layout_of(fd), {}});
    } else {
      close(fd);
    }
  }
}

void Keyboard::handle(Device& d, unsigned code, int value, std::vector<ui::KeyEvent>& out) {
  if (ui::is_shift_code(code)) {
    shift_ = value != 0;
    return;
  }
  if (code == ui::evdev::kCapsLock) {
    if (value == 1) caps_ = !caps_;
    return;
  }
  if (value == 0) {
    for (auto& held : d.held) held.erase(std::remove(held.begin(), held.end(), code), held.end());
    return;
  }
  ui::KeyEvent key = ui::map_evdev_key(code, shift_, d.layout);
  if (key.key == ui::Key::None) return;
  if (caps_ && key.key == ui::Key::Char && std::isalpha(static_cast<unsigned char>(key.ch))) key.ch ^= 0x20;
  key.repeat = value == 2;
  if (const int side = direction_key(key); side >= 0 && value == 1) d.held[side].push_back(code);
  out.push_back(key);
}

void Keyboard::poll(uint32_t now_ms, std::vector<ui::KeyEvent>& out) {
  if (now_ms - last_scan_ > 3000) {  // a USB keyboard may have been plugged in
    last_scan_ = now_ms;
    scan();
  }
  for (size_t i = 0; i < devices_.size();) {
    Device& d = devices_[i];
    input_event ev{};
    ssize_t n;
    while ((n = read(d.fd, &ev, sizeof(ev))) == static_cast<ssize_t>(sizeof(ev))) {
      if (ev.type == EV_KEY) handle(d, ev.code, ev.value, out);
      if (ev.type == EV_SYN && ev.code == SYN_DROPPED) for (auto& held : d.held) held.clear();
    }
    if (n < 0 && errno == ENODEV) {  // unplugged
      close(d.fd);
      devices_.erase(devices_.begin() + static_cast<long>(i));
    } else {
      ++i;
    }
  }
}

void Keyboard::direction(int& x, int& y) const {
  bool held[4] = {};
  for (const Device& d : devices_) {
    for (int i = 0; i < 4; ++i) held[i] = held[i] || !d.held[i].empty();
  }
  x = static_cast<int>(held[3]) - static_cast<int>(held[2]);
  y = static_cast<int>(held[1]) - static_cast<int>(held[0]);
}

}  // namespace dirtduel
