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
#include <sstream>

#include "render.h"

namespace ze {

// --- Display ---------------------------------------------------------------------

Display::~Display() {
  if (map_) munmap(map_, map_len_);
  if (fd_ >= 0) close(fd_);
}

bool Display::open(std::string& error) {
  const char* env = std::getenv("ZEROELEVEN_FB");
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

enum class Source { Other, Keyboard, Pad };

Source source_of(int fd) {
  constexpr int kBits = static_cast<int>(sizeof(unsigned long) * 8);
  unsigned long bits[KEY_MAX / kBits + 1] = {};
  if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits) < 0) return Source::Other;
  const auto has = [&bits](int code) { return (bits[code / kBits] >> (code % kBits) & 1) != 0; };
  if (has(KEY_ENTER) || has(KEY_A)) return Source::Keyboard;
  unsigned long axes[ABS_MAX / kBits + 1] = {};
  if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof axes), axes) < 0) axes[0] = 0;
  const bool moves = (axes[0] >> ABS_X & 1) || (axes[0] >> ABS_HAT0X & 1) || has(BTN_DPAD_UP);
  return moves && (has(BTN_GAMEPAD) || has(BTN_JOYSTICK)) ? Source::Pad : Source::Other;
}

Pad open_pad(int fd) {
  input_id id{};
  ioctl(fd, EVIOCGID, &id);
  Axis axes[Pad::kAxes];
  for (unsigned i = 0; i < Pad::kAxes; ++i) {
    input_absinfo a{};
    if (ioctl(fd, EVIOCGABS(i), &a) == 0) axes[i] = {a.value, a.minimum, a.maximum};
  }
  Pad pad;
  pad.start(id.vendor, id.product, axes);
  return pad;
}

constexpr struct {
  uint32_t button;
  unsigned code;
} kPadCodes[] = {
    {Pad::Up, key::kUp}, {Pad::Down, key::kDown}, {Pad::Left, key::kLeft}, {Pad::Right, key::kRight}, {Pad::South, key::kSouth},
    {Pad::East, key::kEast}, {Pad::West, key::kWest}, {Pad::North, key::kNorth}, {Pad::L1, key::kL1}, {Pad::R1, key::kR1},
    {Pad::L2, key::kL2}, {Pad::R2, key::kR2}, {Pad::Select, key::kSelect}, {Pad::Start, key::kStart}, {Pad::Twice, key::kTwice},
    {Pad::AimUp, key::kAimUp}, {Pad::AimDown, key::kAimDown}, {Pad::AimLeft, key::kAimLeft}, {Pad::AimRight, key::kAimRight}};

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
  const char* env = std::getenv("ZEROELEVEN_INPUT");  // tests write input_event structs to FIFOs, "pad:" before the path makes one a controller
  if (env && *env) {
    std::stringstream list(env);
    for (std::string path; std::getline(list, path, ',');) paths.push_back(path);
  } else if (DIR* dir = opendir("/dev/input")) {
    while (const dirent* e = readdir(dir))
      if (std::strncmp(e->d_name, "event", 5) == 0) paths.push_back(std::string("/dev/input/") + e->d_name);
    closedir(dir);
  }
  for (std::string path : paths) {
    const bool fake_pad = env && path.starts_with("pad:");
    if (fake_pad) path.erase(0, 4);
    if (std::any_of(devices_.begin(), devices_.end(), [&](const Device& d) { return d.path == path; })) continue;
    struct stat node{};
    if (stat(path.c_str(), &node) != 0) continue;
    if (const auto it = others_.find(path); it != others_.end() && it->second == node.st_ino) continue;  // opening some takes 50 ms
    int fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);  // writing: rumble
    if (fd < 0) fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) continue;
    const Source source = fake_pad ? Source::Pad : env ? Source::Keyboard : source_of(fd);
    if (source == Source::Other) {
      others_[path] = node.st_ino;
      close(fd);
      continue;
    }
    devices_.push_back({fd, 0, path, {}, source == Source::Pad, {}});
    if (source != Source::Pad) continue;
    Device& d = devices_.back();
    d.pad = open_pad(fd);
    char port[128] = {}, address[128] = {}, name[128] = {};
    ioctl(fd, EVIOCGPHYS(sizeof port - 1), port), ioctl(fd, EVIOCGUNIQ(sizeof address - 1), address), ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
    const std::string place = std::string(port) + "|" + address;
    const auto known = numbers_.find(place);
    const bool back = known != numbers_.end() && !pad(known->second);
    d.id = back ? known->second : ++pads_;
    if (place != "|") numbers_[place] = d.id;
    d.stops = 2, d.stop_at = now_ + .3;  // it may still shake from before
    std::fprintf(stderr, "zeroeleven: controller %d %s: %s, %s\n", d.id, back ? "is back" : "connected", name, place.c_str());
  }
}

