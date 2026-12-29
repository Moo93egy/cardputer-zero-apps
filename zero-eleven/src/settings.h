// Everything a person can set: what the match is like, what is shown and heard, and the line-ups of the teams.
#pragma once

#include <map>
#include <string>

#include "buttons.h"
#include "cup.h"
#include "teams.h"

namespace ze {

struct Settings {
  int team = 2, rival = 16;  // Egypt against Portugal
  // The match
  int kind = 0;              // 1: only a penalty shoot-out
  int level = 0, length = 1, ending = 2;
  int daytime = 0, rain = 0, stadium = 0, shirts = 0;
  int cards = 1, offside = 1, form = 1, changes = 1;
  int exercise = 0, opponents = 0;  // training
  // The picture
  int camera = 0, zoom = 0, height = 0, players = 0;
  int map = 1, names = 1, score = 1, orders = 1;
  // Playing and hearing
  int speed = 0, manual = 0;
  int sound = 1, effects = 8, crowd = 8;
  int tv = 1, tv_sound = 1;  // use a connected HDMI monitor, and its speakers
  int rumble = 1;
  // For each style of controller
  int preset[kStyles] = {};
  Buttons own[kStyles] = {ze::preset(0, 0), ze::preset(1, 0), ze::preset(2, 0), ze::preset(3, 0)};
  Buttons buttons(int style) const { return preset[style] == kOwn ? own[style] : ze::preset(style, preset[style]); }
  std::map<int, Sheet> sheets;  // of the teams somebody has set up
  Cup cup;                      // the one that is being played

  Sheet sheet(int number) const;                // of this team: the kept one, or its best eleven
  void keep(int number, const Sheet& sheet);
  int weather() const { return daytime + 2 * rain; }  // see Weather in render.h
  int half() const;                             // seconds
  int most_changes() const;
  std::string save() const;
  void load(const std::string& text);           // ignores what it does not understand
};

// One line in a menu: a number in the settings, its limits and its words.
struct Choice {
  const char* key;    // in the settings file
  const char* label;
  int Settings::*value;
  int low, high;
  std::string (*words)(int);
};
const Choice& choice(int Settings::*value);

}  // namespace ze
