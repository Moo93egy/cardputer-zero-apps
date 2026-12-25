// The player process, which plays one video after another: libmpv, driven by the messages of remote.cpp.
//
// On the monitor there are two ways to show a picture, both measured on the Zero at 1920x1200:
//  - "direct", for H.264 up to about 720p: the hardware decoder writes 32-bit pictures into graphics memory, and the
//    desktop puts them on the screen as they are (mpv's dmabuf-wayland). A fifth of one core in all, nothing late.
//  - The processor decodes, draws into our own window (window.h), and the desktop enlarges that. About 20 pictures a second.
#include <fcntl.h>
#include <malloc.h>
#include <mpv/client.h>
#include <mpv/render.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <climits>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <tuple>

#include "net/http.h"
#include "video/alsa_monitor.h"
#include "video/hls.h"
#include "video/player.h"
#include "video/subtitles.h"
#include "video/window.h"
#include "video/wire.h"

namespace APP_NAMESPACE::player {
namespace {

constexpr long kChannelBitrate = 2500000;  // bits per second, about 720p
constexpr double kSmooth = 1280 * 720 * 31.0, kPossible = 1920 * 1080 * 31.0;  // pixels a second for the processor

using Clock = std::chrono::steady_clock;

// mpv's lines end in a newline; the log adds its own.
std::string trimmed(const char* text) {
  std::string t = log::redact(text);
  while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
  return t;
}

// There can be a socket whose desktop is gone.
bool answers(const std::string& path) {
  sockaddr_un to{};
  to.sun_family = AF_UNIX;
  if (path.size() >= sizeof to.sun_path) return false;
  std::memcpy(to.sun_path, path.c_str(), path.size());
  const int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  const bool ok = s >= 0 && connect(s, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0;
  if (s >= 0) close(s);
  return ok;
}

// Points the libraries to the desktop on the monitor. Returns its Wayland socket, if it has one.
std::string use_desktop(const json& j) {
  const std::string runtime = j.value("runtime", ""), x11 = j.value("x11", "");
  setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1);
  for (const auto& w : j.value("wayland", std::vector<std::string>())) {
    if (!answers(runtime + "/" + w)) continue;
    setenv("WAYLAND_DISPLAY", w.c_str(), 1);
    unsetenv("DISPLAY");
    return w;
  }
  if (!x11.empty()) {
    setenv("DISPLAY", x11.c_str(), 1);
    if (const std::string xa = j.value("xauthority", ""); !xa.empty()) setenv("XAUTHORITY", xa.c_str(), 1);
  }
  return "";
}

// Draws mpv's pictures into our own window, on a thread of its own because mpv waits there for the right moment.
class WindowVideo {
 public:
  ~WindowVideo() { stop(); }

  bool start(mpv_render_context* render, const std::string& socket, std::string& why) {
    if (!(out_ = tv::open_window(socket, tv::Picture::Video, why))) return false;
    log::info("player: HDMI window %dx%d, drawn by the processor, %.0f Hz", out_->width(), out_->height(), out_->refresh());
    render_ = render;
    mpv_render_context_set_update_callback(render_, [](void* self) { static_cast<WindowVideo*>(self)->wake(); }, this);
    thread_ = std::thread([this] { run(); });
    return true;
  }
  void stop() {
    if (!thread_.joinable()) return;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      quit_ = true;
    }
    changed_.notify_all();
    thread_.join();
    mpv_render_context_set_update_callback(render_, nullptr, nullptr);
  }
  void too_slow() { too_slow_ = true; }
  bool lost() const { return lost_; }

 private:
  void wake() {
    std::lock_guard<std::mutex> lock(mutex_);
    wake_ = true;
    changed_.notify_all();
  }
  void run() {
    bool draw = false;
    for (;;) {
      {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!draw) changed_.wait_for(lock, std::chrono::milliseconds(100), [this] { return wake_ || quit_; });
        if (quit_) return;
        wake_ = false;
      }
      if (mpv_render_context_update(render_) & MPV_RENDER_UPDATE_FRAME) draw = true;
      if (out_->idle()) draw = true;
      if (too_slow_.exchange(false) && out_->smaller()) {
        log::warn("player: too much for the Zero, HDMI window now %dx%d", out_->width(), out_->height());
        draw = true;
      }
      if (!out_->alive()) {
        lost_ = true;
        return;
      }
      if (!draw) continue;
      tv::Frame* frame = out_->next();
      if (!frame) continue;
      int size[] = {out_->width(), out_->height()};
      size_t stride = out_->stride();
      mpv_render_param params[] = {{MPV_RENDER_PARAM_SW_SIZE, size},
                                   {MPV_RENDER_PARAM_SW_FORMAT, const_cast<char*>("bgr0")},
                                   {MPV_RENDER_PARAM_SW_STRIDE, &stride},
                                   {MPV_RENDER_PARAM_SW_POINTER, frame->pixels},
                                   {MPV_RENDER_PARAM_INVALID, nullptr}};
      if (mpv_render_context_render(render_, params) >= 0) {
        out_->show(*frame);
        mpv_render_context_report_swap(render_);
      }
      draw = false;
    }
  }

  std::unique_ptr<tv::Output> out_;
  mpv_render_context* render_ = nullptr;
  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable changed_;
  bool wake_ = true, quit_ = false;
  std::atomic<bool> too_slow_{false}, lost_{false};
};

