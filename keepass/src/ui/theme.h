// SPDX-License-Identifier: MIT
// Colours, fonts and the common screen frame (header, body, footer) for 320x170.
#pragma once

#include "lvgl.h"

#include <string>

namespace ui {

namespace color {
inline lv_color_t bg() { return lv_color_hex(0x0F1419); }
inline lv_color_t header() { return lv_color_hex(0x16212B); }
inline lv_color_t selected() { return lv_color_hex(0x1F4E57); }
inline lv_color_t accent() { return lv_color_hex(0x2BB3A3); }
inline lv_color_t text() { return lv_color_hex(0xE6EDF3); }
inline lv_color_t dim() { return lv_color_hex(0x8B98A5); }
inline lv_color_t danger() { return lv_color_hex(0xFF6B6B); }
inline lv_color_t warn() { return lv_color_hex(0xF0B429); }
inline lv_color_t digit() { return lv_color_hex(0x6CB6FF); }
inline lv_color_t symbol() { return lv_color_hex(0xF0A04B); }
}  // namespace color

struct Fonts {
    const lv_font_t* body = nullptr;     // 13 px
    const lv_font_t* bold = nullptr;     // 14 px bold
    const lv_font_t* small = nullptr;    // 11 px
    const lv_font_t* mono = nullptr;     // 13 px monospace
    const lv_font_t* mono_big = nullptr; // 20 px monospace
    const lv_font_t* huge = nullptr;     // 34 px monospace (TOTP codes)
    const lv_font_t* icons = nullptr;    // LVGL symbols
};

// Loads the bundled TTF fonts (falls back to built-in fonts) and sets the LVGL theme.
void init(lv_display_t* display);
const Fonts& fonts();
std::string asset_path(const std::string& relative);

constexpr int kHeaderH = 20;
constexpr int kFooterH = 15;
constexpr int kBodyH = 170 - kHeaderH - kFooterH;
constexpr int kRowH = 22;

struct Frame {
    lv_obj_t* screen = nullptr;
    lv_obj_t* title = nullptr;
    lv_obj_t* clock = nullptr;
    lv_obj_t* body = nullptr;
    lv_obj_t* footer = nullptr;
};

Frame make_frame(const std::string& title, const std::string& hints);
void update_clock(lv_obj_t* label);
lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t color, const std::string& text = {});

// A small label at the top right of every screen (e.g. "WEB" while the web console runs). "" hides it.
void set_badge(const std::string& text, lv_color_t color);

// Shows a short message above everything for `ms` milliseconds.
void toast(const std::string& text, lv_color_t color, uint32_t ms = 2200);

}  // namespace ui
