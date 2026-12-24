// One game controller, from its Linux input events to the few buttons the game uses. No device access here.
#pragma once

#include <cstdint>

namespace zk {

struct Axis {
  int value = 0, min = 0, max = 0;  // min == max: the controller does not have it
};

// Where a key comes from: all keyboards together, or one of the controllers, which count from 1 in the order they were
// connected. A controller that is connected again gets a new number.
constexpr int kNoSource = -2, kLastUsed = -1, kKeyboards = 0;

struct Press {
  unsigned code;
  int source;
};

class Pad {
 public:
  enum Button : uint32_t {
    Up = 1, Down = 2, Left = 4, Right = 8, South = 16, East = 32, West = 64, North = 128, L1 = 256, R1 = 512, L2 = 1024, R2 = 2048,
    Select = 4096, Start = 8192,
    Twice = 1 << 14,  // a direction was tapped twice and is still held
    AimUp = 1 << 15, AimDown = 1 << 16, AimLeft = 1 << 17, AimRight = 1 << 18  // the right stick
  };
  enum class Style : uint8_t { Letters, Shapes, Nintendo, Retro };  // what is printed on the buttons

  static constexpr int kAxes = 18;  // ABS_X to ABS_HAT0Y

  void start(unsigned vendor, unsigned product, const Axis axes[kAxes]);
  void event(unsigned type, unsigned code, int value);  // as in struct input_event
  uint32_t held() const;
  uint32_t held(double now);  // also Twice, on controllers with few buttons
  // The left stick, -1..1, y up; nothing near the middle, where worn sticks rest.
  void stick(float& x, float& y) const;
  Style style() const { return style_; }

 private:
  uint32_t button(unsigned code) const;
  float level(int axis) const;  // -1..1

  Axis axes_[kAxes];
  bool trigger_[kAxes] = {};
  unsigned vendor_ = 0, product_ = 0;
  uint32_t buttons_ = 0;
  Style style_ = Style::Letters;
  uint32_t way_ = 0, last_way_ = 0;  // the direction held, and the one before
  double tapped_ = -1;               // when the last direction began
  bool twice_ = false;
};

// A controller that is connected now
struct Controller {
  int source;
  const Pad* pad;
};

}  // namespace zk
