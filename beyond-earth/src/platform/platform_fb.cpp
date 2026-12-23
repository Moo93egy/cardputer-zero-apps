// Device: LVGL Linux framebuffer display and evdev keyboards.
#include <dirent.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/log.h"
#include "platform/platform.h"

namespace beyond::platform {
namespace {

bool has_key(int fd, int code) {
  unsigned long bits[(KEY_MAX / (sizeof(unsigned long) * 8)) + 1] = {};
  if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits) < 0) return false;
  const int per = static_cast<int>(sizeof(unsigned long) * 8);
  return (bits[code / per] & (1UL << (code % per))) != 0;
}

ui::KeyLayout layout_of(int fd) {
  char name[64] = {};
  if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) > 0 && std::strstr(name, "tca8418") != nullptr) {
    return ui::KeyLayout::Cp0;
  }
  return has_key(fd, 383) ? ui::KeyLayout::Cp0 : ui::KeyLayout::Us;
}

// LVGL's own driver writes every finished piece straight to the screen, so a new screen can show half drawn.
// This one draws the whole picture in memory and copies the changed rows once it is complete.
class FbPresenter {
 public:
  ~FbPresenter() {
    if (map_ != MAP_FAILED) munmap(map_, size_);
    if (fd_ >= 0) close(fd_);
  }

  // false: a framebuffer this cannot write to; LVGL's driver stays in charge
  bool attach(lv_display_t* disp, const std::string& path) {
    fd_ = open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd_ < 0) return false;
    fb_var_screeninfo var{};
    fb_fix_screeninfo fix{};
    if (ioctl(fd_, FBIOGET_VSCREENINFO, &var) != 0 || ioctl(fd_, FBIOGET_FSCREENINFO, &fix) != 0) return false;
    if (var.bits_per_pixel != 16 && var.bits_per_pixel != 32) return false;
    bytes_ = var.bits_per_pixel / 8;
    width_ = lv_display_get_horizontal_resolution(disp);
    const int height = lv_display_get_vertical_resolution(disp);
    line_ = fix.line_length;
    start_ = static_cast<size_t>(var.yoffset) * line_ + static_cast<size_t>(var.xoffset) * bytes_;
    size_ = fix.smem_len;
    if (start_ + static_cast<size_t>(height - 1) * line_ + static_cast<size_t>(width_) * bytes_ > size_) return false;
    map_ = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    if (map_ == MAP_FAILED) return false;
    stride_ = lv_draw_buf_width_to_stride(static_cast<uint32_t>(width_), LV_COLOR_FORMAT_RGB565);
    picture_.resize(static_cast<size_t>(stride_) * static_cast<size_t>(height) + LV_DRAW_BUF_ALIGN);
    base_ = static_cast<uint8_t*>(lv_draw_buf_align(picture_.data(), LV_COLOR_FORMAT_RGB565));
    top_ = height;
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_user_data(disp, this);
    lv_display_set_buffers(disp, base_, nullptr, stride_ * static_cast<uint32_t>(height),
                           LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(disp, flush);
    return true;
  }

 private:
  static void flush(lv_display_t* disp, const lv_area_t* area, uint8_t*) {
    auto* self = static_cast<FbPresenter*>(lv_display_get_user_data(disp));
    self->top_ = std::min(self->top_, static_cast<int>(area->y1));
    self->bottom_ = std::max(self->bottom_, static_cast<int>(area->y2));
    if (lv_display_flush_is_last(disp)) {
      for (int y = self->top_; y <= self->bottom_; ++y) self->copy_row(y);
      self->top_ = lv_display_get_vertical_resolution(disp);
      self->bottom_ = -1;
    }
    lv_display_flush_ready(disp);
  }

  void copy_row(int y) {
    uint8_t* to = static_cast<uint8_t*>(map_) + start_ + static_cast<size_t>(y) * line_;
    const auto* from = reinterpret_cast<const uint16_t*>(base_ + static_cast<size_t>(y) * stride_);
    if (bytes_ == 2) {
      std::memcpy(to, from, static_cast<size_t>(width_) * 2);
      return;
    }
    auto* wide = reinterpret_cast<uint32_t*>(to);
    for (int x = 0; x < width_; ++x) {
      const uint32_t p = from[x], r = p >> 11, g = p >> 5 & 63, b = p & 31;
      wide[x] = 0xff000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
    }
  }

  int fd_ = -1;
  void* map_ = MAP_FAILED;
  size_t size_ = 0, start_ = 0, line_ = 0, bytes_ = 2;
  uint32_t stride_ = 0;
  int width_ = 0, top_ = 0, bottom_ = -1;
  std::vector<uint8_t> picture_;
  uint8_t* base_ = nullptr;
};

class FbPlatform : public Platform {
 public:
  FbPlatform() {
    const char* env = std::getenv("BEYOND_FB");
    std::error_code ec;
    fb_path_ = env && *env ? env : (std::filesystem::exists("/dev/fb_lcd", ec) ? "/dev/fb_lcd" : "/dev/fb0");
    disp_ = lv_linux_fbdev_create();
    if (!disp_ || lv_linux_fbdev_set_file(disp_, fb_path_.c_str()) != LV_RESULT_OK) {
      log::error("cannot open framebuffer %s", fb_path_.c_str());
      if (disp_) lv_display_delete(disp_);
      disp_ = nullptr;
    }
    if (disp_ && !presenter_.attach(disp_, fb_path_)) log::warn("unusual framebuffer: drawing directly");
    open_keyboards();
    last_rescan_ = tick_ms();
  }

