#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "lvgl.h"
#include "platform/keys.h"

namespace esp32flasher::platform {

constexpr int kScreenW = 320;
constexpr int kScreenH = 170;

class Platform {
 public:
  virtual ~Platform() = default;
  virtual lv_display_t* display() = 0;
  // Reads pending input. Returns false when the app should quit (window closed).
  virtual bool poll(std::vector<ui::KeyEvent>& out) = 0;
  // Writes the current screen to a PPM file (simulator screenshots and tests).
  virtual bool snapshot(const std::string& path) { (void)path; return false; }
};

// SDL window in the simulator, framebuffer + evdev on the device.
std::unique_ptr<Platform> create_platform();

uint32_t tick_ms();

}  // namespace esp32flasher::platform
