// SPDX-License-Identifier: MIT
// Display and keyboard backends: framebuffer + evdev on the device, an SDL window on desktop,
// or headless (scripted keys, PNG screenshots) for tests and store screenshots.
#pragma once

#include "keys.h"

#include "lvgl.h"

#include <memory>
#include <string>
#include <vector>

namespace platform {

constexpr int kScreenWidth = 320;
constexpr int kScreenHeight = 170;

class Platform {
public:
    virtual ~Platform() = default;
    virtual lv_display_t* display() = 0;
    // Collects pending key events. Returns false when the app should quit (window closed).
    virtual bool poll(std::vector<KeyEvent>& out) = 0;
    // Saves the current screen as PNG. Returns false if unsupported.
    virtual bool screenshot(const std::string& path);
};

// Chooses the backend for this build. Headless mode is used on desktop when
// KEEZERO_SCRIPT is set (see README).
std::unique_ptr<Platform> create_platform();

// Writes 32-bit XRGB pixels to a PNG file.
bool write_png(const std::string& path, const uint32_t* pixels, int width, int height, int stride_px);

}  // namespace platform