// Fetches a channel's playlist on a thread that nobody waits for.
struct Lookup {
  std::mutex mutex;
  bool done = false;
  std::string playlist, error;  // both empty: mpv is to open the address itself
};
std::shared_ptr<Lookup> look_up(const std::string& url, const json& j, long most, int wake) {
  auto found = std::make_shared<Lookup>();
  net::HttpRequest r;
  r.url = url;
  r.user_agent = j.value("agent", "");
  if (r.user_agent.empty()) r.user_agent = "libmpv";  // as mpv says when it asks
  r.connect_timeout_ms = 8000;
  r.max_body = 1 << 20;
  for (const auto& h : j.value("headers", std::vector<std::string>()))
    if (const size_t colon = h.find(": "); colon != std::string::npos) r.headers.emplace_back(h.substr(0, colon), h.substr(colon + 2));
  std::thread([found, r, most, wake] {
    const net::HttpResponse a = net::CurlHttp().send(r);
    {
      std::lock_guard<std::mutex> lock(found->mutex);
      if (a.status == 200) found->playlist = one_variant(a.body, a.effective_url, most);
      else if (a.status == 0) found->error = "no answer: " + a.error;
      found->done = true;
    }
    const uint64_t one = 1;
    (void)!write(wake, &one, sizeof one);
  }).detach();
  return found;
}

struct Sound {
  std::string device;  // empty: mpv's default
  bool stereo = false;
};

// Through the desktop's sound server: the HDMI sink for the monitor, another one for the Cardputer's speaker. Takes
// seconds on the Zero, so what was found is kept.
Sound find_sound(mpv_handle* mpv, bool monitor) {
  static std::map<bool, Sound> known;
  if (const auto it = known.find(monitor); it != known.end()) return it->second;
  mpv_node list;
  if (mpv_get_property(mpv, "audio-device-list", MPV_FORMAT_NODE, &list) < 0) return {};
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
  Sound s;
  s.device = choose_audio_device(devices, monitor);
  if (monitor && (s.device.empty() || s.device.rfind("alsa/", 0) == 0)) {
    // The sound server does not know the monitor (seen on the Zero: its HDMI card has no usable profile).
    if (const std::string name = find_alsa_monitor(); !name.empty()) s.device = "alsa/" + name;
    s.stereo = true;
  }
  if (!s.device.empty()) known[monitor] = s;
  else if (monitor) log::warn("player: no sound output for the monitor, using the default one");
  return s;
}

// mpv's own scripts, for keys and menus nobody sees here. Each one is a thread that has to start and end.
void no_scripts(mpv_handle* mpv) {
  for (const char* name : {"load-stats-overlay", "load-console", "load-osd-console", "load-auto-profiles", "load-select", "load-positioning", "load-commands"})
    mpv_set_option_string(mpv, name, "no");  // refused by versions that do not have it
}

double seconds(Clock::time_point from) { return std::chrono::duration<double>(Clock::now() - from).count(); }

// Before the first video: loads what mpv loads, and looks for the sound output.
void prepare(const json& j) {
  const auto began = Clock::now();
  if (!j.value("hdmi", false)) return;
  use_desktop(j);
  mpv_handle* mpv = mpv_create();
  if (!mpv) return;
  for (const auto& [name, v] : {std::pair{"config", "no"}, {"terminal", "no"}, {"load-scripts", "no"}, {"ytdl", "no"}, {"osc", "no"}, {"idle", "yes"}, {"vo", "null"}})
    mpv_set_option_string(mpv, name, v);
  no_scripts(mpv);
  if (mpv_initialize(mpv) >= 0) find_sound(mpv, j.value("monitor_sound", true));
  mpv_terminate_destroy(mpv);
  log::info("player: ready after %.1f s", std::chrono::duration<double>(Clock::now() - began).count());
}

class Engine {
 public:
  Engine(int wake, Pictures* pictures) : wake_(wake), pictures_(pictures) {}

  ~Engine() {
    if (!mpv_) return;
    if (playing_ && state_.has_video)
      log::info("player: stopped at %.0f s, %s late (%ld at the start), %s skipped", state_.position_s, value("frame-drop-count").c_str(), std::max(0L, late_at_start_), value("decoder-frame-drop-count").c_str());
    const auto began = Clock::now();
    subtitles_ = nullptr;
    forget_playlist();
    const char* halt[] = {"stop", nullptr};  // breaks off whatever waits for a server
    mpv_command_async(mpv_, 0, halt);
    window_.stop();
    const double window = seconds(began);
    if (render_) mpv_render_context_free(render_);  // always before the core
    mpv_terminate_destroy(mpv_);
    if (const double all = seconds(began); all > 0.5) log::info("player: closing took %.1f s, %.1f s of it the window", all, window);
  }

