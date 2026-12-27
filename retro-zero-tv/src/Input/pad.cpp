#include "pad.h"

#include <linux/input.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace pads {

namespace {
// USB copies of the NES and SNES controllers come with many different names, but they have a cross that counts as a stick
// and nothing like the extra direction switch ("hat") of modern controllers.
bool is_retro(unsigned vendor, unsigned product, const Axis& hat) {
  if (vendor == 0x0583) return product == 0x2060;  // Buffalo's SNES controller
  for (const unsigned known : {0x045e, 0x046d, 0x054c, 0x057e})
    if (vendor == known) return false;
  return hat.max <= hat.min;
}
}  // namespace

void Pad::start(unsigned vendor, unsigned product, const Axis axes[kAxes]) {
  *this = {};
  vendor_ = vendor, product_ = product;
  style_ = is_retro(vendor, product, axes[ABS_HAT0X]) ? Style::Retro : vendor == 0x054c ? Style::Shapes : vendor == 0x057e || vendor == 0x0583 ? Style::Nintendo : Style::Letters;
  for (int i = 0; i < kAxes; ++i) axes_[i] = axes[i];
  // Until its first report arrives, the kernel says 0 for everything. With 0..255 that would be far up and left.
  for (const int i : {ABS_X, ABS_Y, ABS_RX, ABS_RY})
    if (axes_[i].value == 0 && axes_[i].min == 0) axes_[i].value = (axes_[i].max + 1) / 2;
  // Analogue shoulder buttons rest at one end. On other controllers the same axes are the right stick, which rests in the middle.
  for (const int i : {ABS_Z, ABS_RZ, ABS_GAS, ABS_BRAKE}) trigger_[i] = axes_[i].max > axes_[i].min && level(i) < -.8f;
}

uint32_t Pad::button(unsigned code) const {
  // A PlayStation 3 controller without its own driver: Select, sticks, Start, directions, shoulders, shapes from the top.
  if (vendor_ == 0x054c && product_ == 0x0268 && code >= BTN_JOYSTICK && code < BTN_JOYSTICK + 16) {
    constexpr uint32_t kButtons[16] = {0,        0,        0,        Start,    Up,   Right, Down,  Left,
                                       L2,       R2,       L1,       R1,       North, East,  South, West};
    return kButtons[code - BTN_JOYSTICK];
  }
  // Xbox drivers and most others call the left button X, which has the code of "north"; Sony's and Nintendo's go by the place.
  const bool places = vendor_ == 0x054c || vendor_ == 0x057e;
  const bool logitech = vendor_ == 0x046d, buffalo = vendor_ == 0x0583;
  switch (code) {
    case BTN_SOUTH: return South;
    case BTN_EAST: return East;
    case BTN_NORTH: return places ? North : West;
    case BTN_WEST: return places ? West : North;
    case BTN_TL: return L1;
    case BTN_Z: case BTN_TR: return R1;
    case BTN_TL2: return L2;
    case BTN_TR2: return R2;
    case BTN_SELECT: return Select;
    case BTN_START: return Start;
    case BTN_DPAD_UP: return Up;
    case BTN_DPAD_DOWN: return Down;
    case BTN_DPAD_LEFT: return Left;
    case BTN_DPAD_RIGHT: return Right;
    // Simple USB controllers only number their buttons: 1 top, 2 right, 3 bottom, 4 left. Some makers count differently.
    case BTN_TRIGGER: return buffalo ? East : logitech ? West : North;
    case BTN_THUMB: return logitech || buffalo ? South : East;
    case BTN_THUMB2: return logitech ? East : buffalo ? North : South;
    case BTN_TOP: return logitech ? North : West;
    case BTN_TOP2: return L1;
    case BTN_PINKIE: return R1;
    case BTN_BASE: return buffalo ? Select : L2;
    case BTN_BASE2: return buffalo ? Start : R2;
    case BTN_BASE3: return Select;
    case BTN_BASE4: return Start;
    default: return 0;
  }
}

void Pad::event(unsigned type, unsigned code, int value) {
  if (type == EV_ABS && code < kAxes) axes_[code].value = value;
  if (type != EV_KEY || value > 1) return;
  const uint32_t b = button(code);
  buttons_ = value ? buttons_ | b : buttons_ & ~b;
}

float Pad::level(int i) const {
  const Axis& a = axes_[i];
  if (a.max <= a.min) return 0;
  return 2 * static_cast<float>(a.value - a.min) / static_cast<float>(a.max - a.min) - 1;
}

void Pad::rest(float& x, float& y) {
  const float far = std::hypot(x, y);
  const float k = far < .2f ? 0 : 1 / std::max(far, .85f);  // not every stick reaches the end
  x *= k, y *= k;
}

void Pad::stick(float& x, float& y) const {
  if (style_ == Style::Retro) return void(x = y = 0);  // its cross
  x = level(ABS_X), y = -level(ABS_Y);
  rest(x, y);
}

void Pad::right_stick(float& x, float& y) const {
  x = y = 0;
  if (style_ == Style::Retro) return;
  if (axes_[ABS_RX].max > axes_[ABS_RX].min) x = level(ABS_RX), y = -level(ABS_RY);
  else if (!trigger_[ABS_Z] && !trigger_[ABS_RZ]) x = level(ABS_Z), y = -level(ABS_RZ);
  rest(x, y);
}

uint32_t Pad::held(bool stick) const {
  uint32_t out = buttons_;
  const auto trigger = [this](int a, int b) { return (trigger_[a] && level(a) > .3f) || (trigger_[b] && level(b) > .3f); };
  if (trigger(ABS_Z, ABS_BRAKE)) out |= L2;
  if (trigger(ABS_RZ, ABS_GAS)) out |= R2;
  // Eight directions of the same size
  const auto direction = [&out](float x, float y, float least, uint32_t up, uint32_t down, uint32_t left, uint32_t right) {
    const float far = std::hypot(x, y);
    if (far < least) return;
    if (x > .38f * far) out |= right;
    if (x < -.38f * far) out |= left;
    if (y > .38f * far) out |= down;
    if (y < -.38f * far) out |= up;
  };
  if (stick || style_ == Style::Retro) direction(level(ABS_X), level(ABS_Y), .4f, Up, Down, Left, Right);
  direction(level(ABS_HAT0X), level(ABS_HAT0Y), .4f, Up, Down, Left, Right);
  if (style_ == Style::Retro) return out;
  if (axes_[ABS_RX].max > axes_[ABS_RX].min) direction(level(ABS_RX), level(ABS_RY), .65f, AimUp, AimDown, AimLeft, AimRight);
  else if (!trigger_[ABS_Z] && !trigger_[ABS_RZ]) direction(level(ABS_Z), level(ABS_RZ), .65f, AimUp, AimDown, AimLeft, AimRight);
  return out;
}

}  // namespace pads