void Keyboard::poll(double now, std::vector<Press>& pressed) {
  now_ = now;
  if (now - scanned_ > .5) {  // a keyboard or controller may have been connected
    scanned_ = now;
    scan();
  }
  tapped_.clear();
  for (size_t i = 0; i < devices_.size();) {
    Device& d = devices_[i];
    input_event ev{};
    ssize_t n;
    while ((n = read(d.fd, &ev, sizeof ev)) == static_cast<ssize_t>(sizeof ev)) {
      if (d.is_pad) {
        if (ev.type == EV_SYN && ev.code == SYN_DROPPED) d.pad = open_pad(d.fd);
        d.pad.event(ev.type, ev.code, ev.value);
        read_pad(d, now, pressed);
        continue;
      }
      if (ev.type == EV_SYN && ev.code == SYN_DROPPED) d.held.clear();
      if (ev.type != EV_KEY) continue;
      if (ev.value == 1 || (ev.value == 2 && is_arrow(ev.code))) pressed.push_back({ev.code, d.id});
      if (ev.value == 1) d.held.push_back(ev.code), tapped_.push_back({ev.code, d.id}), last_ = d.id;
      if (ev.value == 0) d.held.erase(std::remove(d.held.begin(), d.held.end(), ev.code), d.held.end());
    }
    if (n < 0 && errno == ENODEV) {  // unplugged
      if (d.is_pad) {
        calm_ = calm_ || now - shaken_ < 2;
        std::fprintf(stderr, "zeroeleven: controller %d is gone%s\n", d.id, calm_ ? ", no more rumble" : "");
      }
      close(d.fd);
      devices_.erase(devices_.begin() + static_cast<long>(i));
    } else {
      if (d.is_pad) read_pad(d, now, pressed);
      if (d.stops > 0 && now >= d.stop_at) --d.stops, d.stop_at = now + .2, shake(d, 0, 60);
      ++i;
    }
  }
}

// Turns the controller's buttons into key codes. Held directions repeat, like the arrow keys of a keyboard.
void Keyboard::read_pad(Device& d, double now, std::vector<Press>& pressed) {
  const uint32_t held = d.pad.held(now);
  bool direction = false;
  for (const auto& [button, code] : kPadCodes) {
    const auto at = std::find(d.held.begin(), d.held.end(), code);
    if (!(held & button)) {
      if (at != d.held.end()) d.held.erase(at);
      continue;
    }
    if (at == d.held.end()) {
      d.held.push_back(code);
      tapped_.push_back({code, d.id});
      pressed.push_back({code, d.id});
      last_ = d.id;
      if (is_arrow(code)) d.repeat = now + .4;
    } else if (is_arrow(code) && now >= d.repeat) {
      pressed.push_back({code, d.id});
      direction = true;
    }
  }
  if (direction) d.repeat = now + .12;
}

bool Keyboard::shake(Device& d, float force, int ms) {
  if (d.effect == -2) return false;
  ff_effect e{};
  e.type = FF_RUMBLE;
  e.id = static_cast<__s16>(d.effect);
  e.replay.length = static_cast<__u16>(ms);
  e.u.rumble.strong_magnitude = static_cast<__u16>(force * 65535);
  e.u.rumble.weak_magnitude = static_cast<__u16>(force * 40000);
  if (ioctl(d.fd, EVIOCSFF, &e) < 0) {
    d.effect = -2;
    return false;
  }
  d.effect = e.id;
  input_event go{};
  go.type = EV_FF, go.code = static_cast<__u16>(e.id), go.value = 1;
  if (write(d.fd, &go, sizeof go) < 0) d.effect = -2;
  return d.effect != -2;
}

// The driver starts a PlayStation controller's motors without an end and stops them with one more message. When that one
// gets lost the controller would shake on, so it is told to stop several times.
void Keyboard::rumble(int from, float force, int ms) {
  if (calm_) return;
  for (Device& d : devices_)
    if (d.is_pad && d.id == from && shake(d, force, ms)) d.stops = 4, d.stop_at = now_ + ms * .001 + .05, shaken_ = now_;
}

const Pad* Keyboard::pad(int from) const {
  for (const Device& d : devices_)
    if (d.is_pad && d.id == from) return &d.pad;
  return nullptr;
}

bool Keyboard::held(unsigned code, int from) const {
  if (std::any_of(tapped_.begin(), tapped_.end(), [=](const Press& p) { return p.code == code && p.from == from; })) return true;
  return std::any_of(devices_.begin(), devices_.end(),
                     [=](const Device& d) { return d.id == from && std::find(d.held.begin(), d.held.end(), code) != d.held.end(); });
}

bool Keyboard::held(unsigned code) const {
  return held(code, 0) || std::any_of(devices_.begin(), devices_.end(), [&](const Device& d) { return d.is_pad && held(code, d.id); });
}

}  // namespace ze