  void start(const json& j) {
    began_ = Clock::now();
    url_ = j.value("url", "");
    video_ = j.value("video", true);
    hdmi_ = video_ && j.value("hdmi", false);
    live_ = j.value("live", false);
    processor_ = j.value("processor", false);
    crop_ = j.value("crop", "");
    state_.position_s = std::max(0.0, j.value("at", 0.0));
    // A song without its cover plays its sound on the monitor, too.
    const std::string runtime = j.value("runtime", ""), x11 = j.value("x11", "");
    if (j.value("hdmi", false)) {
      wayland_ = use_desktop(j);
      socket_ = runtime + "/" + wayland_;
    }
    const bool desktop = !wayland_.empty() || (j.value("hdmi", false) && !x11.empty());
    if (!(mpv_ = mpv_create())) return fail("cannot create the player");
    options(j, desktop);
    mpv_request_log_messages(mpv_, "warn");
    if (const int rc = mpv_initialize(mpv_); rc < 0) return fail(std::string("cannot start the player: ") + mpv_error_string(rc));
    mpv_set_wakeup_callback(mpv_, [](void* self) { static_cast<Engine*>(self)->wake(); }, this);
    char* version = mpv_get_property_string(mpv_, "mpv-version");
    log::info("player: %s, %s, start at %.1fs", version ? version : "mpv",
              !hdmi_ ? video_ ? "video" : "audio" : desktop ? ("video on HDMI, desktop " + (wayland_.empty() ? x11 : wayland_)).c_str() : "video on HDMI, DRM",
              state_.position_s);
    mpv_free(version);
    if (desktop) pick_audio_device(j.value("monitor_sound", true));
    if (video_ && !hdmi_ && !make_render()) return;
    for (const auto& p : j.value("properties", json::array())) set_now(p[0].get<std::string>(), p[1].get<std::string>());
    if (!crop_.empty() || (video_ && !hdmi_)) set_now("vf", filters());
    deinterlace_ = get_now("deinterlace") == "yes";
    if (video_) mpv_hook_add(mpv_, 0, "on_preloaded", 0);
    for (const char* name : {"time-pos", "duration", "pause", "paused-for-cache", "vid", "aid", "seekable", "vo-configured", "frame-drop-count",
                             "decoder-frame-drop-count", "current-ao", "audio-device"})
      watch(name);
    if (url_.rfind("http", 0) == 0 && url_.find(".m3u8") != std::string::npos) lookup_ = look_up(url_, j, bitrate_limit(), wake_);
    else load(url_);
  }

  void load(const std::string& address) {
    char at[64];
    // Even "start=0" is a seek, and a seek to the start of an HLS film can skip its first part.
    std::snprintf(at, sizeof at, state_.position_s > 0 ? "start=%.2f" : "start=none", state_.position_s);
    const char* now[] = {"loadfile", address.c_str(), "replace", "-1", at, nullptr};
    const char* before_038[] = {"loadfile", address.c_str(), "replace", at, nullptr};
    const bool old = mpv_client_api_version() < MPV_MAKE_VERSION(2, 3);
    if (const int rc = mpv_command_async(mpv_, 0, old ? before_038 : now); rc < 0) fail(std::string("cannot open the stream: ") + mpv_error_string(rc));
  }

  // Handles what mpv has to say.
  const State& poll() {
    while (mpv_) {
      mpv_event* e = mpv_wait_event(mpv_, 0);
      if (!e || e->event_id == MPV_EVENT_NONE) break;
      handle(e);
    }
    if (lookup_) looked_up();
    if (decoder_is_short() && state_.direct) state_.decoder_failed = true;
    const auto now = Clock::now();
    if (!mpv_ || std::chrono::duration<double>(now - looked_at_).count() < 0.25) return state_;
    looked_at_ = now;
    if (!playing_) playing_at_ = now;
    const double playing = std::chrono::duration<double>(now - playing_at_).count();
    if (!value("time-pos").empty()) state_.position_s = number("time-pos");
    if (!value("duration").empty()) state_.duration_s = number("duration");
    if (!value("pause").empty()) state_.paused = value("pause") == "yes";
    state_.buffering = value("paused-for-cache") == "yes";
    state_.has_video = video_ && number("vid") > 0;
    state_.has_audio = number("aid") > 0;
    state_.seekable = value("seekable") == "yes";
    if (!logged_ && playing_ && (!value("current-ao").empty() || playing > 1)) {
      logged_ = true;
      const std::string ao = value("current-ao");
      log::info("player: playing after %.1f s, audio output %s, device %s", first_picture_, ao.empty() ? "none" : ao.c_str(), value("audio-device").c_str());
    }
    for (const auto& [what, is, was] : {std::tuple{"paused", state_.paused, &was_paused_}, {"waiting for data", state_.buffering, &was_buffering_}}) {
      if (playing_ && is != *was) log::info("player: %s%s at %.0f s", is ? "" : "no longer ", what, state_.position_s);
      *was = is;
    }
    if (playing > 5 && late_at_start_ < 0) late_at_start_ = static_cast<long>(number("frame-drop-count"));
    // Playing, but the time stands still: the hardware decoder hangs.
    if (!state_.direct || !state_.loaded || state_.paused || state_.buffering || state_.ended || state_.failed || state_.position_s != moved_to_) {
      moved_to_ = state_.position_s;
      moved_at_ = now;
    } else if (std::chrono::duration<double>(now - moved_at_).count() > 6 && !state_.decoder_failed) {
      log::warn("player: the hardware decoder hangs");
      state_.decoder_failed = true;
    }
    // The film goes on, but its picture did not open. Never asked before it plays: a slow channel has no picture yet.
    if (hdmi_ && had_picture_ && !checked_ && playing > 3) {
      checked_ = true;
      if (!state_.has_video || value("vo-configured") != "yes") {
        log::warn("player: no picture on the monitor");
        (state_.direct ? state_.decoder_failed : state_.picture_failed) = true;
      }
    }
    if (window_.lost()) state_.picture_failed = true;
    if (on_window_ && playing_ && std::chrono::duration<double>(now - late_at_).count() >= 5) {
      const long late = static_cast<long>(number("frame-drop-count"));
      if (late_at_ != Clock::time_point{} && late - late_ > 60) window_.too_slow();
      late_ = late;
      late_at_ = now;
    }
    return state_;
  }

