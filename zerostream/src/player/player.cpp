#include "player/player.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <unistd.h>

#include "core/log.h"

#if ZEROSTREAM_WITH_MPV
#include <mpv/client.h>
#include <mpv/render.h>

#include "player/alsa_monitor.h"
#include "player/desktop_video.h"
#include "tv/window.h"
#endif

namespace zerostream::player {

bool find_connected_hdmi(HdmiConnector& out, const std::string& drm_dir) {
  namespace fs = std::filesystem;
  std::string dir = drm_dir;
  if (dir.empty()) {
    const char* e = std::getenv("ZEROSTREAM_DRM_DIR");
    dir = e && *e ? e : "/sys/class/drm";
  }
  auto first_line = [](const fs::path& p) {
    std::ifstream in(p);
    std::string line;
    std::getline(in, line);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r' || line.back() == ' ')) line.pop_back();
    return line;
  };
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();  // "card0-HDMI-A-1"
    const size_t dash = name.find('-');
    if (name.rfind("card", 0) != 0 || dash == std::string::npos) continue;
    const std::string connector = name.substr(dash + 1);
    if (connector.rfind("HDMI-A-", 0) != 0) continue;
    if (first_line(it->path() / "status") != "connected") continue;
    out.device = "/dev/dri/" + name.substr(0, dash);
    out.connector = connector;
    out.best_mode = first_line(it->path() / "modes");
    return true;
  }
  return false;
}

std::string DesktopSession::describe() const {
  if (!wayland_display.empty()) return "Wayland " + wayland_display;
  if (!x11_display.empty()) return "X11 " + x11_display;
  return "none";
}

