// SPDX-License-Identifier: MIT
// Keyboard events, independent of where they come from (evdev on the device, SDL on desktop).
#pragma once

#include <cstdint>

namespace platform {

enum class Key {
    None,
    Up,
    Down,
    Left,
    Right,
    Enter,
    Esc,
    Tab,
    Backspace,
    Delete,
    Home,
    End,
    PageUp,
    PageDown,
    Char,  // printable ASCII in KeyEvent::ch
};

struct KeyEvent {
    Key key = Key::None;
    char ch = 0;
    bool repeat = false;
};

// Linux evdev codes we need, so the keymap builds on any host.
namespace evdev {
constexpr unsigned kLeftShift = 42;
constexpr unsigned kRightShift = 54;
constexpr unsigned kCapsLock = 58;
}  // namespace evdev

inline bool is_shift_code(unsigned code) { return code == evdev::kLeftShift || code == evdev::kRightShift; }

// The Cardputer Zero keyboard (TCA8418 matrix) sends its own codes for the sym layer.
enum class KeyLayout { Us, Cp0 };

KeyEvent map_evdev_key(unsigned code, bool shift, KeyLayout layout = KeyLayout::Us);

// F X Z C act as Up, Down, Left, Right in screens without text input, so lists work without Fn.
KeyEvent navigation_key(const KeyEvent& event);

}  // namespace platform