  void size(int w, int h) {
    if (w <= 0 || h <= 0 || static_cast<size_t>(w) * 2 * static_cast<size_t>(h) > Pictures::kRoom) return;
    w_ = w, h_ = h;
    draw_ = true;
  }

  // The small screen.
  void draw() {
    if (!render_ || hdmi_ || !w_) return;
    if (mpv_render_context_update(render_) & MPV_RENDER_UPDATE_FRAME) draw_ = true;
    if (!draw_ || !playing_) return;
    draw_ = false;
    const uint32_t newest = pictures_->newest, reading = pictures_->reading;
    uint32_t place = 0;
    while ((newest && place == newest % 4) || place + 1 == reading) ++place;
    int size[] = {w_, h_};
    size_t stride = static_cast<size_t>(w_) * 2;
    mpv_render_param params[] = {{MPV_RENDER_PARAM_SW_SIZE, size},
                                 {MPV_RENDER_PARAM_SW_FORMAT, const_cast<char*>("rgb565")},
                                 {MPV_RENDER_PARAM_SW_STRIDE, &stride},
                                 {MPV_RENDER_PARAM_SW_POINTER, pictures_->pixels[place]},
                                 {MPV_RENDER_PARAM_INVALID, nullptr}};
    if (mpv_render_context_render(render_, params) < 0) return;
    pictures_->newest = (newest / 4 + 1) * 4 + place;
    state_.started = true;
  }

  // False: refused. Waits up to 0.08 s for mpv, so that the app hears of it in time.
  bool set(std::string name, std::string text) {
    if (!mpv_) return false;
    if (name == "crop") {
      crop_ = text;
      name = state_.direct ? "video-crop" : "vf";
      text = state_.direct ? cropped() : filters();
      write_subtitles();
    }
    if (subtitles_ && name == "sub-visibility") {
      show_subtitles_ = text == "yes";
      write_subtitles();
      return true;
    }
    const char* v = text.c_str();
    int rc = mpv_set_property_async(mpv_, ++asked_, name.c_str(), MPV_FORMAT_STRING, &v);
    if (rc >= 0) {
      waiting_ = asked_;
      answer_ = 0;
      pump([this] { return waiting_ == 0; });
      rc = waiting_ == 0 ? answer_ : 0;
      waiting_ = 0;
    }
    if (rc < 0) log::warn("mpv property %s=%s: %s", name.c_str(), text.c_str(), mpv_error_string(rc));
    return rc >= 0;
  }
  void tell(const std::string& name, const std::string& text) {
    const char* v = text.c_str();
    if (mpv_) mpv_set_property_async(mpv_, 0, name.c_str(), MPV_FORMAT_STRING, &v);
  }
  std::string get(const std::string& name) {
    if (!mpv_) return "";
    if (subtitles_ && name == "sub-visibility") return show_subtitles_ ? "yes" : "no";
    if (!values_.count(name)) {
      watch(name);
      pump([&] { return values_.count(name) > 0; });
    }
    return value(name);
  }
  void command(const std::vector<std::string>& words) {
    std::vector<const char*> args;
    for (const auto& w : words) args.push_back(w.c_str());
    args.push_back(nullptr);
    if (mpv_ && !words.empty()) mpv_command_async(mpv_, 0, args.data());
  }

 private:
  void wake() {
    const uint64_t one = 1;
    (void)!write(wake_, &one, sizeof one);
  }

  void fail(const std::string& why) {
    log::error("player: %s", why.c_str());
    state_.failed = true;
    state_.error = why;
  }

