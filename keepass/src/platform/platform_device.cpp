// SPDX-License-Identifier: MIT
// Device backend: Linux framebuffer (LCD) and evdev keyboards. Input handling follows
// ZeroFin's approach (MIT): keyboards are not grabbed, so the system still sees the long
// Esc press that returns to the launcher.
#include "platform.h"

#if !USE_DESKTOP

#include "src/drivers/display/fb/lv_linux_fbdev.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace platform {
namespace {

bool has_key(int fd, int code) {
    unsigned long bits[(KEY_MAX / (sizeof(unsigned long) * 8)) + 1] = {};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits) < 0) return false;
    const int per = static_cast<int>(sizeof(unsigned long) * 8);
    return (bits[code / per] >> (code % per)) & 1UL;
}

KeyLayout layout_of(int fd) {
    char name[64] = {};
    if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) > 0 && std::strstr(name, "tca8418")) return KeyLayout::Cp0;
    return has_key(fd, 383) ? KeyLayout::Cp0 : KeyLayout::Us;
}

class DevicePlatform : public Platform {
public:
    DevicePlatform() {
        const char* env = std::getenv("KEEZERO_FB");
        std::string fb = env && *env ? env : (std::filesystem::exists("/dev/fb_lcd") ? "/dev/fb_lcd" : "/dev/fb0");
        display_ = lv_linux_fbdev_create();
        if (display_ && lv_linux_fbdev_set_file(display_, fb.c_str()) != LV_RESULT_OK) {
            std::fprintf(stderr, "cannot open framebuffer %s\n", fb.c_str());
            lv_display_delete(display_);
            display_ = nullptr;
        }
        open_keyboards();
    }
    ~DevicePlatform() override {
        for (int fd : fds_) close(fd);
    }
    lv_display_t* display() override { return display_; }
    bool poll(std::vector<KeyEvent>& out) override {
        input_event ev{};
        for (std::size_t i = 0; i < fds_.size(); ++i) {
            while (read(fds_[i], &ev, sizeof(ev)) == static_cast<ssize_t>(sizeof(ev))) {
                if (ev.type == EV_KEY) handle(ev.code, ev.value, layouts_[i], out);
            }
        }
        return true;
    }

private:
    void open_keyboards() {
        DIR* dir = opendir("/dev/input");
        if (!dir) return;
        while (dirent* entry = readdir(dir)) {
            if (std::strncmp(entry->d_name, "event", 5) != 0) continue;
            const std::string path = std::string("/dev/input/") + entry->d_name;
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

    void handle(unsigned code, int value, KeyLayout layout, std::vector<KeyEvent>& out) {
        if (is_shift_code(code)) {
            shift_ = value != 0;
            return;
        }
        if (code == evdev::kCapsLock) {
            if (value == 1) caps_ = !caps_;
            return;
        }
        if (value == 0) return;
        KeyEvent key = map_evdev_key(code, shift_, layout);
        if (key.key == Key::Char && caps_) {
            const KeyEvent plain = map_evdev_key(code, false, layout);
            const KeyEvent upper = map_evdev_key(code, true, layout);
            if (plain.ch != upper.ch && std::isalpha(static_cast<unsigned char>(plain.ch))) key = shift_ ? plain : upper;
        }
        if (key.key == Key::None) return;
        key.repeat = value == 2;
        out.push_back(key);
    }

    lv_display_t* display_ = nullptr;
    std::vector<int> fds_;
    std::vector<KeyLayout> layouts_;
    bool shift_ = false;
    bool caps_ = false;
};

}  // namespace

std::unique_ptr<Platform> create_platform() { return std::make_unique<DevicePlatform>(); }

}  // namespace platform

#endif
