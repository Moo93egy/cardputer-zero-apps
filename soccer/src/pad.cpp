#include "pad.h"

#include <linux/input.h>

#include <cmath>
#include <initializer_list>

namespace zk {

void Pad::start(unsigned vendor, const Axis axes[kAxes]) {
  *this = {};
  vendor_ = vendor;
  style_ = vendor == 0x054c ? Style::Shapes : vendor == 0x057e || vendor == 0x0583 ? Style::Nintendo : Style::Letters;
  for (int i = 0; i < kAxes; ++i) axes_[i] = axes[i];
  // Analogue shoulder buttons rest at one end. On other controllers the same axes are the right stick, which rests in the middle.
  for (const int i : {ABS_Z, ABS_RZ, ABS_GAS, ABS_BRAKE}) trigger_[i] = axes_[i].max > axes_[i].min && level(i) < -.8f;
}

uint32_t Pad::button(unsigned code) const {
  switch (code) {
    case BTN_SOUTH: return South;
    case BTN_EAST: return East;
    case BTN_C: case BTN_NORTH: case BTN_WEST: return West;
    case BTN_Z: case BTN_TL: case BTN_TR: case BTN_TL2: case BTN_TR2: return Shoulder;
    case BTN_START: return Start;
    case BTN_DPAD_UP: return Up;
    case BTN_DPAD_DOWN: return Down;
    case BTN_DPAD_LEFT: return Left;
    case BTN_DPAD_RIGHT: return Right;
    // Simple USB controllers only number their buttons: 1 top, 2 right, 3 bottom, 4 left. Some makers count differently.
    case BTN_TRIGGER: return vendor_ == 0x0583 ? East : West;
    case BTN_THUMB: return vendor_ == 0x046d || vendor_ == 0x0583 ? South : East;
    case BTN_THUMB2: return vendor_ == 0x046d ? East : vendor_ == 0x0583 ? West : South;
    case BTN_TOP: return West;
    case BTN_TOP2: case BTN_PINKIE: case BTN_BASE: case BTN_BASE2: return Shoulder;
    case BTN_BASE4: return Start;
    default: return 0;
  }
}

void Pad::event(unsigned type, unsigned code, int value) {
  if (type == EV_ABS && code < kAxes) axes_[code].value = value;
  if (type != EV_KEY || value > 1) return;
  const uint32_t b = button(code);
  if (b == Shoulder) {  // several buttons with one meaning: held while any of them is
    const uint32_t bit = 1u << (code & 31);
    shoulders_ = value ? shoulders_ | bit : shoulders_ & ~bit;
    buttons_ = shoulders_ ? buttons_ | Shoulder : buttons_ & ~static_cast<uint32_t>(Shoulder);
  } else {
    buttons_ = value ? buttons_ | b : buttons_ & ~b;
  }
}

float Pad::level(int i) const {
  const Axis& a = axes_[i];
  if (a.max <= a.min) return 0;
  return 2 * static_cast<float>(a.value - a.min) / static_cast<float>(a.max - a.min) - 1;
}

uint32_t Pad::held() const {
  uint32_t out = buttons_;
  for (const int i : {ABS_Z, ABS_RZ, ABS_GAS, ABS_BRAKE})
    if (trigger_[i] && level(i) > .3f) out |= Shoulder;
  const auto direction = [&out](float x, float y) {
    const float far = std::hypot(x, y);
    if (far < .4f) return;
    if (x > .38f * far) out |= Right;  // eight directions of the same size
    if (x < -.38f * far) out |= Left;
    if (y > .38f * far) out |= Down;
    if (y < -.38f * far) out |= Up;
  };
  direction(level(ABS_X), level(ABS_Y));
  direction(level(ABS_HAT0X), level(ABS_HAT0Y));
  return out;
}

}  // namespace zk
