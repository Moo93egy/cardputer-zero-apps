#pragma once

#include <string>

#include "lvgl.h"

namespace podshelf::app {

constexpr int kScreenW = 320;
constexpr int kScreenH = 170;
constexpr int kHeaderH = 22;
constexpr int kFooterH = 18;

namespace color {
constexpr uint32_t kBg = 0x0E1116;
constexpr uint32_t kSurface = 0x1A1F27;
constexpr uint32_t kSelected = 0x2A3446;
constexpr uint32_t kTrack = 0x2E3644;    // progress bar tracks, borders
constexpr uint32_t kKeycap = 0x3A4558;   // key hint chips
constexpr uint32_t kAccent = 0xF4A23B;   // podcasts
constexpr uint32_t kAccent2 = 0x5EC2B7;  // Audiobookshelf
constexpr uint32_t kText = 0xEDEFF2;
constexpr uint32_t kDim = 0x8A94A3;
constexpr uint32_t kOk = 0x6BCB77;
constexpr uint32_t kError = 0xE5534B;
}  // namespace color

inline lv_color_t rgb(uint32_t hex) { return lv_color_hex(hex); }

// A stable colour for a cover tile, picked from the title, so each show or book keeps its colour.
uint32_t tile_color(const std::string& seed);

// Root tabs, switched with Left/Right (Z/C on the Cardputer).
enum Tab { kTabListen = 0, kTabPodcasts = 1, kTabBooks = 2, kTabSettings = 3, kTabCount = 4 };

}  // namespace podshelf::app
