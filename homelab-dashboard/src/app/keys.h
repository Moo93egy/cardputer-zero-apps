#pragma once

// Key events and the Cardputer Zero keyboard map.
// The evdev code tables are adapted from ZeroFin (https://github.com/serginator/ZeroFin, MIT).

namespace labdash::app {

enum class Key { None, Up, Down, Left, Right, Enter, Esc, Tab, Backspace, PageUp, PageDown, Home, End, Char };

struct KeyEvent {
  Key key = Key::None;
  char ch = 0;
  bool repeat = false;
};

// The CP0 keyboard (TCA8418 matrix) sends its own codes for the sym layer; other keyboards send US codes.
enum class KeyLayout { Us, Cp0 };

KeyEvent map_evdev_key(unsigned code, bool shift, KeyLayout layout);

// On the CP0 the arrow keys are fn+F/X/Z/C. LabDash takes no text on its screens, so the plain letters
// work as arrows too, plus ; . , / like on the original Cardputer.
KeyEvent navigation_key(const KeyEvent& e);

namespace evdev {
constexpr unsigned kLeftShift = 42;
constexpr unsigned kRightShift = 54;
constexpr unsigned kSym = 383;
}  // namespace evdev

}  // namespace labdash::app
