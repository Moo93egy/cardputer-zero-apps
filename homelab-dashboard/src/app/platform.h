#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "app/keys.h"
#include "lvgl.h"

namespace labdash::app {

constexpr int kScreenW = 320;
constexpr int kScreenH = 170;

// The display and the keyboard: SDL in the simulator, framebuffer + evdev on the device.
class Platform {
 public:
  virtual ~Platform() = default;
  virtual lv_display_t* display() = 0;
  // Appends new key events. Returns false when the window was closed.
  virtual bool poll(std::vector<KeyEvent>& out) = 0;
};

std::unique_ptr<Platform> create_platform();
uint32_t tick_ms();

// Writes the current screen as a PNG-compatible PPM (P6) file. Used for store screenshots.
bool save_screenshot(const std::string& path);

}  // namespace labdash::app
