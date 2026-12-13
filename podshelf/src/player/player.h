#pragma once

#include <memory>
#include <string>
#include <vector>

#include "core/models.h"

namespace podshelf {

struct PlayerStatus {
  bool loaded = false;     // something is loaded (playing or paused)
  bool paused = false;
  bool buffering = false;
  bool ended = false;      // reached the end of the last track
  double position = 0;     // seconds into the whole item (all tracks)
  double duration = 0;     // seconds of the whole item, 0 when unknown
  double speed = 1.0;
  int volume = 100;
  std::string error;       // last error, empty when fine
};

// Plays a list of tracks as one item. Every call is made from the UI thread; poll() runs each frame.
class Player {
 public:
  virtual ~Player() = default;
  // Starts playing `tracks` at `start` seconds into the whole item. `headers` go with every HTTP
  // request of the audio ("Authorization: Bearer ..." for Audiobookshelf).
  virtual void load(const std::vector<Track>& tracks, double start, const std::vector<std::string>& headers) = 0;
  virtual void set_paused(bool paused) = 0;
  virtual void seek(double position) = 0;
  virtual void set_speed(double speed) = 0;
  virtual void set_volume(int volume) = 0;
  virtual void stop() = 0;
  virtual void poll() = 0;
  virtual PlayerStatus status() const = 0;

  void toggle_pause() { set_paused(!status().paused); }
};

// mpv in the background, driven over its JSON IPC socket. `demo` gives a fake player that only counts time.
std::unique_ptr<Player> make_player(bool demo);

// Index of the track that holds `position` (seconds into the whole item).
size_t track_index_at(const std::vector<Track>& tracks, double position);
// Total length from the track list, 0 when a track has no length.
double total_duration(const std::vector<Track>& tracks);

}  // namespace podshelf
