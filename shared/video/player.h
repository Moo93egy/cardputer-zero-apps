#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "video/app.h"

namespace APP_NAMESPACE::player {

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
  bool direct = false;          // HDMI: the hardware decodes, and its pictures go to the desktop as they are
  bool decoder_failed = false;  // that did not work. Started again with Tuning::processor it plays another way
  bool needs_processor = false;  // the chosen subtitles are pictures, which only that way shows
  bool picture_failed = false;  // it plays, but no picture reaches the monitor
  std::string heavy;            // "1920x1080 at 50 pictures a second" when that is more than the Zero can do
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
// Looks for a desktop session this user can draw on. $<APP_ENV>RUNTIME_DIR / $<APP_ENV>X11_DIR override
// the folders searched (tests).
bool find_desktop_session(DesktopSession& out);

// Where a video goes. Default: the app's own 320x170 frame buffer (render()).
struct VideoOut {
  bool hdmi = false;          // full screen on the HDMI monitor (render() then draws nothing)
  DesktopSession desktop;     // set: a full-screen window on this desktop; empty: straight to DRM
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
// `drm_dir` defaults to /sys/class/drm; $<APP_ENV>DRM_DIR overrides it (tests).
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
  bool processor = false;   // HDMI: never use the hardware decoder
  int buffer = 1;           // 0 small (starts fast), 1 normal, 2 large (fewer stalls)
  std::string user_agent;   // empty: mpv's own
  bool local = false;       // a file: no network cache
  bool strongest_shortcuts = true;  // LCD: skip the loop filter for speed
  std::vector<std::string> audio;  // addresses of sound that comes apart from the picture
  std::string crop;         // "16/9": cut the picture to this shape
  std::vector<std::pair<std::string, std::string>> properties;  // set before the file is opened: speed, subtitles, ...
};
// Graphics memory is what the hardware decoder fails on: the Zero has 64 MB, and the desktop leaves about 35. The decoder
// writes 32-bit pictures. This is how many it may use at this size, 0 when they do not fit. With 4 it never waited on
// the Zero; FFmpeg's own 20 used everything up.
int decoder_pictures(int w, int h);
// The player process keeps that memory for its next video. False: could not get all of it yet.
bool hold_decoder_memory();
bool release_decoder_memory();  // was there all of it?
// True once after the decoder did not get enough.
bool decoder_is_short();
// Part of a picture that has this shape ("16/9"), for square or other pixels: "WxH", empty for the whole picture.
std::string crop_size(const std::string& shape, int w, int h, double pixel_aspect);

// The media engine: libmpv in a process of its own, so that nothing it waits for can hold up the app, and ending it gives
// back all its memory. All calls on the UI thread; none waits longer than 0.1 s.
class Player {
 public:
  virtual ~Player() = default;
  // `video` false plays audio only (no video output, cover art ignored). `headers` ("Name: value")
  // go with every HTTP request, playlists and segments included.
  virtual bool start(const std::string& url, double start_s, bool video, int volume,
                     const std::vector<std::string>& headers = {}, const VideoOut& out = {},
                     const Tuning& tuning = {}) = 0;
  // Returns at once; what is started next begins when the old one is gone.
  virtual void stop() = 0;
  // Waits until the file that was stopped is closed, e.g. to eject its drive. False: not in time.
  virtual bool closed(double /*seconds*/) { return true; }
  // Gets the player process ready for videos going there, so that the first one starts fast. Cheap; call now and then.
  virtual void prepare(const VideoOut& /*out*/) {}
  virtual bool active() const = 0;
  // Reads events and properties. Cheap; call every loop.
  virtual State poll(uint32_t now_ms) = 0;
  // Draws the newest video frame into an RGB565 buffer. False when there is no new frame.
  virtual bool render(uint8_t* rgb565, int w, int h, size_t stride) = 0;
  // mpv's own properties and commands, for everything that needs nothing from us; and "crop" as in Tuning. False: refused.
  virtual bool set(const std::string& name, const std::string& value) = 0;
  virtual std::string get(const std::string& name) = 0;
  virtual bool command(const std::vector<std::string>& words) = 0;
  virtual void set_paused(bool paused) = 0;
  virtual void set_volume(int percent) = 0;
  // Keeps the desktop on the monitor covered for as long as it is called: a black window, with the video in front of it.
  // Null: gives the monitor back. Cheap; call it now and then, it also tries again after the desktop went away.
  virtual void hold_monitor(const VideoOut* /*out*/, uint32_t /*now_ms*/) {}
  // The held window is there.
  virtual bool holds_monitor() { return false; }
};

// libmpv; a build without it gets an engine that reports the problem.
std::unique_ptr<Player> make_player();
// The other end of make_player(). It is in a program of its own next to the app, <app>-player, which must call this for
// the arguments "--player" and two numbers.
int player_main(int socket, int pictures);
// True when this build can really play media.
bool has_media_engine();

}  // namespace APP_NAMESPACE::player
