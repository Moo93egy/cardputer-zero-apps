// The saved world and the settings, in ~/.local/share/beyond-earth (BEYOND_HOME overrides).
#pragma once

#include <string>

#include "game/be_view.h"

namespace beyond {

class Storage {
 public:
  Storage();
  explicit Storage(std::string dir);
  const std::string& dir() const { return dir_; }

  bool save(const be_game_t& game) const;
  // Loads the world, or the copy before it when the newest file is damaged. `damaged` is set when a
  // file was there but could not be used; it is kept as world.bad.
  bool load(be_game_t& game, bool* damaged) const;

  void save_settings(const bev_nav_t& nav) const;
  void load_settings(bev_nav_t& nav) const;

 private:
  std::string dir_;
};

}  // namespace beyond
