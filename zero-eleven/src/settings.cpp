#include "settings.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <sstream>

#include "render.h"

namespace ze {
namespace {

constexpr int kMinutes[] = {2, 3, 5, 7, 10, 15}, kChanges[] = {3, 5, 7};

template <size_t N>
std::string pick(const std::array<const char*, N>& words, int i) { return words[static_cast<size_t>(i)]; }

std::string on_off(int i) { return i ? "On" : "Off"; }
std::string tenths(int i) { return i ? std::to_string(i * 10) + "%" : "Off"; }
std::string plus(int i) { return i > 0 ? "+" + std::to_string(i) : std::to_string(i); }

const Choice kChoices[] = {
    {"kind", "Match", &Settings::kind, 0, 1, [](int i) { return pick<2>({"Full match", "Penalties only"}, i); }},
    {"level", "Computer", &Settings::level, 0, 2, [](int i) { return pick<3>({"Easy", "Normal", "Hard"}, i); }},
    {"length", "Each half", &Settings::length, 0, 5, [](int i) { return std::to_string(kMinutes[i]) + " min"; }},
    {"ending", "If it is level", &Settings::ending, 0, 3, [](int i) { return pick<4>({"Draw", "Penalties", "Golden goal", "Extra time"}, i); }},
    {"weather", "Time", &Settings::daytime, 0, 1, [](int i) { return pick<2>({"Day", "Night"}, i); }},
    {"rain", "Weather", &Settings::rain, 0, 1, [](int i) { return pick<2>({"Dry", "Rain"}, i); }},
    {"stadium", "Stadium", &Settings::stadium, 0, kStadiums - 1, [](int i) { return std::string(stadium_name(i)); }},
    {"shirts", "Shirts", &Settings::shirts, 0, 4, [](int i) { return pick<5>({"Automatic", "Home, home", "Home, away", "Away, home", "Away, away"}, i); }},
    {"cards", "Cards", &Settings::cards, 0, 1, on_off},
    {"offside", "Offside", &Settings::offside, 0, 1, on_off},
    {"form", "Form of the day", &Settings::form, 0, 1, on_off},
    {"changes", "Substitutions", &Settings::changes, 0, 2, [](int i) { return std::to_string(kChanges[i]); }},
    {"exercise", "Exercise", &Settings::exercise, 0, 3, [](int i) { return pick<4>({"Free play", "Free kicks", "Corners", "Penalties"}, i); }},
    {"opponents", "Opponents", &Settings::opponents, 0, 1, [](int i) { return pick<2>({"Goalkeeper", "Whole team"}, i); }},
    {"camera", "Camera", &Settings::camera, 0, 5, [](int i) { return pick<6>({"TV", "High", "Wide", "Close", "Low", "Corner"}, i); }},
    {"zoom", "Zoom", &Settings::zoom, -3, 3, plus},
    {"height", "Camera height", &Settings::height, -3, 3, plus},
    {"players", "Players", &Settings::players, 0, 2, [](int i) { return pick<3>({"Large", "Medium", "Small"}, i); }},
    {"map", "Map", &Settings::map, 0, 1, on_off},
    {"names", "Names", &Settings::names, 0, 1, on_off},
    {"score", "Score and clock", &Settings::score, 0, 1, on_off},
    {"orders", "Strategies", &Settings::orders, 0, 1, on_off},
    {"speed", "Game speed", &Settings::speed, -2, 2, [](int i) { return std::to_string(100 + 10 * i) + "%"; }},
    {"manual", "Change player", &Settings::manual, 0, 1, [](int i) { return pick<2>({"Automatic", "By hand"}, i); }},
    {"sound", "Sound", &Settings::sound, 0, 1, on_off},
    {"effects", "Effects", &Settings::effects, 0, 10, tenths},
    {"crowd", "Goal cheers", &Settings::crowd, 0, 10, tenths},
    {"tv", "HDMI picture", &Settings::tv, 0, 1, [](int i) { return pick<2>({"Off", "Automatic"}, i); }},
    {"tv_sound", "HDMI sound", &Settings::tv_sound, 0, 1, [](int i) { return pick<2>({"Zero", "Monitor"}, i); }},
    {"rumble", "Rumble", &Settings::rumble, 0, 1, on_off},
};

}  // namespace

const Choice& choice(int Settings::*value) {
  for (const Choice& c : kChoices)
    if (c.value == value) return c;
  return kChoices[0];
}

int Settings::half() const { return 60 * kMinutes[length]; }
int Settings::most_changes() const { return kChanges[changes]; }

Sheet Settings::sheet(int number) const {
  const auto found = sheets.find(number);
  return found != sheets.end() ? found->second : best_sheet(kTeams[number]);
}

void Settings::keep(int number, const Sheet& s) {
  const Sheet best = best_sheet(kTeams[number]);
  if (std::memcmp(&s, &best, sizeof s) == 0) sheets.erase(number);
  else sheets[number] = s;
}

std::string Settings::save() const {
  std::ostringstream out;
  out << "team " << team << "\nrival " << rival << "\n";
  for (const Choice& c : kChoices) out << c.key << " " << this->*c.value << "\n";
  for (const auto& [number, s] : sheets) {
    int8_t bytes[kSheetBytes];
    std::memcpy(bytes, &s, sizeof bytes);
    for (int i = 0; i < kSheetBytes; ++i) out << "plan" << number * 1000 + i << " " << static_cast<int>(bytes[i]) << "\n";
  }
  for (int i = 0; i < kStyles; ++i) out << "preset" << i << " " << preset[i] << "\nown" << i << " " << to_number(own[i]) << "\n";
  return out.str() + cup.save();
}

void Settings::load(const std::string& text) {
  std::istringstream in(text);
  std::string name;
  int value = 0;
  cup = {};
  while (in >> name >> value) {
    cup.load(name, value);
    if (name == "team" && value >= 0 && value < kTeamCount) team = value;
    if (name == "rival" && value >= 0 && value < kTeamCount) rival = value;
    if (name == "weather" && value == 2) value = 0, rain = 1;  // as version 0.2 has written it
    for (const Choice& c : kChoices)
      if (name == c.key && value >= c.low && value <= c.high) this->*c.value = value;
    if (name.rfind("plan", 0) == 0 && name.size() <= 9 && name.size() > 4 && name.find_first_not_of("0123456789", 4) == std::string::npos) {
      const int n = std::stoi(name.substr(4)), number = n / 1000, i = n % 1000;
      if (number < kTeamCount && i < kSheetBytes) reinterpret_cast<int8_t*>(&sheets[number])[i] = static_cast<int8_t>(std::clamp(value, -128, 127));
    }
    for (int i = 0; i < kStyles; ++i) {
      if (name == "preset" + std::to_string(i) && value >= 0 && value <= kOwn) preset[i] = value;
      if (name == "own" + std::to_string(i) && value >= 0) own[i] = to_buttons(value);
    }
  }
  if (rival == team) rival = (team + 1) % kTeamCount;
  for (auto it = sheets.begin(); it != sheets.end();) it = valid(it->second) ? std::next(it) : sheets.erase(it);
  cup.check();
}

}  // namespace ze
