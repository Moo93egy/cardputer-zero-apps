#include "buttons.h"

namespace ze {
namespace {

using enum Action;
constexpr const char* kNames[kStyles][kButtonCount] = {
    {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "View"},
    {"Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2", "Select"},
    {"B", "A", "Y", "X", "L", "R", "ZL", "ZR", "Minus"},
    {"B", "A", "Y", "X", "L", "R", "L2", "R2", "Select"},
};
constexpr Buttons kLayouts[kPresets] = {
    {Pass, Shoot, High, Through, Change, Sprint, Close, Sprint, Orders},
    {Pass, High, Shoot, Through, Change, Sprint, Close, Sprint, Orders},
    {Pass, Shoot, High, High, Sprint, Sprint, Sprint, Sprint, Orders},
};

}  // namespace

const char* action_name(Action a) {
  constexpr const char* names[] = {"Pass", "Shoot", "High ball", "Through ball", "Sprint", "Change player", "Close control", "Strategies"};
  return names[static_cast<int>(a)];
}

const char* button_name(int style, int button) { return kNames[style][button]; }

const char* style_name(int style) {
  constexpr const char* names[] = {"Xbox style", "PlayStation", "Nintendo", "NES and SNES style"};
  return names[style];
}

const char* preset_name(int preset) {
  constexpr const char* names[] = {"Standard", "Shoot on the left", "Simple", "My own"};
  return names[preset];
}

Buttons preset(int style, int number) {
  Buttons b = kLayouts[number];
  if (style == kRetroStyle) b[kMinus] = High;  // the NES one has only two other buttons
  return b;
}

void assign(Buttons& b, int button, Action a) {
  const Action before = b[static_cast<size_t>(button)];
  if (before == a) return;
  for (Action& other : b)
    if (other == a) {
      other = before;
      break;
    }
  b[static_cast<size_t>(button)] = a;
}

std::string buttons_for(const Buttons& b, int style, Action a) {
  std::string out;
  for (int i = 0; i < kButtonCount; ++i)
    if (b[static_cast<size_t>(i)] == a && !(style == kRetroStyle && (i == kL2 || i == kR2))) out += (out.empty() ? "" : ", ") + std::string(kNames[style][i]);
  return out.empty() ? "-" : out;
}

std::string button_for(const Buttons& b, int style, Action a) {
  if (style == kRetroStyle && b[kMinus] == a) return kNames[style][kMinus];
  for (int i = 0; i < kButtonCount; ++i)
    if (b[static_cast<size_t>(i)] == a) return kNames[style][i];
  return "-";
}

int to_number(const Buttons& b) {
  int n = 0;
  for (const Action a : b) n = n * 8 + static_cast<int>(a);
  return n;
}

Buttons to_buttons(int number) {
  Buttons b;
  for (size_t i = b.size(); i-- > 0; number /= 8) b[i] = static_cast<Action>(number & 7);
  return b;
}

}  // namespace ze