  void options(const json& j, bool desktop) {
    const auto opt = [this](const char* k, const char* v) {
      if (const int rc = mpv_set_option_string(mpv_, k, v); rc < 0) log::warn("mpv option %s=%s rejected: %s", k, v, mpv_error_string(rc));
    };
    for (const char* k : {"config", "terminal", "load-scripts", "ytdl", "input-default-bindings", "input-vo-keyboard", "osc", "keep-open", "hwdec"}) opt(k, "no");
    no_scripts(mpv_);
    opt("idle", "yes");  // keep the core alive after the end, so it never shuts down under us
    if (const std::string agent = j.value("agent", ""); !agent.empty()) opt("user-agent", agent.c_str());
    // A film that drops goes on where it was. Not for channels, and never "reconnect_streamed": many servers send a
    // channel's playlist without its length, and FFmpeg then takes the end of it for a lost connection and asks again for
    // ever. A channel that drops is tuned in again by the app.
    if (!live_ && url_.find(".m3u8") == std::string::npos) opt("stream-lavf-o", "reconnect=1,reconnect_delay_max=4");
    // RAM limits. mpv's defaults (150 MiB + 50 MiB of cache) are far too much for a 512 MB device.
    opt("cache", j.value("local", false) ? "auto" : "yes");
    opt("demuxer-max-bytes", !video_ ? "4MiB" : hdmi_ ? "16MiB" : "12MiB");
    opt("demuxer-max-back-bytes", "2MiB");
    opt("demuxer-readahead-secs", "20");
    opt("network-timeout", live_ ? "10" : "20");
    if (live_) {
      static const char* const secs[] = {"2", "5", "12"};
      static const char* const wait[] = {"1", "2", "5"};
      const int b = std::clamp(j.value("buffer", 1), 0, 2);
      opt("cache-secs", secs[b]);
      opt("demuxer-readahead-secs", secs[b]);
      opt("cache-pause-initial", "yes");
      opt("cache-pause-wait", wait[b]);
    }
    // The small screen gains nothing from a big variant, and 1080p is too much for the Zero on the monitor.
    opt("hls-bitrate", hdmi_ ? std::to_string(kChannelBitrate).c_str() : "min");
    const char* ao = APP_GETENV("AO");
    if (!desktop && hdmi_ && j.value("monitor_sound", true)) {
      // The monitor's speakers: the vc4 HDMI sound card, straight through ALSA.
      opt("ao", ao ? ao : "alsa");
      opt("audio-device", "alsa/hdmi:CARD=vc4hdmi,DEV=0");
    } else {
      opt("ao", ao ? ao : "pipewire,pulse,alsa,");  // on the desktop the device is picked below
      opt("audio-device", "auto");
    }
    opt("volume-max", "200");
    opt("volume", std::to_string(std::clamp(j.value("volume", 100), 0, 200)).c_str());
    if (!video_) {
      opt("vid", "no");
      opt("vo", "null");
      opt("audio-display", "no");
    } else {
      opt("audio-buffer", "0.5");  // with the desktop running the processor is busy, and 0.2 s ran dry
      opt("vd-lavc-threads", "4");
      opt("vd-lavc-fast", "yes");
      opt("vd-lavc-skiploopfilter", hdmi_ || !j.value("shortcuts", true) ? "nonref" : "all");
      opt("framedrop", hdmi_ ? "vo" : "decoder+vo");
      opt("sws-fast", "yes");
      if (hdmi_) opt("sws-allow-zimg", "no");  // half the work of zimg on the Zero
      opt("sws-scaler", "fast-bilinear");
      opt("vo", !hdmi_ || !wayland_.empty() ? "libmpv" : desktop ? "x11" : "gpu,drm");  // see choose()
    }
    if (hdmi_) {
      opt("title", APP_NAME);
      opt("wayland-app-id", APP_NAME);
      opt("fullscreen", "yes");
      // The first window at the size of the screen: a small one can keep its place in the middle when it grows.
      opt("geometry", "100%x100%");
      opt("border", "no");
      opt("cursor-autohide", "always");
      if (!desktop) {
        opt("gpu-context", "drm");
        if (const std::string card = j.value("card", ""); !card.empty()) opt("drm-device", card.c_str());
        if (const std::string c = j.value("connector", ""); !c.empty()) opt("drm-connector", c.c_str());
      }
    }
    // Node lists, not the string form: a header can contain commas, an address colons.
    list("http-header-fields", j.value("headers", std::vector<std::string>()));
    list("audio-files", j.value("audio", std::vector<std::string>()));
  }

  void list(const char* name, const std::vector<std::string>& texts) {
    if (texts.empty()) return;
    std::vector<mpv_node> items(texts.size());
    for (size_t i = 0; i < texts.size(); ++i) {
      items[i].format = MPV_FORMAT_STRING;
      items[i].u.string = const_cast<char*>(texts[i].c_str());
    }
    mpv_node_list all{static_cast<int>(items.size()), items.data(), nullptr};
    mpv_node node{};
    node.format = MPV_FORMAT_NODE_ARRAY;
    node.u.list = &all;
    if (const int rc = mpv_set_option(mpv_, name, MPV_FORMAT_NODE, &node); rc < 0) log::warn("mpv option %s rejected: %s", name, mpv_error_string(rc));
  }

