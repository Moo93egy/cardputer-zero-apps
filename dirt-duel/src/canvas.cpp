#include "canvas.h"

#include <algorithm>
#include <cmath>

namespace dirtduel {
namespace {

// Blends with a weight of 0..256, two channels at a time.
inline Color blend_px(Color under, Color over, uint32_t a) {
  const uint32_t rb = ((under & 0xFF00FF) * (256 - a) + (over & 0xFF00FF) * a) >> 8 & 0xFF00FF;
  const uint32_t g = ((under & 0x00FF00) * (256 - a) + (over & 0x00FF00) * a) >> 8 & 0x00FF00;
  return rb | g;
}

inline uint32_t weight(float alpha) { return static_cast<uint32_t>(std::clamp(alpha, 0.0f, 1.0f) * 256.0f + 0.5f); }

// Distance from a point to the edge of a rounded rectangle; negative inside.
inline float rounded_distance(float px, float py, float cx, float cy, float hw, float hh, float r) {
  const float dx = std::fabs(px - cx) - (hw - r), dy = std::fabs(py - cy) - (hh - r);
  if (dx <= 0 || dy <= 0) return std::max(dx, dy) - r;
  return std::sqrt(dx * dx + dy * dy) - r;
}

const Glyph* glyph_of(const Font& font, char c) {
  int i = static_cast<unsigned char>(c) - font.first;
  if (i < 0 || i >= font.count) i = '?' - font.first;
  return i >= 0 && i < font.count ? &font.glyphs[i] : nullptr;
}

}  // namespace

Color mix(Color a, Color b, float t) { return blend_px(a, b, weight(t)); }

void Canvas::clear(Color color) { std::fill(px_.begin(), px_.end(), color); }

void Canvas::blend(int x, int y, Color color, float alpha) {
  if (x < 0 || x >= kScreenW || y < 0 || y >= kScreenH) return;
  Color& p = px_[static_cast<size_t>(y) * kScreenW + static_cast<size_t>(x)];
  p = blend_px(p, color, weight(alpha));
}

void Canvas::rect(int x, int y, int w, int h, Color color, float alpha) {
  const int x1 = std::min(x + w, kScreenW), y1 = std::min(y + h, kScreenH);
  const uint32_t a = weight(alpha);
  x = std::max(x, 0);
  for (int row = std::max(y, 0); row < y1; ++row) {
    Color* line = px_.data() + static_cast<size_t>(row) * kScreenW;
    for (int col = x; col < x1; ++col) line[col] = blend_px(line[col], color, a);
  }
}

template <typename Coverage>
void Canvas::shape(float x0, float y0, float x1, float y1, Color color, float alpha, Coverage coverage) {
  const int left = std::max(static_cast<int>(std::floor(x0)), 0), top = std::max(static_cast<int>(std::floor(y0)), 0);
  const int right = std::min(static_cast<int>(std::ceil(x1)), kScreenW);
  const int bottom = std::min(static_cast<int>(std::ceil(y1)), kScreenH);
  for (int y = top; y < bottom; ++y) {
    Color* line = px_.data() + static_cast<size_t>(y) * kScreenW;
    for (int x = left; x < right; ++x) {
      const float c = coverage(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
      if (c > 0) line[x] = blend_px(line[x], color, weight(c * alpha));
    }
  }
}

void Canvas::round_rect(float x, float y, float w, float h, float r, Color color, float alpha) {
  const float cx = x + w / 2, cy = y + h / 2;
  shape(x - 1, y - 1, x + w + 1, y + h + 1, color, alpha, [=](float px, float py) {
    return std::min(0.5f - rounded_distance(px, py, cx, cy, w / 2, h / 2, r), 1.0f);
  });
}

void Canvas::round_frame(float x, float y, float w, float h, float r, float width, Color color, float alpha) {
  const float cx = x + w / 2, cy = y + h / 2;
  shape(x - 1, y - 1, x + w + 1, y + h + 1, color, alpha, [=](float px, float py) {
    const float d = rounded_distance(px, py, cx, cy, w / 2, h / 2, r);
    return std::min({0.5f - d, d + width + 0.5f, 1.0f});
  });
}

void Canvas::circle(float cx, float cy, float r, Color color, float alpha) {
  round_rect(cx - r, cy - r, 2 * r, 2 * r, r, color, alpha);
}

void Canvas::ring(float cx, float cy, float r, float width, Color color, float alpha) {
  round_frame(cx - r, cy - r, 2 * r, 2 * r, r, width, color, alpha);
}

void Canvas::line(float x0, float y0, float x1, float y1, float width, Color color, float alpha) {
  const float dx = x1 - x0, dy = y1 - y0, len2 = std::max(dx * dx + dy * dy, 1e-6f), r = width / 2;
  shape(std::min(x0, x1) - r - 1, std::min(y0, y1) - r - 1, std::max(x0, x1) + r + 1, std::max(y0, y1) + r + 1, color,
        alpha, [=](float px, float py) {
          const float t = std::clamp(((px - x0) * dx + (py - y0) * dy) / len2, 0.0f, 1.0f);
          const float ex = px - x0 - t * dx, ey = py - y0 - t * dy;
          return std::min(r + 0.5f - std::sqrt(ex * ex + ey * ey), 1.0f);
        });
}

void Canvas::convex(const Point* p, int count, Color color, float alpha) {
  struct Edge {
    float nx, ny, d;
  } e[8];
  count = std::min(count, 8);
  float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
  for (int i = 0; i < count; ++i) {
    const Point a = p[i], b = p[(i + 1) % count];
    const float len = std::max(std::hypot(b.x - a.x, b.y - a.y), 1e-6f);
    e[i] = {-(b.y - a.y) / len, (b.x - a.x) / len, 0};  // points inside when the corners go clockwise
    e[i].d = e[i].nx * a.x + e[i].ny * a.y;
    x0 = std::min(x0, a.x), y0 = std::min(y0, a.y), x1 = std::max(x1, a.x), y1 = std::max(y1, a.y);
  }
  shape(x0 - 1, y0 - 1, x1 + 1, y1 + 1, color, alpha, [&e, count](float px, float py) {
    float c = 1;
    for (int i = 0; i < count; ++i) c = std::min(c, e[i].nx * px + e[i].ny * py - e[i].d + 0.5f);
    return c;
  });
}

void Canvas::shift(int dx, int dy) {
  if (!dx && !dy) return;
  const std::vector<Color> old = px_;
  for (int y = 0; y < kScreenH; ++y) {
    const int sy = std::clamp(y - dy, 0, kScreenH - 1);
    for (int x = 0; x < kScreenW; ++x) {
      px_[static_cast<size_t>(y) * kScreenW + static_cast<size_t>(x)] =
          old[static_cast<size_t>(sy) * kScreenW + static_cast<size_t>(std::clamp(x - dx, 0, kScreenW - 1))];
    }
  }
}

void Canvas::glow(float x, float y, float w, float h, float r, float reach, Color color, float strength) {
  const float cx = x + w / 2, cy = y + h / 2;
  const uint32_t cr = color >> 16 & 255, cg = color >> 8 & 255, cb = color & 255;
  const int left = std::max(static_cast<int>(x - reach), 0), top = std::max(static_cast<int>(y - reach), 0);
  const int right = std::min(static_cast<int>(x + w + reach) + 1, kScreenW);
  const int bottom = std::min(static_cast<int>(y + h + reach) + 1, kScreenH);
  for (int row = top; row < bottom; ++row) {
    Color* line = px_.data() + static_cast<size_t>(row) * kScreenW;
    for (int col = left; col < right; ++col) {
      const float d = rounded_distance(static_cast<float>(col) + 0.5f, static_cast<float>(row) + 0.5f, cx, cy, w / 2,
                                       h / 2, r);
      const float t = 1.0f - std::max(d, 0.0f) / reach;
      if (t <= 0) continue;
      const uint32_t a = weight(t * t * strength);
      const Color p = line[col];
      line[col] = std::min((p >> 16 & 255) + (cr * a >> 8), 255u) << 16 |
                  std::min((p >> 8 & 255) + (cg * a >> 8), 255u) << 8 | std::min((p & 255) + (cb * a >> 8), 255u);
    }
  }
}

float text_width(const std::string& s, const Font& font) {
  int w = 0;
  for (char c : s) {
    if (const Glyph* g = glyph_of(font, c)) w += g->advance;
  }
  return static_cast<float>(w) / 16.0f;
}

float Canvas::text(float x, float y, const std::string& s, const Font& font, Color color, Align align, float alpha) {
  const float width = text_width(s, font);
  if (align == Align::Center) x -= width / 2;
  if (align == Align::Right) x -= width;
  const int baseline = static_cast<int>(std::lround(y)) + font.cap_height;
  float pen = x;
  for (char c : s) {
    const Glyph* g = glyph_of(font, c);
    if (!g) continue;
    const int gx = static_cast<int>(std::lround(pen)) + g->x, gy = baseline + g->y;
    const uint8_t* src = font.data + g->offset;
    for (int row = 0; row < g->h; ++row) {
      for (int col = 0; col < g->w; ++col, ++src) {
        if (*src) blend(gx + col, gy + row, color, static_cast<float>(*src) / 255.0f * alpha);
      }
    }
    pen += static_cast<float>(g->advance) / 16.0f;
  }
  return width;
}

}  // namespace dirtduel
