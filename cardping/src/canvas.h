// A 320x170 RGB565 drawing surface with the few primitives and the 6x8 font the original game uses.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cardping {

constexpr int kScreenW = 320;
constexpr int kScreenH = 170;

constexpr uint16_t kBlack = 0x0000;
constexpr uint16_t kWhite = 0xFFFF;
constexpr uint16_t kRed = 0xF800;
constexpr uint16_t kNet = 0x7BEF;

class Canvas {
 public:
  Canvas() : px_(static_cast<size_t>(kScreenW) * kScreenH) {}
  const uint16_t* data() const { return px_.data(); }

  void clear(uint16_t color);
  void pixel(int x, int y, uint16_t color);
  void rect(int x, int y, int w, int h, uint16_t color);
  void circle(int cx, int cy, int r, uint16_t color);
  void round_rect(int x, int y, int w, int h, int r, uint16_t fill, uint16_t border);
  // Printable ASCII; anything else is drawn as '?'. `size` scales the 6x8 cell.
  void text(int x, int y, const std::string& s, int size = 1, uint16_t color = kWhite);
  void centered(int y, const std::string& s, int size = 1, uint16_t color = kWhite);

 private:
  std::vector<uint16_t> px_;
};

}  // namespace cardping
