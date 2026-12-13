#include <chrono>
#include <cstdio>

#include "app/platform.h"

namespace labdash::app {

uint32_t tick_ms() {
  static const auto start = std::chrono::steady_clock::now();
  return static_cast<uint32_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

bool save_screenshot(const std::string& path) {
  lv_obj_t* scr = lv_screen_active();
  lv_draw_buf_t* buf = lv_snapshot_take(scr, LV_COLOR_FORMAT_RGB888);
  if (!buf) return false;
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) {
    lv_draw_buf_destroy(buf);
    return false;
  }
  const uint32_t w = buf->header.w, h = buf->header.h, stride = buf->header.stride;
  std::fprintf(f, "P6\n%u %u\n255\n", w, h);
  for (uint32_t y = 0; y < h; ++y) {
    const uint8_t* row = buf->data + y * stride;
    for (uint32_t x = 0; x < w; ++x) {
      const uint8_t px[3] = {row[x * 3 + 2], row[x * 3 + 1], row[x * 3]};  // LVGL RGB888 is BGR in memory
      std::fwrite(px, 1, 3, f);
    }
  }
  std::fclose(f);
  lv_draw_buf_destroy(buf);
  return true;
}

}  // namespace labdash::app
