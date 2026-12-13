#pragma once

// Colours and small LVGL helpers shared by the dashboard and the Services screens.
#include "lvgl.h"

namespace labdash::app {

struct Palette {
  lv_color_t bg, tile, tile_sel, border_sel, text, dim, ok, warn, down, unknown, header;
};

struct Fonts {
  const lv_font_t* small = nullptr;   // 12 px
  const lv_font_t* normal = nullptr;  // 13 px
  const lv_font_t* bold = nullptr;    // 13 px bold
  const lv_font_t* big = nullptr;     // 18 px bold
};

Palette palette(bool dark);

// LVGL only cuts with "..." when the height is fixed, so give the label exactly one line.
void one_line(lv_obj_t* l, int32_t width);

// A plain rectangle without LVGL's default theme.
lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h, lv_color_t bg, int radius = 0);

}  // namespace labdash::app
