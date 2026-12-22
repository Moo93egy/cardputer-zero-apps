#include "canvas.h"

#include <algorithm>

#include "font.h"

namespace cardping {

void Canvas::clear(uint16_t color) { std::fill(px_.begin(), px_.end(), color); }

void Canvas::pixel(int x, int y, uint16_t color) {
  if (x >= 0 && x < kScreenW && y >= 0 && y < kScreenH) px_[static_cast<size_t>(y) * kScreenW + x] = color;
}

void Canvas::rect(int x, int y, int w, int h, uint16_t color) {
  const int x1 = std::min(x + w, kScreenW), y1 = std::min(y + h, kScreenH);
  x = std::max(x, 0);
  if (x >= x1) return;
  for (int row = std::max(y, 0); row < y1; ++row) {
    auto line = px_.begin() + static_cast<long>(row) * kScreenW;
    std::fill(line + x, line + x1, color);
  }
}

void Canvas::circle(int cx, int cy, int r, uint16_t color) {
  for (int dy = -r; dy <= r; ++dy) {
    int dx = r;
    while (dx * dx + dy * dy > r * r + r) --dx;
    rect(cx - dx, cy + dy, 2 * dx + 1, 1, color);
  }
}

void Canvas::round_rect(int x, int y, int w, int h, int r, uint16_t fill, uint16_t border) {
  const auto shape = [&](int inset, uint16_t color) {
    const int rr = std::max(r - inset, 0);
    for (int row = inset; row < h - inset; ++row) {
      const int edge = std::min(row - inset, h - inset - 1 - row);
      int cut = 0;
      if (edge < rr) {
        const int dy = rr - edge;
        while ((rr - cut) * (rr - cut) + dy * dy > rr * rr + rr) ++cut;
      }
      rect(x + inset + cut, y + row, w - 2 * (inset + cut), 1, color);
    }
  };
  shape(0, border);
  if (fill != border) shape(1, fill);
}

void Canvas::text(int x, int y, const std::string& s, int size, uint16_t color) {
  for (char c : s) {
    if (c < 32 || c > 126) c = '?';
    const uint8_t* glyph = kFont[c - 32];
    for (int col = 0; col < 5; ++col) {
      for (int row = 0; row < 8; ++row) {
        if (glyph[col] >> row & 1) rect(x + col * size, y + row * size, size, size, color);
      }
    }
    x += 6 * size;
  }
}

void Canvas::centered(int y, const std::string& s, int size, uint16_t color) {
  // The last column of the last cell is blank, so leave it out to centre what is visible.
  text(std::max(0, (kScreenW - static_cast<int>(s.size()) * 6 * size + size) / 2), y, s, size, color);
}

}  // namespace cardping
