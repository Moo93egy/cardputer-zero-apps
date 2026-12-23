// One game controller, from its Linux input events to the few buttons the game uses. No device access here.
#pragma once

#include <cstdint>

namespace zk {

struct Axis {
  int value = 0, min = 0, max = 0;  // min == max: the controller does not have it
};

class Pad {
 public:
  enum Button : uint32_t { Up = 1, Down = 2, Left = 4, Right = 8, South = 16, East = 32, West = 64, Shoulder = 128, Start = 256 };
  enum class Style : uint8_t { Letters, Shapes, Nintendo };  // what is printed on the buttons

  static constexpr int kAxes = 18;  // ABS_X to ABS_HAT0Y

  void start(unsigned vendor, const Axis axes[kAxes]);
  void event(unsigned type, unsigned code, int value);  // as in struct input_event
  void clear() { buttons_ = shoulders_ = 0; }           // events were lost
  uint32_t held() const;
  Style style() const { return style_; }

 private:
  uint32_t button(unsigned code) const;
  float level(int axis) const;  // -1..1

  Axis axes_[kAxes];
  bool trigger_[kAxes] = {};
  unsigned vendor_ = 0;
  uint32_t buttons_ = 0;  // West is the left or the upper button: which code is which differs between drivers
  uint32_t shoulders_ = 0;
  Style style_ = Style::Letters;
};

}  // namespace zk
