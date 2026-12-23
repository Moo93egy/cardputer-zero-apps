// A 320x170 true-colour drawing surface with anti-aliased, sub-pixel positioned shapes. The display
// converts it to the panel's format at the end, so blending never loses precision.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "fonts.h"

namespace dirtduel {

constexpr int kScreenW = 320;
constexpr int kScreenH = 170;

using Color = uint32_t;  // 0xRRGGBB

Color mix(Color a, Color b, float t);  // t = 0 gives a

enum class Align { Left, Center, Right };

class Canvas {
 public:
  Canvas() : px_(static_cast<size_t>(kScreenW) * kScreenH) {}
  const Color* data() const { return px_.data(); }

  void clear(Color color);
  void copy(const Canvas& other) { px_ = other.px_; }
  void blend(int x, int y, Color color, float alpha);
  void rect(int x, int y, int w, int h, Color color, float alpha = 1);
  void round_rect(float x, float y, float w, float h, float r, Color color, float alpha = 1);
  void round_frame(float x, float y, float w, float h, float r, float width, Color color, float alpha = 1);
  void circle(float cx, float cy, float r, Color color, float alpha = 1);
  void ring(float cx, float cy, float r, float width, Color color, float alpha = 1);
  // A line with round ends.
  void line(float x0, float y0, float x1, float y1, float width, Color color, float alpha = 1);
  // A convex shape; the corners go clockwise on the screen.
  struct Point {
    float x, y;
  };
  void convex(const Point* corners, int count, Color color, float alpha = 1);
  void shift(int dx, int dy);  // moves the picture, for a shaking screen; the edges repeat
  Color* pixels() { return px_.data(); }
  // Light that is added to what is there: full strength up to the shape's edge, fading out over
  // `reach` pixels. With w = h = 0 it is a round glow.
  void glow(float x, float y, float w, float h, float r, float reach, Color color, float strength);
  // y is the top of the capital letters. Returns the width.
  float text(float x, float y, const std::string& s, const Font& font, Color color, Align align = Align::Left,
             float alpha = 1);

 private:
  template <typename Coverage>
  void shape(float x0, float y0, float x1, float y1, Color color, float alpha, Coverage coverage);
  std::vector<Color> px_;
};

float text_width(const std::string& s, const Font& font);

}  // namespace dirtduel
