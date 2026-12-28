// Device: LVGL Linux framebuffer display and evdev keyboards.
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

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

namespace zutty::platform {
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

class FbPlatform : public Platform {
 public:
  FbPlatform() {
    const char* env = std::getenv("ZUTTY_FB");
    std::error_code ec;
    fb_path_ = env && *env ? env : (std::filesystem::exists("/dev/fb_lcd", ec) ? "/dev/fb_lcd" : "/dev/fb0");
    disp_ = lv_linux_fbdev_create();
    if (!disp_ || lv_linux_fbdev_set_file(disp_, fb_path_.c_str()) != LV_RESULT_OK) {
      log::error("cannot open framebuffer %s", fb_path_.c_str());
      if (disp_) lv_display_delete(disp_);
      disp_ = nullptr;
    }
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
      else alt_ = value != 0;
      return;
    }
    if (code == ui::evdev::kCapsLock) {
      if (value == 1) caps_ = !caps_;
      return;
    }
    if (value == 0) return;  // release
    if (code == ui::evdev::kSpace && (shift_ || ctrl_alt_)) {  // switch the typing language
      if (value == 1) out.push_back(ui::KeyEvent{ui::Key::SwitchLanguage, 0, false, ctrl_, alt_});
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
    key.alt = alt_;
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
  bool alt_ = false;
};

}  // namespace

std::unique_ptr<Platform> create_platform() { return std::make_unique<FbPlatform>(); }

uint32_t tick_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint32_t>(ts.tv_sec * 1000ULL + ts.tv_nsec / 1000000ULL);
}

}  // namespace zutty::platform
