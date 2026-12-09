#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace finch::player {

struct State {
  double position_s = 0;
  double duration_s = 0;
  bool paused = false;
  bool buffering = false;
  bool started = false;   // first frame shown / audio running
  bool ended = false;     // reached the end of the file
  bool failed = false;    // could not play; see error
  std::string error;
};

// The media engine. All calls on the UI thread.
class Player {
 public:
  virtual ~Player() = default;
  // `video` false plays audio only (no video output, cover art ignored).
  virtual bool start(const std::string& url, double start_s, bool video, int volume) = 0;
  virtual void stop() = 0;
  virtual bool active() const = 0;
  // Reads events and properties. Cheap; call every loop.
  virtual State poll(uint32_t now_ms) = 0;
  // Draws the newest video frame into an RGB565 buffer. False when there is no new frame.
  virtual bool render(uint8_t* rgb565, int w, int h, size_t stride) = 0;
  virtual void set_paused(bool paused) = 0;
  virtual void seek_relative(double seconds) = 0;
  virtual void set_volume(int percent) = 0;
};

// libmpv when built with it, else a stand-in that pretends to play (simulator screenshots, tests).
std::unique_ptr<Player> make_player(bool fake);

}  // namespace finch::player