  bool make_render() {
    mpv_render_param params[] = {{MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_SW)}, {MPV_RENDER_PARAM_INVALID, nullptr}};
    if (const int rc = mpv_render_context_create(&render_, mpv_, params); rc < 0) {
      render_ = nullptr;
      fail(std::string("cannot draw: ") + mpv_error_string(rc));
      return false;
    }
    if (!hdmi_) mpv_render_context_set_update_callback(render_, [](void* self) { static_cast<Engine*>(self)->wake(); }, this);
    return true;
  }

  // The file is open, nothing is decoded yet, and mpv waits for us: how to decode and show it.
  void choose() {
    int w = 0, h = 0;
    double fps = 0;
    std::string codec, profile;
    const long most = bitrate_limit();
    long rate = -1;
    const json tracks = json::parse(get_now("track-list"), nullptr, false);
    for (const auto& t : tracks.is_array() ? tracks : json::array()) {
      if (t.value("type", "") != "video") continue;
      const long r = t.value("hls-bitrate", 0L);
      const int tw = t.value("demux-w", 0), th = t.value("demux-h", 0);
      // As mpv chooses: the best variant within the limit, else the smallest one. Without variants, the first track.
      const bool fits = r <= most, had = rate >= 0 && rate <= most;
      if (rate >= 0 && !(r > 0 && (fits != had ? fits : fits ? r > rate : r < rate))) continue;
      rate = r, w = tw, h = th, fps = t.value("demux-fps", 0.0);
      codec = t.value("codec", ""), profile = t.value("codec-profile", "");
      had_picture_ = true;
    }
    if (!had_picture_) return;
    const char* forced = APP_GETENV("HDMI_WINDOW");  // tests: "direct" or "plain"
    const bool eight_bits = profile.find("10") == std::string::npos && profile.find("4:") == std::string::npos;
    int buffers = decoder_pictures(w, h);
    if (const char* n = APP_GETENV("PICTURES"); n && buffers) buffers = std::atoi(n);  // tests
    state_.direct = hdmi_ && !wayland_.empty() && codec == "h264" && eight_bits && buffers && !processor_ && !deinterlace_;
    if (forced && hdmi_) state_.direct = std::string(forced) == "direct";
    log::info("player: open after %.1f s: %s %dx%d, %.0f pictures/s: %s", seconds(began_), codec.c_str(), w, h, fps,
              state_.direct ? ("decoded by the hardware, " + std::to_string(buffers) + " buffers, straight to the desktop").c_str() : "decoded by the processor");
    if (state_.direct) {
      hold_decoder_memory();  // what is still missing
      set_now("vo", "dmabuf-wayland");
      set_now("hwdec", "v4l2m2m");
      set_now("hwdec-extra-frames", "0");
      // One more than wanted: FFmpeg adds its extra_hw_frames, which is -1 when nobody sets it. With three pictures in all
      // the decoder hung on the Zero.
      if (!forced) set_now("vd-lavc-o", "pixel_format=bgr0,num_output_buffers=2,num_capture_buffers=" + std::to_string(buffers + 1));
      if (!crop_.empty()) set_now("vf", ""), set_now("video-crop", cropped());
      show_subtitles_ = get_now("sub-visibility") == "yes";
      set_now("sub-visibility", "no");
      font_ = get_now("sub-font"), fonts_dir_ = get_now("sub-fonts-dir");
      subtitles_ = std::make_unique<Subtitles>();
      for (const char* name : {"sub-text", "sub-scale", "current-tracks/sub/codec", "video-params/w", "video-params/h", "video-params/par"}) watch(name);
      return;
    }
    release_decoder_memory();  // the processor needs all there is
    const double load = static_cast<double>(w) * h * fps;
    if (load > kSmooth) {
      state_.heavy = std::to_string(w) + "x" + std::to_string(h) + " at " + std::to_string(static_cast<int>(fps + 0.5)) + " pictures a second";
      if (load > kPossible) {
        fail("too much for the Zero: " + state_.heavy);
        command({"stop"});
        return;
      }
      set_now("vd-lavc-skiploopfilter", "all");
      set_now("vd-lavc-skipframe", "nonref");
      set_now("framedrop", "decoder+vo");
    }
    if (hdmi_ && !wayland_.empty()) {
      std::string why;
      if (!make_render()) return;
      if (!(on_window_ = window_.start(render_, socket_, why))) {
        log::error("player: no window on the monitor: %s", why.c_str());
        state_.picture_failed = true;
      }
    }
  }

  long bitrate_limit() {  // the app may have set its own
    const std::string limit = get_now("hls-bitrate");
    return limit == "max" || limit == "no" ? LONG_MAX : std::strtol(limit.c_str(), nullptr, 10);
  }

  void looked_up() {
    std::string playlist, error;
    {
      std::lock_guard<std::mutex> lock(lookup_->mutex);
      if (!lookup_->done) return;
      playlist = lookup_->playlist, error = lookup_->error;
    }
    lookup_ = nullptr;
    log::info("player: playlist after %.1f s%s", seconds(began_), playlist.empty() ? "" : ", took one variant");
    if (!error.empty()) return fail(error);
    if (!playlist.empty()) {
      // In a file: FFmpeg takes only what is called .m3u8 for a channel's playlist, and nothing from memory.
      char name[] = "/tmp/" APP_NAME "-XXXXXX.m3u8";
      const int fd = mkostemps(name, 5, O_CLOEXEC);
      if (fd >= 0) {
        own_playlist_ = name;
        const bool ok = write(fd, playlist.data(), playlist.size()) == static_cast<ssize_t>(playlist.size());
        close(fd);
        if (!ok) forget_playlist();
      }
    }
    if (own_playlist_.empty()) return load(url_);
    set_now("demuxer-lavf-o", "protocol_whitelist=[file,http,https,tcp,tls,crypto,data,httpproxy]");  // from a file, FFmpeg allows no network
    set_now("force-media-title", url_);
    load(own_playlist_);
  }
  void forget_playlist() {
    if (!own_playlist_.empty()) unlink(own_playlist_.c_str());
    own_playlist_.clear();
  }

  void write_subtitles() {
    if (!subtitles_) return;
    // Subtitles that are pictures (DVD, Blu-ray, digital TV) come without text.
    const std::string codec = value("current-tracks/sub/codec");
    if (show_subtitles_ && (codec == "hdmv_pgs_subtitle" || codec == "dvd_subtitle" || codec == "dvb_subtitle" || codec == "xsub") && !state_.needs_processor) {
      log::warn("player: %s only works with the processor", codec.c_str());
      state_.needs_processor = true;
      return;
    }
    Subtitles::Look look;
    if (show_subtitles_) look.text = value("sub-text");
    look.w = static_cast<int>(number("video-params/w")), look.h = static_cast<int>(number("video-params/h"));
    look.pixel_aspect = number("video-params/par");
    if (const double s = number("sub-scale"); s > 0) look.scale = s;
    int w = 0, h = 0;
    if (!crop_.empty() && std::sscanf(crop_size(crop_, look.w, look.h, look.pixel_aspect).c_str(), "%dx%d", &w, &h) == 2)
      look.left = (look.w - w) / 2, look.top = (look.h - h) / 2;
    look.font = font_, look.fonts_dir = fonts_dir_;
    subtitles_->show(look);
  }
  std::string cropped() { return crop_size(crop_, static_cast<int>(number_now("video-params/w", "demux-w")), static_cast<int>(number_now("video-params/h", "demux-h")), std::strtod(get_now("video-params/par").c_str(), nullptr)); }
  double number_now(const char* name, const char* before) {
    const std::string v = get_now(name);
    return std::strtod((v.empty() ? get_now(std::string("track-list/0/") + before) : v).c_str(), nullptr);
  }
  std::string filters() const {
    std::string f;
    if (!crop_.empty()) f = "crop=w='min(iw,ih*" + crop_ + "/sar)':h='min(ih,iw*sar/(" + crop_ + "))'";
    // The small screen gets a small picture right after decoding.
    if (!hdmi_) f += std::string(f.empty() ? "" : ",") + "scale=w=320:h=170:force_original_aspect_ratio=decrease:force_divisible_by=2:flags=fast_bilinear";
    return f.empty() ? f : "lavfi=[" + f + "]";
  }

  // Before a file is open, or while mpv waits for us, asking it directly is fine.
  void set_now(const std::string& name, const std::string& text) {
    if (const int rc = mpv_set_property_string(mpv_, name.c_str(), text.c_str()); rc < 0) log::warn("mpv property %s=%s: %s", name.c_str(), text.c_str(), mpv_error_string(rc));
  }
  std::string get_now(const std::string& name) {
    char* v = mpv_get_property_string(mpv_, name.c_str());
    const std::string text = v ? v : "";
    mpv_free(v);
    return text;
  }

  void pick_audio_device(bool monitor) {
    const Sound sound = find_sound(mpv_, monitor);
    if (sound.stereo) mpv_set_property_string(mpv_, "audio-channels", "stereo");  // what was tried, and what every TV takes
    if (sound.device.empty()) return;
    log::info("player: sound to %s", sound.device.c_str());
    if (!APP_GETENV("AO")) mpv_set_property_string(mpv_, "ao", audio_outputs_for(sound.device).c_str());
    mpv_set_property_string(mpv_, "audio-device", sound.device.c_str());
  }

  // mpv tells about changes by itself from now on, so that nobody has to wait for it.
  void watch(const std::string& name) { mpv_observe_property(mpv_, 0, name.c_str(), MPV_FORMAT_STRING); }
  std::string value(const std::string& name) const {
    const auto it = values_.find(name);
    return it == values_.end() ? "" : it->second;
  }
  double number(const std::string& name) const { return std::strtod(value(name).c_str(), nullptr); }

  // Handles events until `done`, but not for long: mpv may hang.
  void pump(const std::function<bool()>& done) {
    const auto until = Clock::now() + std::chrono::milliseconds(80);
    while (!done()) {
      const double left = std::chrono::duration<double>(until - Clock::now()).count();
      if (left <= 0) return;
      mpv_event* e = mpv_wait_event(mpv_, left);
      if (e && e->event_id != MPV_EVENT_NONE) handle(e);
    }
  }

  void handle(mpv_event* e) {
    switch (e->event_id) {
      case MPV_EVENT_PROPERTY_CHANGE: {
        auto* p = static_cast<mpv_event_property*>(e->data);
        // The counts are gone at the end of the file, but the log wants them.
        if (p->format != MPV_FORMAT_STRING && std::strstr(p->name, "drop-count")) break;
        values_[p->name] = p->format == MPV_FORMAT_STRING && p->data ? *static_cast<char**>(p->data) : "";
        if (subtitles_ && (std::strstr(p->name, "sub") || std::strstr(p->name, "video-params"))) write_subtitles();
        break;
      }
      case MPV_EVENT_SET_PROPERTY_REPLY:
        if (waiting_ && e->reply_userdata == waiting_) waiting_ = 0, answer_ = e->error;
        break;
      case MPV_EVENT_LOG_MESSAGE: {
        auto* m = static_cast<mpv_event_log_message*>(e->data);
        log::warn("mpv/%s: %s", m->prefix, trimmed(m->text).c_str());
        break;
      }
      case MPV_EVENT_HOOK:
        choose();
        mpv_hook_continue(mpv_, static_cast<mpv_event_hook*>(e->data)->id);
        break;
      case MPV_EVENT_FILE_LOADED: state_.loaded = true, forget_playlist(); break;
      case MPV_EVENT_PLAYBACK_RESTART:
        if (!video_ || hdmi_ || !had_picture_) state_.started = true;
        if (!playing_) first_picture_ = seconds(began_);
        playing_ = true;
        break;
      case MPV_EVENT_END_FILE: {
        auto* end = static_cast<mpv_event_end_file*>(e->data);
        if (end->reason == MPV_END_FILE_REASON_EOF) state_.ended = true;
        else if (end->reason == MPV_END_FILE_REASON_ERROR && !own_playlist_.empty() && !state_.loaded && !state_.direct && !state_.failed) {
          log::warn("player: %s, once more with the whole playlist", mpv_error_string(end->error));
          forget_playlist();
          set_now("demuxer-lavf-o", "");
          load(url_);
        } else if (end->reason == MPV_END_FILE_REASON_ERROR) {
          state_.error = std::string("playback error: ") + mpv_error_string(end->error);
          log::error("%s", state_.error.c_str());
          // The window or the decoder did not open: mpv has several errors for that. The other way is worth a try.
          (state_.direct && !playing_ ? state_.decoder_failed : state_.failed) = true;
        }
        break;
      }
      case MPV_EVENT_SHUTDOWN:
        if (!state_.ended) fail("player stopped");
        break;
      default: break;
    }
  }

  const int wake_;
  Pictures* const pictures_;
  mpv_handle* mpv_ = nullptr;
  mpv_render_context* render_ = nullptr;
  WindowVideo window_;
  std::shared_ptr<Lookup> lookup_;
  std::string own_playlist_;  // the file
  bool was_paused_ = false, was_buffering_ = false;
  std::unique_ptr<Subtitles> subtitles_;  // with the hardware decoder
  bool show_subtitles_ = true;
  std::string font_, fonts_dir_;
  Clock::time_point began_{};
  double first_picture_ = 0;
  std::string url_, crop_, wayland_, socket_;
  bool video_ = false, hdmi_ = false, live_ = false, processor_ = false, deinterlace_ = false;
  std::map<std::string, std::string> values_;  // of the properties mpv was asked to tell about
  uint64_t asked_ = 0, waiting_ = 0;           // set(): the last question, and the one without an answer
  int answer_ = 0;
  State state_;
  int w_ = 0, h_ = 0;  // of the small screen
  bool draw_ = false, playing_ = false, had_picture_ = false, checked_ = false, on_window_ = false, logged_ = false;
  double moved_to_ = -1;
  long late_ = 0, late_at_start_ = -1;
  Clock::time_point looked_at_{}, playing_at_{}, moved_at_{}, late_at_{};
};