bool find_desktop_session(DesktopSession& out) {
  namespace fs = std::filesystem;
  out = DesktopSession{};
  std::error_code ec;
  std::string runtime;
  if (const char* e = std::getenv("ZEROSTREAM_RUNTIME_DIR"); e && *e) runtime = e;
  else if (const char* x = std::getenv("XDG_RUNTIME_DIR"); x && *x) runtime = x;
  else runtime = "/run/user/" + std::to_string(getuid());
  out.runtime_dir = runtime;
  // Wayland: a socket "wayland-N" in the runtime folder (the Pi desktop runs labwc or wayfire).
  // There can be more than one (a second compositor or a stale one): all are kept, lowest first.
  std::vector<std::string> sockets;
  for (fs::directory_iterator it(runtime, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if (name.rfind("wayland-", 0) != 0 || name.size() > 20) continue;
    if (name.find('.') != std::string::npos) continue;  // wayland-0.lock
    std::error_code e2;
    if (!fs::is_socket(it->status(e2))) continue;
    if (access(it->path().c_str(), R_OK | W_OK) != 0) continue;
    sockets.push_back(name);
  }
  std::sort(sockets.begin(), sockets.end());
  out.wayland_displays = sockets;
  if (!sockets.empty()) out.wayland_display = sockets.front();
  // X11 (also XWayland next to a Wayland desktop, as a fallback): /tmp/.X11-unix/XN that this user
  // may connect to (the login screen's own display belongs to another user).
  const char* xdir_env = std::getenv("ZEROSTREAM_X11_DIR");
  const std::string xdir = xdir_env && *xdir_env ? xdir_env : "/tmp/.X11-unix";
  std::vector<int> displays;
  for (fs::directory_iterator it(xdir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if (name.size() < 2 || name[0] != 'X' || name.find_first_not_of("0123456789", 1) != std::string::npos) continue;
    if (access(it->path().c_str(), R_OK | W_OK) != 0) continue;
    displays.push_back(std::atoi(name.c_str() + 1));
  }
  std::sort(displays.begin(), displays.end());
  for (int n : displays) out.x11_displays.push_back(":" + std::to_string(n));
  if (!displays.empty()) {
    out.x11_display = out.x11_displays.front();
    const char* home = std::getenv("HOME");
    const std::string xa = home ? std::string(home) + "/.Xauthority" : "";
    if (const char* e = std::getenv("XAUTHORITY"); e && *e) out.xauthority = e;
    else if (!xa.empty() && fs::exists(xa, ec)) out.xauthority = xa;
  }
  return out.valid();
}

std::string choose_audio_device(const std::vector<AudioDevice>& devices, bool monitor) {
  // The desktop's sound server first, as it may hold the sound card; then ALSA, where "default" converts the
  // sound to what the monitor takes.
  static const char* const kOrder[] = {"pipewire/", "pulse/", "alsa/default:", "alsa/sysdefault:", "alsa/hdmi:", "alsa/"};
  for (const char* prefix : kOrder) {
    // The Cardputer's speaker is only picked from the sound server: ALSA lists many names that are no speaker.
    if (!monitor && std::strncmp(prefix, "alsa/", 5) == 0) break;
    for (const AudioDevice& d : devices) {
      if (d.name.rfind(prefix, 0) != 0) continue;
      std::string all = d.name + " " + d.description;
      for (auto& c : all) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      if ((all.find("hdmi") != std::string::npos) == monitor) return d.name;
    }
  }
  return "";
}

std::string audio_outputs_for(const std::string& device) {
  std::string out = device.substr(0, device.find('/'));
  for (const char* other : {"pipewire", "pulse", "alsa"})
    if (device.rfind(std::string(other) + "/", 0) != 0) out += std::string(out.empty() ? "" : ",") + other;
  return out + ",";
}

namespace {

// mpv's lines end in a newline; the log adds its own.
std::string trimmed(const char* text) {
  std::string t = log::redact(text);
  while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
  return t;
}

// Stand-in engine: time moves while "playing". No network, no decoding.
class FakePlayer : public Player {
 public:
  bool start(const std::string& url, double start_s, bool video, int, const std::vector<std::string>&,
             const VideoOut& out, const Tuning& tuning) override {
    log::info("fake player%s: %s", out.hdmi ? " (HDMI)" : "", log::redact(url).c_str());
    hdmi_ = out.hdmi;
    state_ = State{};
    state_.position_s = start_s;
    state_.duration_s = tuning.live ? 0 : (video ? 42 * 60 : 215);
    live_ = tuning.live;
    state_.started = true;
    active_ = true;
    video_ = video;
    last_ = 0;
    return true;
  }
  void stop() override { active_ = false; }
  bool active() const override { return active_; }
  State poll(uint32_t now) override {
    if (active_ && last_ != 0 && !state_.paused) state_.position_s += (now - last_) / 1000.0;
    last_ = now;
    if (!live_ && state_.position_s >= state_.duration_s) {
      state_.position_s = state_.duration_s;
      state_.ended = true;
    }
    return state_;
  }
  bool render(uint8_t* buf, int w, int h, size_t stride) override {
    if (!video_ || !active_ || hdmi_) return false;
    // A moving color gradient, so screenshots show "video".
    const int shift = static_cast<int>(state_.position_s * 20) % w;
    for (int y = 0; y < h; ++y) {
      auto* row = reinterpret_cast<uint16_t*>(buf + y * stride);
      for (int x = 0; x < w; ++x) {
        const int r = ((x + shift) % w) * 31 / w;
        const int g = y * 63 / h;
        row[x] = static_cast<uint16_t>((r << 11) | (g << 5) | 12);
      }
    }
    return true;
  }
  void set_paused(bool p) override { state_.paused = p; }
  void seek_relative(double s) override {
    state_.position_s = std::clamp(state_.position_s + s, 0.0, state_.duration_s);
  }
  void set_volume(int) override {}
  void set_subtitle(const std::string&) override {}

 private:
  State state_;
  bool active_ = false;
  bool video_ = false;
  bool hdmi_ = false;
  bool live_ = false;
  uint32_t last_ = 0;
};

// Used when the build has no libmpv and playback was not asked to be faked: says so on screen
// instead of showing the demo picture (which looked like broken playback on the device).
class MissingPlayer : public Player {
 public:
  bool start(const std::string&, double, bool, int, const std::vector<std::string>&, const VideoOut&,
             const Tuning&) override {
    log::error("player: this build of ZeroStream has no media engine (libmpv)");
    state_ = State{};
    state_.failed = true;
    state_.error = "This build cannot play media (no libmpv)";
    return false;
  }
  void stop() override {}
  bool active() const override { return false; }
  State poll(uint32_t) override { return state_; }
  bool render(uint8_t*, int, int, size_t) override { return false; }
  void set_paused(bool) override {}
  void seek_relative(double) override {}
  void set_volume(int) override {}
  void set_subtitle(const std::string&) override {}

 private:
  State state_;
};

#if ZEROSTREAM_WITH_MPV
std::atomic<int> g_left_behind{0};  // players that are being taken apart, some of them forever
bool g_no_hardware = false;         // the hardware decoder hung once: not again before the next start
constexpr long kDecoderMemory = 24 * 1024;

// In KB; -1: this system does not say.
long free_graphics_memory() {
  std::ifstream f("/proc/meminfo");
  std::string word;
  while (f >> word) {
    if (word != "CmaFree:") continue;
    long kb = -1;
    f >> kb;
    return kb;
  }
  return -1;
}

class MpvPlayer : public Player {
 public:
  ~MpvPlayer() override { stop(); }

  bool start(const std::string& url, double start_s, bool video, int volume,
             const std::vector<std::string>& headers, const VideoOut& out, const Tuning& tuning) override {
    stop();
    state_ = State{};
    video_ = video;
    hdmi_ = video && out.hdmi;
    state_.position_s = std::max(0.0, start_s);
    decoder_stuck_ = false;
    vo_checked_ = false;
    vo_failed_ = false;
    start_ms_ = 0;
    logged_ao_ = false;
    loaded_ = playing_ = false;
    answers_ = true;
    moved_to_ = -1;
    late_at_ = 0;
    late_ = 0;
    const bool on_desktop = hdmi_ && out.desktop.valid();
    // On the desktop each way to draw is tried in turn: our own window, which asks the least of the
    // graphics memory; then mpv's own on every Wayland socket (GPU, then shared memory) and X display. force-window=immediate makes a way that cannot open fail in
    // mpv_initialize at once, and mpv's own reason goes to the log before the next one.
    std::vector<Surface> tries;
    if (on_desktop) {
      if (own_window(out))
        tries.push_back({out.desktop.wayland_displays.front(), "", "", "libmpv"});
      for (const auto& w : out.desktop.wayland_displays) {
        tries.push_back({w, "", "wayland", "gpu"});
        tries.push_back({w, "", "", "wlshm"});
      }
      for (const auto& x : out.desktop.x11_displays) {
        tries.push_back({"", x, "x11egl", "gpu"});
        tries.push_back({"", x, "", "x11"});
      }
    }
    if (tries.empty()) tries.push_back(Surface{});
    auto configure = [&](const Surface& s) {
      auto opt = [this](const char* k, const char* v) {
        const int rc = mpv_set_option_string(mpv_, k, v);
        if (rc < 0) log::warn("mpv option %s=%s rejected: %s", k, v, mpv_error_string(rc));
      };
      opt("config", "no");
      opt("terminal", "no");
      opt("load-scripts", "no");
      opt("ytdl", "no");
      opt("input-default-bindings", "no");
      opt("input-vo-keyboard", "no");
      opt("osc", "no");
      opt("idle", "yes");  // keep the core alive after the end, so it never shuts down under us
      opt("keep-open", "no");
      opt("hwdec", "no");  // see below
      // Subtitles inside the file: only when a language was picked.
      if (tuning.sub_lang.empty()) opt("sid", "no");
      else opt("slang", tuning.sub_lang.c_str());
      // mpv's size is for a TV: on 170 lines that would be 9 pixels.
      if (video && !hdmi_) opt("sub-scale", "1.7");
      // Streams in several sizes (HLS): a bit rate that goes with the wanted size.
      const int lines = tuning.max_height;
      opt("hls-bitrate", lines <= 0 ? "max" : lines <= 360 ? "900000" : lines <= 480 ? "1600000" : lines <= 720 ? "3500000" : "7000000");
      // Streams drop: reconnect instead of ending.
      opt("stream-lavf-o", "reconnect=1,reconnect_streamed=1,reconnect_delay_max=4");
      // RAM limits. mpv's defaults (150 MiB + 50 MiB of cache) are far too much for a 512 MB device.
      opt("cache", "yes");
      opt("demuxer-max-bytes", "12MiB");
      opt("demuxer-max-back-bytes", "2MiB");
      opt("demuxer-readahead-secs", "20");
      opt("network-timeout", "20");
      if (tuning.live) {
        static const char* secs[] = {"2", "5", "12"};
        static const char* wait[] = {"1", "2", "5"};
        const int b = std::clamp(tuning.buffer, 0, 2);
        opt("cache-secs", secs[b]);
        opt("demuxer-readahead-secs", secs[b]);
        opt("cache-pause-initial", "yes");
        opt("cache-pause-wait", wait[b]);
      }
      const char* ao_env = std::getenv("ZEROSTREAM_AO");
      if (on_desktop) {
        // The desktop's sound server owns the HDMI sound card: go through it and pick the sink below.
        opt("ao", ao_env && *ao_env ? ao_env : "pipewire,pulse,alsa,");
        opt("audio-device", "auto");
      } else if (hdmi_ && out.monitor_sound) {
        // The monitor's speakers: the vc4 HDMI sound card, straight through ALSA.
        opt("ao", ao_env && *ao_env ? ao_env : "alsa");
        opt("audio-device", "alsa/hdmi:CARD=vc4hdmi,DEV=0");
      } else {
        opt("audio-device", "auto");
        // Same output order as PodShelf (works on the device); ZEROSTREAM_AO overrides, e.g. ZEROSTREAM_AO=alsa.
        if (ao_env && *ao_env) opt("ao", ao_env);
        else opt("ao", "pipewire,pulse,alsa,");
      }
      opt("volume-max", "100");
      // A bigger sound buffer: with the desktop running the CPU is busy and 0.2 s ran dry.
      if (video) opt("audio-buffer", "0.5");
      if (on_desktop) {
        // A full-screen window on the desktop that runs on the monitor (it holds the screen, so DRM
        // is not ours to take). libmpv reads the display from the environment when the window opens.
        setenv("XDG_RUNTIME_DIR", out.desktop.runtime_dir.c_str(), 1);
        if (!s.wayland.empty()) {
          setenv("WAYLAND_DISPLAY", s.wayland.c_str(), 1);
          unsetenv("DISPLAY");
        } else {
          unsetenv("WAYLAND_DISPLAY");
          setenv("DISPLAY", s.x11.c_str(), 1);
          if (!out.desktop.xauthority.empty()) setenv("XAUTHORITY", out.desktop.xauthority.c_str(), 1);
        }
        // Name the context: when mpv probes ("auto") it skips a context it thinks renders in software.
        if (!s.gpu_context.empty()) opt("gpu-context", s.gpu_context.c_str());
        opt("vo", s.vo.c_str());
        if (s.vo == "libmpv") {
          opt("gpu-dumb-mode", "yes");  // straight from the video to the window, no pictures in between
          opt("sws-fast", "yes");       // when the processor has to draw
          opt("sws-scaler", "fast-bilinear");
          opt("zimg-scaler", "bilinear");
        } else {
          opt("fullscreen", "yes");
          opt("force-window", "immediate");
        }
        opt("border", "no");
        opt("ontop", "yes");
        opt("cursor-autohide", "always");
        opt("title", "ZeroStream");
        opt("wayland-app-id", "zerostream");
        opt("framedrop", "vo");
        opt("vd-lavc-threads", "4");
        opt("vd-lavc-fast", "yes");
        opt("vd-lavc-skiploopfilter", "nonref");
        opt("demuxer-max-bytes", "24MiB");
      } else if (hdmi_) {
        // Full screen on the monitor. ZeroFin measured on the CP0: vo=gpu with the DRM context plays
        // 720p with no dropped frames (vo=drm scales on the CPU, kept as the fallback). Software decode:
        // the Pi's v4l2m2m decoder hung on 720p/1080p streams there.
        opt("vo", "gpu,drm");
        opt("gpu-context", "drm");
        if (!out.drm_device.empty()) opt("drm-device", out.drm_device.c_str());
        if (!out.drm_connector.empty()) opt("drm-connector", out.drm_connector.c_str());
        opt("framedrop", "vo");
        opt("vd-lavc-threads", "4");
        opt("vd-lavc-fast", "yes");
        opt("vd-lavc-skiploopfilter", "nonref");
        opt("demuxer-max-bytes", "24MiB");
      } else if (video) {
        opt("vo", "libmpv");
        opt("vf", "scale=w=320:h=170:force_original_aspect_ratio=decrease:force_divisible_by=2:flags=fast_bilinear");
        // video streams arrive at full size (720p/1080p), not shrunk by a server: every shortcut
        // the decoder allows, and frames dropped early when it falls behind.
        opt("framedrop", "decoder+vo");
        opt("vd-lavc-threads", "4");
        opt("vd-lavc-fast", "yes");
        opt("vd-lavc-skiploopfilter", "all");
        opt("sws-fast", "yes");
      } else {
        opt("vid", "no");
        opt("vo", "null");
        opt("audio-display", "no");
      }
      // Node lists, not the string form: headers and addresses contain commas and colons.
      auto list = [this](const char* k, const std::vector<std::string>& values) {
        if (values.empty()) return;
        std::vector<mpv_node> items(values.size());
        for (size_t i = 0; i < values.size(); ++i) {
          items[i].format = MPV_FORMAT_STRING;
          items[i].u.string = const_cast<char*>(values[i].c_str());
        }
        mpv_node_list all{static_cast<int>(items.size()), items.data(), nullptr};
        mpv_node node;
        node.format = MPV_FORMAT_NODE_ARRAY;
        node.u.list = &all;
        const int rc = mpv_set_option(mpv_, k, MPV_FORMAT_NODE, &node);
        if (rc < 0) log::warn("mpv option %s rejected: %s", k, mpv_error_string(rc));
      };
      list("http-header-fields", headers);
      list("audio-files", tuning.audio);
    };
    std::string why;
    Surface used;
    for (const Surface& s : tries) {
      mpv_ = mpv_create();
      if (!mpv_) return fail("cannot create the player");
      configure(s);
      mpv_request_log_messages(mpv_, "v");  // before init: names why a window could not open
      const int irc = mpv_initialize(mpv_);
      if (irc >= 0) {
        used = s;
        drain_init_log(false);
        if (s.vo != "libmpv" || !on_desktop) break;
        const bool plain = wants_plain(out);
        // There may be enough graphics memory by now for a window of the other kind.
        if (window_->lost() || window_->plain() != plain) window_->close();
        window_->open(sockets(out), plain);
        if (window_->wait(why) && window_->attach(mpv_, why)) {
          in_window_ = true;
          break;
        }
        window_->close();  // makes room for mpv's own
      } else {
        why = mpv_error_string(irc);
      }
      if (on_desktop) log::warn("player: %s did not open (%s)", s.describe().c_str(), why.c_str());
      drain_init_log(true);
      mpv_terminate_destroy(mpv_);
      mpv_ = nullptr;
    }
    if (!mpv_) return fail(std::string("cannot start the player: ") + why);
    // Warnings too: they name the cause when a stream or the audio output does not open.
    mpv_request_log_messages(mpv_, "warn");
    char* ver = mpv_get_property_string(mpv_, "mpv-version");
    log::info("player: %s, %s, start at %.1fs", ver ? ver : "mpv",
              on_desktop ? ("video on HDMI, desktop " + used.describe()).c_str()
              : hdmi_    ? ("video on HDMI, DRM " + out.drm_device + " " + out.drm_connector).c_str()
              : video    ? "video"
                         : "audio",
              start_s);
    if (ver) mpv_free(ver);
    if (on_desktop) pick_audio_device(out.monitor_sound);

    if (video && !hdmi_) {
      mpv_render_param params[] = {
          {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_SW)},
          {MPV_RENDER_PARAM_INVALID, nullptr},
      };
      if (mpv_render_context_create(&render_, mpv_, params) < 0) {
        render_ = nullptr;
        return fail("cannot create the video output");
      }
    }
    set_volume(volume);

    // Software decoding by default: the hardware decoder can hang. It hangs above all without enough graphics memory,
    // so it is only used when there is some left after the window has taken its share.
    hardware_ = video && tuning.hwdec && !g_no_hardware;
    if (const long free_kb = free_graphics_memory(); hardware_ && free_kb >= 0 && free_kb < kDecoderMemory) {
      log::warn("player: %ld MB of graphics memory left, too little for the hardware decoder", free_kb / 1024);
      hardware_ = false;
    }
    if (hardware_) set_now("hwdec", "v4l2m2m-copy");
    for (const char* name : {"time-pos", "duration", "pause", "paused-for-cache", "vid", "vo-configured", "frame-drop-count",
                             "decoder-frame-drop-count", "current-ao", "audio-device"})
      watch(name);

    char start_opt[64];
    std::snprintf(start_opt, sizeof(start_opt), "start=%.2f", std::max(0.0, start_s));
    const char* cmd[] = {"loadfile", url.c_str(), "replace", "-1", start_opt, nullptr};
    const int rc = mpv_command(mpv_, cmd);
    if (rc < 0) {
      // mpv < 0.38 has no index argument: try the old form.
      const char* old_cmd[] = {"loadfile", url.c_str(), "replace", start_opt, nullptr};
      if (mpv_command(mpv_, old_cmd) < 0) return fail(std::string("cannot open the stream: ") + mpv_error_string(rc));
    }
    return true;
  }

  // mpv answers late or never when a drive or the hardware decoder hangs. The app must not wait for that: a thread of its
  // own takes the player apart, and after two seconds the app goes on without it.
  void stop() override {
    if (in_window_ && mpv_) {
      log::info("player: HDMI window showed %d pictures, %d came too late, %d not decoded", window_->pictures(),
                static_cast<int>(number("frame-drop-count")), static_cast<int>(number("decoder-frame-drop-count")));
    }
    if (mpv_) {
      auto old = std::make_shared<Old>();
      old->mpv = mpv_;
      old->render = render_;
      if (in_window_) old->window = std::move(window_);
      ++g_left_behind;
      std::thread([old] {
        if (old->window) old->window->detach();  // it draws with the core: always before it. The window stays, black.
        if (old->render) mpv_render_context_free(old->render);  // always before the core
        mpv_terminate_destroy(old->mpv);
        --g_left_behind;
        std::lock_guard<std::mutex> lock(old->mutex);
        old->done = true;
        old->changed.notify_all();
      }).detach();
      std::unique_lock<std::mutex> lock(old->mutex);
      if (old->changed.wait_for(lock, std::chrono::seconds(2), [&old] { return old->done; })) {
        if (old->window) window_ = std::move(old->window);
      } else {
        log::warn("player: does not stop, going on without it");
        if (hardware_) g_no_hardware = true;
        if (!window_) window_ = std::make_unique<DesktopVideo>();
      }
    }
    in_window_ = false;
    hardware_ = false;
    render_ = nullptr;
    mpv_ = nullptr;
    values_.clear();
    waiting_ = 0;
  }

  bool active() const override { return mpv_ != nullptr; }

  State poll(uint32_t now) override {
    while (mpv_) {
      mpv_event* ev = mpv_wait_event(mpv_, 0);
      if (!ev || ev->event_id == MPV_EVENT_NONE) break;
      handle(ev);
    }
    if (!playing_) playing_at_ = now;
    if (mpv_ && !logged_ao_ && playing_ && (!value("current-ao").empty() || now - playing_at_ > 1000)) {
      logged_ao_ = true;
      const std::string ao = value("current-ao");
      log::info("player: playing, audio output %s, device %s", ao.empty() ? "none" : ao.c_str(), value("audio-device").c_str());
    }
    if (mpv_ && in_window_ && window_->plain() && now - late_at_ >= 5000) {
      const auto late = static_cast<int64_t>(number("frame-drop-count"));  // the processor cannot keep up: fewer pixels
      if (late_at_ && late - late_ > 20) window_->save_memory();
      late_ = late;
      late_at_ = now;
    }
    if (mpv_ && now - last_props_ >= 250) {
      last_props_ = now;
      if (!value("time-pos").empty()) state_.position_s = number("time-pos");
      if (!value("duration").empty()) state_.duration_s = number("duration");
      if (!value("pause").empty()) state_.paused = value("pause") == "yes";
      state_.buffering = value("paused-for-cache") == "yes";
      // Playing, but the time stands still: the hardware decoder hangs.
      if (!hardware_ || !loaded_ || state_.paused || state_.buffering || state_.ended || state_.failed || state_.position_s != moved_to_) {
        moved_to_ = state_.position_s;
        moved_at_ = now;
      } else if (now - moved_at_ > 8000 && !decoder_stuck_) {
        log::warn("player: the hardware decoder hangs");
        decoder_stuck_ = true;
        g_no_hardware = true;
      }
      if (hdmi_ && start_ms_ == 0) start_ms_ = now;
      // Check once the video runs, or after 10 s at most (a stream that never shows a picture).
      if (hdmi_ && !vo_checked_ && ((state_.started && state_.position_s > 3.0) || now - start_ms_ > 10000)) {
        vo_checked_ = true;
        if (picture() && value("vo-configured") == "no") {
          log::error("player: the HDMI video output did not open");
          vo_failed_ = true;
        }
      }
    }
    return state_;
  }

  bool render(uint8_t* buf, int w, int h, size_t stride) override {
    if (!render_) return false;
    if (!(mpv_render_context_update(render_) & MPV_RENDER_UPDATE_FRAME)) return false;
    int size[2] = {w, h};
    size_t st = stride;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_SW_SIZE, size},
        {MPV_RENDER_PARAM_SW_FORMAT, const_cast<char*>("rgb565")},
        {MPV_RENDER_PARAM_SW_STRIDE, &st},
        {MPV_RENDER_PARAM_SW_POINTER, buf},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    if (mpv_render_context_render(render_, params) < 0) return false;
    state_.started = true;
    return true;
  }

  void set_paused(bool p) override {
    set("pause", p ? "yes" : "no");
    state_.paused = p;
  }

  void seek_relative(double s) override {
    if (!mpv_) return;
    char amount[32];
    std::snprintf(amount, sizeof(amount), "%.1f", s);
    const char* cmd[] = {"seek", amount, "relative", nullptr};
    mpv_command_async(mpv_, 0, cmd);  // async: a seek on a slow stream never blocks the UI
  }

  // One way to put a window on the desktop.
  struct Surface {
    std::string wayland, x11, gpu_context, vo;
    std::string describe() const {
      return (wayland.empty() ? "X11 " + x11 : "Wayland " + wayland) + " vo=" + vo +
             (gpu_context.empty() ? "" : "/" + gpu_context);
    }
  };

  // The messages mpv wrote while starting. On a failure its errors and warnings say why;
  // verbose lines about the window are kept too, as they name the display it tried.
  void drain_init_log(bool failed) {
    while (mpv_) {
      mpv_event* ev = mpv_wait_event(mpv_, 0);
      if (!ev || ev->event_id == MPV_EVENT_NONE) break;
      if (ev->event_id != MPV_EVENT_LOG_MESSAGE) continue;
      auto* m = static_cast<mpv_event_log_message*>(ev->data);
      if (!m || !m->text || !m->level) continue;
      const bool important = std::strcmp(m->level, "error") == 0 || std::strcmp(m->level, "fatal") == 0 ||
                             std::strcmp(m->level, "warn") == 0;
      const std::string prefix = m->prefix ? m->prefix : "?";
      const bool window = prefix.rfind("vo", 0) == 0 || prefix.find("wayland") != std::string::npos ||
                          prefix.find("x11") != std::string::npos || prefix.find("egl") != std::string::npos;
      if (important || (failed && window)) log::warn("mpv/%s: %s", prefix.c_str(), trimmed(m->text).c_str());
    }
  }

  bool decoder_stuck() override { return decoder_stuck_; }

  bool video_output_failed() override { return vo_failed_ || (in_window_ && window_->lost()); }

  void hold_monitor(const VideoOut* out, uint32_t now) override {
    if (!out || !own_window(*out)) {
      if (!in_window_) window_->close();
      return;
    }
    if (mpv_ && hdmi_) return;  // the monitor is in use, by our window or by mpv's
    if (window_->is_open() && wants_plain(*out) && !window_->plain()) window_->close();
    if (window_->lost()) {
      std::string why;
      window_->wait(why);
      if (why != hold_error_) log::warn("player: cannot hold the monitor: %s", why.c_str());
      hold_error_ = why;
      window_->close();
      hold_retry_ = now + 3000;
    }
    if (static_cast<int32_t>(now - hold_retry_) >= 0) window_->open(sockets(*out), wants_plain(*out));
  }

  bool holds_monitor() override { return window_->is_open(); }

  // Through the desktop's sound server: the HDMI sink for the monitor, another one for the
  // Cardputer's speaker. Leaves "auto" when no sink matches.
  void pick_audio_device(bool monitor) {
    mpv_node list;
    if (mpv_get_property(mpv_, "audio-device-list", MPV_FORMAT_NODE, &list) < 0) return;
    std::vector<AudioDevice> devices;
    if (list.format == MPV_FORMAT_NODE_ARRAY) {
      for (int i = 0; i < list.u.list->num; ++i) {
        const mpv_node& e = list.u.list->values[i];
        if (e.format != MPV_FORMAT_NODE_MAP) continue;
        AudioDevice d;
        for (int k = 0; k < e.u.list->num; ++k) {
          const mpv_node& v = e.u.list->values[k];
          if (v.format != MPV_FORMAT_STRING) continue;
          if (std::strcmp(e.u.list->keys[k], "name") == 0) d.name = v.u.string;
          if (std::strcmp(e.u.list->keys[k], "description") == 0) d.description = v.u.string;
        }
        log::info("player: audio device %s (%s)", d.name.c_str(), d.description.c_str());
        devices.push_back(std::move(d));
      }
    }
    mpv_free_node_contents(&list);
    std::string chosen = choose_audio_device(devices, monitor);
    if (monitor && (chosen.empty() || chosen.rfind("alsa/", 0) == 0)) {
      // The sound server does not know the monitor (seen on the Zero: its HDMI card has no usable profile).
      if (const std::string name = find_alsa_monitor(); !name.empty()) chosen = "alsa/" + name;
      mpv_set_property_string(mpv_, "audio-channels", "stereo");  // what was tried, and what every TV takes
    }
    if (chosen.empty()) {
      if (monitor) log::warn("player: no sound output for the monitor, using the default one");
      return;
    }
    log::info("player: sound to %s", chosen.c_str());
    if (const char* env = std::getenv("ZEROSTREAM_AO"); !env || !*env) {
      mpv_set_property_string(mpv_, "ao", audio_outputs_for(chosen).c_str());
    }
    mpv_set_property_string(mpv_, "audio-device", chosen.c_str());
  }

  void set_volume(int percent) override {
    if (!mpv_) return;
    double v = std::clamp(percent, 0, 100);
    mpv_set_property_async(mpv_, 0, "volume", MPV_FORMAT_DOUBLE, &v);
  }

  void set_subtitle(const std::string& url) override {
    if (!mpv_) return;
    if (url.empty()) {
      set("sid", "no");
      return;
    }
    const char* cmd[] = {"sub-add", url.c_str(), "select", nullptr};
    mpv_command_async(mpv_, 0, cmd);  // async: it downloads the file
  }

  static bool own_window(const VideoOut& out) {
    const char* own = std::getenv("ZEROSTREAM_HDMI_WINDOW");  // "mpv": skip our own window
    return out.hdmi && !out.desktop.wayland_displays.empty() && !(own && std::strcmp(own, "mpv") == 0);
  }
  static std::vector<std::string> sockets(const VideoOut& out) {
    std::vector<std::string> all;
    for (const auto& w : out.desktop.wayland_displays) all.push_back(out.desktop.runtime_dir + "/" + w);
    return all;
  }

 private:
  // A player that is being taken apart, with the window it draws into.
  struct Old {
    mpv_handle* mpv = nullptr;
    mpv_render_context* render = nullptr;
    std::unique_ptr<DesktopVideo> window;
    std::mutex mutex;
    std::condition_variable changed;
    bool done = false;
  };

  // The hardware decoder needs the graphics memory for itself, and a window left behind still has the 3D chip.
  static bool wants_plain(const VideoOut& out) { return (out.save_memory && !g_no_hardware) || g_left_behind > 0 || tv::chip_useless; }

  // Before a file is open mpv has nothing to wait for, so asking it directly is fine.
  void set_now(const std::string& name, const std::string& value) {
    const int rc = mpv_set_property_string(mpv_, name.c_str(), value.c_str());
    if (rc < 0) log::warn("mpv property %s=%s: %s", name.c_str(), value.c_str(), mpv_error_string(rc));
  }

  bool set(const std::string& name, const std::string& value) {
    if (!mpv_) return false;
    const char* v = value.c_str();
    int rc = mpv_set_property_async(mpv_, ++asked_, name.c_str(), MPV_FORMAT_STRING, &v);
    if (rc >= 0) {
      waiting_ = asked_;
      answer_ = 0;
      pump([this] { return waiting_ == 0; });  // no answer yet: it will do it later
      rc = waiting_ == 0 ? answer_ : 0;
      waiting_ = 0;
    }
    if (rc < 0) log::warn("mpv property %s=%s: %s", name.c_str(), value.c_str(), mpv_error_string(rc));
    return rc >= 0;
  }

  bool picture() const { return video_ && number("vid") > 0; }  // a track is chosen ("no" and "auto" are not numbers)

  // mpv tells about changes by itself from now on, so that nobody has to wait for it.
  void watch(const std::string& name) { mpv_observe_property(mpv_, 0, name.c_str(), MPV_FORMAT_STRING); }
  std::string value(const std::string& name) const {
    const auto it = values_.find(name);
    return it == values_.end() ? "" : it->second;
  }
  double number(const std::string& name) const { return std::strtod(value(name).c_str(), nullptr); }

  // Handles events until `done`, but not for long: mpv may hang.
  void pump(const std::function<bool()>& done) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(answers_ ? 100 : 0);
    while (!done()) {
      const std::chrono::duration<double> left = until - std::chrono::steady_clock::now();
      if (left.count() <= 0) {
        answers_ = false;  // the next ones do not wait at all, until it is heard of again
        return;
      }
      mpv_event* ev = mpv_wait_event(mpv_, left.count());
      if (ev && ev->event_id != MPV_EVENT_NONE) handle(ev);
    }
  }

  void handle(mpv_event* ev) {
    answers_ = true;
    if (ev->event_id == MPV_EVENT_PROPERTY_CHANGE) {
      auto* p = static_cast<mpv_event_property*>(ev->data);
      values_[p->name] = p->format == MPV_FORMAT_STRING && p->data ? *static_cast<char**>(p->data) : "";
    } else if (ev->event_id == MPV_EVENT_SET_PROPERTY_REPLY) {
      if (waiting_ && ev->reply_userdata == waiting_) {
        waiting_ = 0;
        answer_ = ev->error;
      }
    } else if (ev->event_id == MPV_EVENT_LOG_MESSAGE) {
      auto* m = static_cast<mpv_event_log_message*>(ev->data);
      if (m && m->text) log::warn("mpv/%s: %s", m->prefix ? m->prefix : "?", trimmed(m->text).c_str());
      if (m && m->text && std::strstr(m->text, "OUT_OF_MEMORY")) window_->save_memory();
    } else if (ev->event_id == MPV_EVENT_FILE_LOADED) {
      loaded_ = true;
      last_props_ = 0;
    } else if (ev->event_id == MPV_EVENT_PLAYBACK_RESTART) {
      if (!video_ || hdmi_ || !picture()) state_.started = true;
      playing_ = true;
    } else if (ev->event_id == MPV_EVENT_END_FILE) {
      auto* e = static_cast<mpv_event_end_file*>(ev->data);
      if (e && e->reason == MPV_END_FILE_REASON_EOF) {
        state_.ended = true;
      } else if (e && e->reason == MPV_END_FILE_REASON_ERROR) {
        state_.failed = true;
        if (hdmi_ && e->error == MPV_ERROR_VO_INIT_FAILED) vo_failed_ = true;
        state_.error = std::string("playback error: ") + mpv_error_string(e->error);
        log::error("%s", state_.error.c_str());
      }
    } else if (ev->event_id == MPV_EVENT_SHUTDOWN) {
      if (!state_.ended) {
        state_.failed = true;
        state_.error = "player stopped";
      }
    }
  }

  bool fail(const std::string& what) {
    log::error("player: %s", what.c_str());
    stop();
    state_.failed = true;
    state_.error = what;
    return false;
  }

  mpv_handle* mpv_ = nullptr;
  mpv_render_context* render_ = nullptr;
  std::unique_ptr<DesktopVideo> window_ = std::make_unique<DesktopVideo>();
  std::map<std::string, std::string> values_;  // of the properties mpv was asked to tell about
  uint64_t asked_ = 0, waiting_ = 0;           // set(): the last question, and the one without an answer
  int answer_ = 0;
  bool answers_ = true;
  bool loaded_ = false;
  bool playing_ = false;
  uint32_t playing_at_ = 0;
  bool hardware_ = false;  // decodes
  bool decoder_stuck_ = false;
  double moved_to_ = -1;
  uint32_t moved_at_ = 0;
  bool in_window_ = false;  // this video plays in window_
  uint32_t hold_retry_ = 0;
  uint32_t late_at_ = 0;  // when the late pictures were last counted
  int64_t late_ = 0;
  std::string hold_error_;
  State state_;
  bool video_ = false;
  bool hdmi_ = false;
  bool vo_checked_ = false;
  bool vo_failed_ = false;
  uint32_t start_ms_ = 0;
  bool logged_ao_ = false;
  uint32_t last_props_ = 0;
};
#endif

}  // namespace

std::unique_ptr<Player> make_player(bool fake) {
  if (fake) return std::make_unique<FakePlayer>();
#if ZEROSTREAM_WITH_MPV
  return std::make_unique<MpvPlayer>();
#else
  return std::make_unique<MissingPlayer>();
#endif
}

bool left_behind() {
#if ZEROSTREAM_WITH_MPV
  return g_left_behind > 0;
#else
  return false;
#endif
}

bool has_media_engine() { return ZEROSTREAM_WITH_MPV != 0; }

}  // namespace zerostream::player
