#include "app/theme.h"

namespace labdash::app {


Palette palette(bool dark) {
  if (dark) {
    return {lv_color_hex(0x0d1117), lv_color_hex(0x161b22), lv_color_hex(0x1f2937), lv_color_hex(0x58a6ff),
            lv_color_hex(0xe6edf3), lv_color_hex(0x8b949e), lv_color_hex(0x3fb950), lv_color_hex(0xd29922),
            lv_color_hex(0xf85149), lv_color_hex(0x6e7681), lv_color_hex(0x010409)};
  }
  return {lv_color_hex(0xf6f8fa), lv_color_hex(0xffffff), lv_color_hex(0xddf4ff), lv_color_hex(0x0969da),
          lv_color_hex(0x1f2328), lv_color_hex(0x656d76), lv_color_hex(0x1a7f37), lv_color_hex(0x9a6700),
          lv_color_hex(0xcf222e), lv_color_hex(0x8c959f), lv_color_hex(0xeaeef2)};
}

// LVGL only cuts with "..." when the height is fixed, so give the label exactly one line.
void one_line(lv_obj_t* l, int32_t width) {
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(l, width);
  lv_obj_set_height(l, lv_font_get_line_height(lv_obj_get_style_text_font(l, LV_PART_MAIN)));
}

lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h, lv_color_t bg, int radius) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, bg, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, radius, 0);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

}  // namespace labdash::app
