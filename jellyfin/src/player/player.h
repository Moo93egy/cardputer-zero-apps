#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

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

// Where a video goes. Default: the app's own 320x170 frame buffer (render()).
struct VideoOut {
  bool hdmi = false;          // full screen on the HDMI monitor through DRM (render() then draws nothing)
  std::string drm_device;     // "/dev/dri/card0"
  std::string drm_connector;  // "HDMI-A-1"
  bool monitor_sound = true;  // HDMI: sound on the monitor (false: the Cardputer's speaker)
};

// A monitor on the HDMI port, found in /sys/class/drm (cardN-HDMI-A-M/status says "connected").
struct HdmiConnector {
  std::string device;     // "/dev/dri/card0"
  std::string connector;  // "HDMI-A-1"
  std::string best_mode;  // first line of `modes`, e.g. "1920x1080" (may be empty)
};
// `drm_dir` defaults to /sys/class/drm; $FINCH_DRM_DIR overrides it (tests).
bool find_connected_hdmi(HdmiConnector& out, const std::string& drm_dir = "");

// The media engine. All calls on the UI thread.
class Player {
 public:
  virtual ~Player() = default;
  // `video` false plays audio only (no video output, cover art ignored). `headers` ("Name: value")
  // go with every HTTP request, playlists and segments included.
  virtual bool start(const std::string& url, double start_s, bool video, int volume,
                     const std::vector<std::string>& headers = {}, const VideoOut& out = {}) = 0;
  virtual void stop() = 0;
  virtual bool active() const = 0;
  // Reads events and properties. Cheap; call every loop.
  virtual State poll(uint32_t now_ms) = 0;
  // Draws the newest video frame into an RGB565 buffer. False when there is no new frame.
  virtual bool render(uint8_t* rgb565, int w, int h, size_t stride) = 0;
  virtual void set_paused(bool paused) = 0;
  virtual void seek_relative(double seconds) = 0;
  virtual void set_volume(int percent) = 0;
  // HDMI only: true when the stream plays but no picture reaches the monitor (the video output
  // did not open). The caller then moves the video to the LCD.
  virtual bool video_output_failed() const { return false; }
};

// `fake`: a stand-in that pretends to play (demo mode, simulator screenshots, tests). Otherwise
// libmpv; a build without libmpv gets an engine that reports the problem instead of faking playback.
std::unique_ptr<Player> make_player(bool fake);
// True when this build can really play media.
bool has_media_engine();

}  // namespace finch::player
