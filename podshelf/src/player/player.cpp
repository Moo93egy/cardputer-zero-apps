#include "player/player.h"

namespace podshelf {

std::unique_ptr<Player> make_demo_player();
std::unique_ptr<Player> make_mpv_player();

std::unique_ptr<Player> make_player(bool demo) { return demo ? make_demo_player() : make_mpv_player(); }

size_t track_index_at(const std::vector<Track>& tracks, double position) {
  size_t idx = 0;
  for (size_t i = 0; i < tracks.size(); ++i) {
    if (tracks[i].offset <= position + 0.001) idx = i;
  }
  return idx;
}

double total_duration(const std::vector<Track>& tracks) {
  if (tracks.empty()) return 0;
  for (const auto& t : tracks) {
    if (t.duration <= 0) return 0;
  }
  return tracks.back().offset + tracks.back().duration;
}

}  // namespace podshelf
