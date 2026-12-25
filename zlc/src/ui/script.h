#pragma once

#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "platform/keys.h"
#include "platform/platform.h"

namespace zlc::ui {

// Drives the app from a text file (ZLC_SCRIPT) for screenshots and stress tests. One command per line:
//   key <up|down|left|right|enter|esc|tab|bs|pp|next|prev|volup|voldown>
//   key ctrl+t, key shift+left: with a modifier; any other single letter is typed
//   type <text>         letters as if typed
//   wait <ms>
//   idle                wait until nothing is read or fetched
//   shot <name>         writes $ZLC_SHOT_DIR/<name>.ppm
//   monkey <n> <seed>   n random keys, one every 30 ms (finds crashes)
//   quit
class Script {
 public:
  explicit Script(const std::string& path);
  // Adds this frame's keys. Returns false when the script says quit (or ends).
  bool tick(uint32_t now, std::vector<KeyEvent>& keys, platform::Platform& plat, bool busy);

 private:
  std::vector<std::string> lines_;
  size_t pc_ = 0;
  uint32_t wait_until_ = 0;
  int monkey_left_ = 0;
  KeyEvent held_;
  uint32_t hold_from_ = 0, hold_ms_ = 0;
  std::mt19937 rng_;
  std::string shot_dir_;
};

}  // namespace zlc::ui
