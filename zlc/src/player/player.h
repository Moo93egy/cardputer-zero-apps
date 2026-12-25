#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace zlc::player {

struct State {
  double position_s = 0;
  double duration_s = 0;
  bool paused = false;
  bool buffering = false;
  bool started = false;   // first frame shown / audio running
  bool ended = false;     // reached the end of the file
  bool failed = false;    // could not play; see error
  bool loaded = false;    // the file is open and its tracks are known
  bool has_video = false; // a picture (also the cover of a song)
  bool has_audio = false;
  bool seekable = false;
  std::string error;
};

// A desktop (Wayland or X11) running on the HDMI monitor. On the Cardputer Zero's OS, plugging in
// a monitor starts the Raspberry Pi desktop there; it then owns the screen (DRM master), so a video
// has to go to it as a full-screen window instead of straight to DRM.
struct DesktopSession {
  std::string runtime_dir;      // XDG_RUNTIME_DIR, e.g. /run/user/1000
  std::string wayland_display;  // "wayland-0" (preferred)
  std::string x11_display;      // ":0"
  std::string xauthority;       // ~/.Xauthority when present
  std::vector<std::string> wayland_displays;  // every usable socket, preferred first
  std::vector<std::string> x11_displays;      // every usable display, preferred first
  bool valid() const { return !wayland_display.empty() || !x11_display.empty(); }
  std::string describe() const;  // "Wayland wayland-0", "X11 :0"
};
// Looks for a desktop session this user can draw on. $ZLC_RUNTIME_DIR / $ZLC_X11_DIR override
// the folders searched (tests).
bool find_desktop_session(DesktopSession& out);

// Where a video goes. Default: the app's own 320x170 frame buffer (render()).
struct VideoOut {
  bool hdmi = false;          // full screen on the HDMI monitor (render() then draws nothing)
  DesktopSession desktop;     // set: a full-screen window on this desktop; empty: straight to DRM
  std::string drm_device;     // "/dev/dri/card0"
  std::string drm_connector;  // "HDMI-A-1"
  bool monitor_sound = true;  // HDMI: sound on the monitor (false: the Cardputer's speaker)
  bool save_memory = false;   // leave the graphics memory to the hardware decoder
};

// A monitor on the HDMI port, found in /sys/class/drm (cardN-HDMI-A-M/status says "connected").
struct HdmiConnector {
  std::string device;     // "/dev/dri/card0"
  std::string connector;  // "HDMI-A-1"
  std::string best_mode;  // first line of `modes`, e.g. "1920x1080" (may be empty)
};
// `drm_dir` defaults to /sys/class/drm; $ZLC_DRM_DIR overrides it (tests).
bool find_connected_hdmi(HdmiConnector& out, const std::string& drm_dir = "");

// One line of mpv's audio-device-list: "pipewire/alsa_output.platform-3f902000.hdmi.hdmi-stereo".
struct AudioDevice {
  std::string name;
  std::string description;
};
// The device that plays on the monitor (or, with `monitor` false, on the Cardputer). Empty: leave it to mpv.
std::string choose_audio_device(const std::vector<AudioDevice>& devices, bool monitor);
// The outputs mpv should try, in order, for that device. mpv takes the first output that opens, and uses the device's
// name only with the output it belongs to: with "pipewire" in front, "alsa/hdmi:..." would play on the default speaker.
std::string audio_outputs_for(const std::string& device);

// How a stream should be fetched and decoded.
struct Tuning {
  bool live = false;        // a live channel: no seeking, reconnect, small start buffer
  bool hwdec = false;       // try the Pi's hardware H.264 decoder (v4l2m2m-copy)
  int buffer = 1;           // 0 small (starts fast), 1 normal, 2 large (fewer stalls)
  std::string user_agent;   // empty: mpv's own
  bool local = false;       // a file: no network cache
  bool strongest_shortcuts = true;  // LCD: skip the loop filter for speed
  std::string crop;         // a video filter, applied before the picture is made small
  std::vector<std::pair<std::string, std::string>> properties;  // set before the file is opened: speed, subtitles, ...
};
// The LCD gets a small picture right after decoding.
std::string video_filters(bool lcd, const std::string& crop);

// The media engine. All calls on the UI thread.
class Player {
 public:
  virtual ~Player() = default;
  // `video` false plays audio only (no video output, cover art ignored). `headers` ("Name: value")
  // go with every HTTP request, playlists and segments included.
  virtual bool start(const std::string& url, double start_s, bool video, int volume,
                     const std::vector<std::string>& headers = {}, const VideoOut& out = {},
                     const Tuning& tuning = {}) = 0;
  virtual void stop() = 0;
  virtual bool active() const = 0;
  // Reads events and properties. Cheap; call every loop.
  virtual State poll(uint32_t now_ms) = 0;
  // Draws the newest video frame into an RGB565 buffer. False when there is no new frame.
  virtual bool render(uint8_t* rgb565, int w, int h, size_t stride) = 0;
  // mpv's own properties and commands, for everything that needs nothing from us. False: refused.
  virtual bool set(const std::string& name, const std::string& value) = 0;
  virtual std::string get(const std::string& name) = 0;
  virtual bool command(const std::vector<std::string>& words) = 0;
  virtual void set_paused(bool paused) = 0;
  virtual void set_volume(int percent) = 0;
  // HDMI only: true when the stream plays but no picture reaches the monitor (the video output
  // did not open). The caller then moves the video to the LCD.
  virtual bool video_output_failed() { return false; }
  // The hardware decoder hangs. Started again, the player goes on without it.
  virtual bool decoder_stuck() { return false; }
  // Keeps the desktop on the monitor covered, also while nothing plays: a black window that start() then uses.
  // Null: gives the monitor back. Cheap; call it now and then, it also tries again after the desktop went away.
  virtual void hold_monitor(const VideoOut* /*out*/, uint32_t /*now_ms*/) {}
  // The held window is there.
  virtual bool holds_monitor() { return false; }
};

// libmpv; a build without it gets an engine that reports the problem.
std::unique_ptr<Player> make_player();
// A stopped player still hangs in the background: leave the program with _exit, without cleaning up.
bool left_behind();
// True when this build can really play media.
bool has_media_engine();

}  // namespace zlc::player
