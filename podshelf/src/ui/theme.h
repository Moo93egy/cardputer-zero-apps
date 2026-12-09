#pragma once

#include "lvgl.h"

namespace podshelf::app {

constexpr int kScreenW = 320;
constexpr int kScreenH = 170;
constexpr int kHeaderH = 22;
constexpr int kFooterH = 16;

namespace color {
constexpr uint32_t kBg = 0x0E1116;
constexpr uint32_t kSurface = 0x1A1F27;
constexpr uint32_t kSelected = 0x2A3446;
constexpr uint32_t kAccent = 0xF4A23B;   // podcasts
constexpr uint32_t kAccent2 = 0x5EC2B7;  // Audiobookshelf
constexpr uint32_t kText = 0xEDEFF2;
constexpr uint32_t kDim = 0x8A94A3;
constexpr uint32_t kOk = 0x6BCB77;
constexpr uint32_t kError = 0xE5534B;
}  // namespace color

inline lv_color_t rgb(uint32_t hex) { return lv_color_hex(hex); }

}  // namespace podshelf::app
