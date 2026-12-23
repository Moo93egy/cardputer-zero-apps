#pragma once
// What the buttons of a controller do: presets, and the player's own choice.
#include <array>
#include <string>

namespace zk {

enum class Action : unsigned char { Pass, Shoot, High, Through, Sprint, Change, Close, None };
constexpr int kActions = 7;  // without None
const char* action_name(Action a);

// The buttons by their place. The order is that of the key codes from key::kSouth on.
enum Button { kBottom, kRight, kLeft, kTop, kL1, kR1, kL2, kR2, kMinus, kButtonCount };

using Buttons = std::array<Action, kButtonCount>;

// Styles as in Pad::Style: what is printed on the buttons.
constexpr int kStyles = 4, kRetroStyle = 3;
const char* button_name(int style, int button);
const char* style_name(int style);

constexpr int kPresets = 3, kOwn = kPresets;  // kOwn: chosen button by button
const char* preset_name(int preset);
Buttons preset(int style, int number);

// Gives a button to an action. The button that had the action takes over what this one did, so nothing gets lost.
void assign(Buttons& b, int button, Action a);
// "A" or "RB, RT"; "-" without a button.
std::string buttons_for(const Buttons& b, int style, Action a);
// The one to show where there is little room. On copies of the NES controller that must be one it has.
std::string button_for(const Buttons& b, int style, Action a);

// One number for the settings file
int to_number(const Buttons& b);
Buttons to_buttons(int number);

}  // namespace zk