  ~FbPlatform() override {
    for (int fd : fds_) close(fd);
  }

  lv_display_t* display() override { return disp_; }

  bool poll(std::vector<ui::KeyEvent>& out) override {
    // A USB keyboard plugged in later is picked up within a few seconds; an unplugged one
    // (read error ENODEV) is closed instead of being read in a busy loop.
    if (tick_ms() - last_rescan_ > 3000) {
      last_rescan_ = tick_ms();
      open_keyboards();
    }
    for (size_t i = 0; i < fds_.size();) {
      input_event ev{};
      bool gone = false;
      for (;;) {
        const ssize_t n = read(fds_[i], &ev, sizeof(ev));
        if (n == static_cast<ssize_t>(sizeof(ev))) {
          if (ev.type == EV_KEY) handle(ev.code, ev.value, layouts_[i], out);
          continue;
        }
        if (n < 0 && errno == ENODEV) gone = true;
        break;
      }
      if (gone) {
        log::info("keyboard %s removed", paths_[i].c_str());
        close(fds_[i]);
        fds_.erase(fds_.begin() + static_cast<long>(i));
        layouts_.erase(layouts_.begin() + static_cast<long>(i));
        paths_.erase(paths_.begin() + static_cast<long>(i));
      } else {
        ++i;
      }
    }
    return true;
  }

  bool snapshot(const std::string& path) override {
    const int fd = open(fb_path_.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    std::vector<uint16_t> px(static_cast<size_t>(kScreenW) * kScreenH);
    const ssize_t want = static_cast<ssize_t>(px.size() * 2);
    const ssize_t got = pread(fd, px.data(), static_cast<size_t>(want), 0);
    close(fd);
    if (got != want) return false;
    std::ofstream f(path, std::ios::binary);
    f << "P6\n" << kScreenW << " " << kScreenH << "\n255\n";
    for (uint16_t p : px) {
      const unsigned char rgb[3] = {static_cast<unsigned char>(((p >> 11) & 0x1f) * 255 / 31),
                                    static_cast<unsigned char>(((p >> 5) & 0x3f) * 255 / 63),
                                    static_cast<unsigned char>((p & 0x1f) * 255 / 31)};
      f.write(reinterpret_cast<const char*>(rgb), 3);
    }
    return static_cast<bool>(f);
  }

 private:
  FbPresenter presenter_;

  void open_keyboards() {
    DIR* dir = opendir("/dev/input");
    if (!dir) return;
    while (dirent* entry = readdir(dir)) {
      if (std::strncmp(entry->d_name, "event", 5) != 0) continue;
      const std::string path = std::string("/dev/input/") + entry->d_name;
      bool known = false;
      for (const auto& p : paths_) known = known || p == path;
      if (known) continue;
      const int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
      if (fd < 0) continue;
      if (has_key(fd, KEY_ENTER) || has_key(fd, KEY_A) || has_key(fd, KEY_ESC)) {
        fds_.push_back(fd);
        layouts_.push_back(layout_of(fd));
        paths_.push_back(path);
        log::info("keyboard: %s (%s layout)", path.c_str(), layouts_.back() == ui::KeyLayout::Cp0 ? "cp0" : "us");
      } else {
        close(fd);
      }
    }
    closedir(dir);
  }

  void handle(unsigned code, int value, ui::KeyLayout layout, std::vector<ui::KeyEvent>& out) {
    if (ui::is_shift_code(code)) {
      shift_ = value != 0;
      return;
    }
    if (ui::is_ctrl_alt_code(code)) {
      ctrl_alt_ = value != 0;
      if (code == ui::evdev::kLeftCtrl || code == ui::evdev::kRightCtrl) ctrl_ = value != 0;
      return;
    }
    if (code == ui::evdev::kCapsLock) {
      if (value == 1) caps_ = !caps_;
      return;
    }
    if (value == 0) return;  // release
    if (code == ui::evdev::kSpace && (shift_ || ctrl_alt_)) {  // switch the typing language
      if (value == 1) out.push_back(ui::KeyEvent{ui::Key::SwitchLanguage, 0, false});
      return;
    }
    ui::KeyEvent key = ui::map_evdev_key(code, shift_, layout);
    if (key.key == ui::Key::Char && caps_ && std::isalpha(static_cast<unsigned char>(key.ch))) {
      key.ch = shift_ ? static_cast<char>(std::tolower(static_cast<unsigned char>(key.ch)))
                      : static_cast<char>(std::toupper(static_cast<unsigned char>(key.ch)));
    }
    if (key.key == ui::Key::None) return;
    key.repeat = value == 2;
    key.ctrl = ctrl_;
    out.push_back(key);
  }

  lv_display_t* disp_ = nullptr;
  std::string fb_path_;
  std::vector<int> fds_;
  std::vector<ui::KeyLayout> layouts_;
  std::vector<std::string> paths_;
  uint32_t last_rescan_ = 0;
  bool shift_ = false;
  bool caps_ = false;
  bool ctrl_alt_ = false;
  bool ctrl_ = false;
};

}  // namespace

std::unique_ptr<Platform> create_platform() { return std::make_unique<FbPlatform>(); }

uint32_t tick_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint32_t>(ts.tv_sec * 1000ULL + ts.tv_nsec / 1000000ULL);
}

}  // namespace beyond::platform