json describe(const State& s) {
  return {{"position", s.position_s}, {"duration", s.duration_s}, {"paused", s.paused}, {"buffering", s.buffering}, {"started", s.started},
          {"ended", s.ended}, {"failed", s.failed}, {"loaded", s.loaded}, {"video", s.has_video}, {"audio", s.has_audio},
          {"seekable", s.seekable}, {"error", s.error}, {"direct", s.direct}, {"decoder_failed", s.decoder_failed},
          {"needs_processor", s.needs_processor}, {"picture_failed", s.picture_failed}, {"heavy", s.heavy}};
}

}  // namespace

int player_main(int socket, int memory) {
  // Every video brings new threads, and glibc gives them heaps of their own that never shrink: after 30 channel changes the
  // player kept 80 MB instead of 23, and the Zero spent its time swapping. Big blocks now go back to the system at once.
  mallopt(M_ARENA_MAX, 2);
  mallopt(M_MMAP_THRESHOLD, 128 * 1024);
  // When the Zero runs out of memory, the player goes, and not the desktop or the network.
  if (std::FILE* f = std::fopen("/proc/self/oom_score_adj", "w")) std::fputs("800", f), std::fclose(f);
  void* at = mmap(nullptr, sizeof(Pictures), PROT_READ | PROT_WRITE, MAP_SHARED, memory, 0);
  const int wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (at == MAP_FAILED || wake < 0) return 1;
  std::unique_ptr<Engine> engine;  // one for each video
  json said;
  auto said_at = Clock::now();
  bool monitor = false;
  int holding = 0;  // attempts left to get the decoder's memory
  for (;;) {
    pollfd p[] = {{socket, POLLIN, 0}, {wake, POLLIN, 0}};
    ::poll(p, 2, engine ? 100 : holding > 0 ? 1000 : -1);
    uint64_t n;
    (void)!read(wake, &n, sizeof n);
    for (;;) {
      json j;
      const Heard h = hear(socket, j);
      if (h == Heard::Gone) return 0;
      if (h != Heard::Something) break;
      if (!j.is_object()) continue;
      const std::string what = j.value("do", ""), name = j.value("name", "");
      if (what == "prepare") {
        monitor = j.value("hdmi", false) && !j.value("wayland", std::vector<std::string>()).empty();
        if (monitor) holding = hold_decoder_memory() ? 0 : 60;
        else release_decoder_memory(), holding = 0;
        prepare(j);
      } else if (what == "start") {
        engine = std::make_unique<Engine>(wake, static_cast<Pictures*>(at));
        said = nullptr;
        monitor = j.value("hdmi", false) && !j.value("wayland", std::vector<std::string>()).empty();
        if (monitor) hold_decoder_memory();  // opening the file fills the memory, too
        else release_decoder_memory();
        engine->start(j);
      } else if (what == "stop") {
        engine = nullptr;
        malloc_trim(0);
        if (monitor) holding = hold_decoder_memory() ? 0 : 60;
        tell(socket, {{"stopped", true}});
      } else if (!engine) {
        continue;
      } else if (what == "size") {
        engine->size(j.value("w", 0), j.value("h", 0));
      } else if (what == "set") {
        tell(socket, {{"answer", j.value("ask", 0u)}, {"ok", engine->set(name, j.value("value", ""))}});
      } else if (what == "tell") {
        engine->tell(name, j.value("value", ""));
      } else if (what == "get") {
        tell(socket, {{"answer", j.value("ask", 0u)}, {"name", name}, {"value", engine->get(name)}});
      } else if (what == "command") {
        engine->command(j.value("words", std::vector<std::string>()));
      }
    }
    if (!engine) {
      if (holding > 0 && hold_decoder_memory()) holding = 0;
      else if (holding > 0 && --holding == 0) log::warn("player: graphics memory is short, 720p may not play well");
      continue;
    }
    json now = describe(engine->poll());
    engine->draw();
    if (now != said || Clock::now() - said_at > std::chrono::seconds(1)) {
      tell(socket, {{"state", now}});
      said = std::move(now);
      said_at = Clock::now();
    }
  }
}

}  // namespace APP_NAMESPACE::player
