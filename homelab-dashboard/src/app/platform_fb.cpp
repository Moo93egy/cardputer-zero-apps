// Device: LVGL Linux framebuffer display and evdev keyboards (the built-in one and any USB keyboard).
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "app/platform.h"

namespace labdash::app {
namespace {

bool has_key(int fd, int code) {
  unsigned long bits[(KEY_MAX / (sizeof(unsigned long) * 8)) + 1] = {};
  if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits) < 0) return false;
  const int per = static_cast<int>(sizeof(unsigned long) * 8);
  return (bits[code / per] & (1UL << (code % per))) != 0;
}

KeyLayout layout_of(int fd) {
  char name[64] = {};
  if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) > 0 && std::strstr(name, "tca8418") != nullptr) {
    return KeyLayout::Cp0;
  }
  return has_key(fd, static_cast<int>(evdev::kSym)) ? KeyLayout::Cp0 : KeyLayout::Us;
}

class FbPlatform : public Platform {
 public:
  FbPlatform() {
    const char* env = std::getenv("LABDASH_FB");
    const std::string fb =
        env && *env ? env : (std::filesystem::exists("/dev/fb_lcd") ? "/dev/fb_lcd" : "/dev/fb0");
    disp_ = lv_linux_fbdev_create();
    if (!disp_ || lv_linux_fbdev_set_file(disp_, fb.c_str()) != LV_RESULT_OK) {
      std::fprintf(stderr, "cannot open framebuffer %s\n", fb.c_str());
    }
    open_keyboards();
  }

  ~FbPlatform() override {
    for (int fd : fds_) close(fd);
  }

  lv_display_t* display() override { return disp_; }

  bool poll(std::vector<KeyEvent>& out) override {
    for (size_t i = 0; i < fds_.size(); ++i) {
      input_event ev{};
      while (read(fds_[i], &ev, sizeof(ev)) == static_cast<ssize_t>(sizeof(ev))) {
        if (ev.type != EV_KEY) continue;
        if (ev.code == evdev::kLeftShift || ev.code == evdev::kRightShift) {
          shift_ = ev.value != 0;
          continue;
        }
        if (ev.value == 0) continue;  // release
        KeyEvent k = map_evdev_key(ev.code, shift_, layouts_[i]);
        if (k.key == Key::None) continue;
        k.repeat = ev.value == 2;
        out.push_back(k);
      }
    }
    return true;
  }

 private:
  void open_keyboards() {
    DIR* dir = opendir("/dev/input");
    if (!dir) return;
    while (dirent* e = readdir(dir)) {
      if (std::strncmp(e->d_name, "event", 5) != 0) continue;
      const std::string path = std::string("/dev/input/") + e->d_name;
      const int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
      if (fd < 0) continue;
      if (has_key(fd, KEY_ENTER) || has_key(fd, KEY_A) || has_key(fd, KEY_ESC)) {
        fds_.push_back(fd);
        layouts_.push_back(layout_of(fd));
      } else {
        close(fd);
      }
    }
    closedir(dir);
  }

  lv_display_t* disp_ = nullptr;
  std::vector<int> fds_;
  std::vector<KeyLayout> layouts_;
  bool shift_ = false;
};

}  // namespace

std::unique_ptr<Platform> create_platform() { return std::make_unique<FbPlatform>(); }

}  // namespace labdash::app
