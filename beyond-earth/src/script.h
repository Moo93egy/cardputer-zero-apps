// Test and screenshot scripts for the simulator and the device: BEYOND_SCRIPT=file, one command per line.
//   key up|down|left|right|enter|esc|tab|<char>...   press keys
//   wait <ms>            shot <name>      write <BEYOND_SHOT_DIR>/<name>.ppm
//   new <era> <map> <rivals> <seed>       start a world
//   play <months>        let a simple ruler play          monkey <count> <seed>    random keys
#pragma once

#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "game/be_view.h"
#include "platform/platform.h"

namespace beyond {

class Script {
 public:
  explicit Script(const std::string& path);
  // Adds the keys that are due. Returns false at the end.
  bool tick(uint32_t now, std::vector<ui::KeyEvent>& keys, platform::Platform& plat, be_game_t& game, bev_nav_t& nav);

 private:
  std::vector<std::string> lines_;
  std::string shot_dir_;
  size_t pc_ = 0;
  uint32_t wait_until_ = 0;
  int monkey_left_ = 0;
  std::mt19937 rng_;
};

}  // namespace beyond
