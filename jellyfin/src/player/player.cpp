#include "player/player.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/log.h"

#if FINCH_WITH_MPV
#include <mpv/client.h>
#include <mpv/render.h>
#endif

namespace finch::player {
namespace {

// Stand-in engine: time moves while "playing". No network, no decoding.
class FakePlayer : public Player {
 public:
  bool start(const std::string& url, double start_s, bool video, int, const std::vector<std::string>&) override {
    log::info("fake player: %s", log::redact(url).c_str());
    state_ = State{};
    state_.position_s = start_s;
    state_.duration_s = video ? 42 * 60 : 215;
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
    if (state_.position_s >= state_.duration_s) {
      state_.position_s = state_.duration_s;
      state_.ended = true;
    }
    return state_;
  }
  bool render(uint8_t* buf, int w, int h, size_t stride) override {
    if (!video_ || !active_) return false;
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

 private:
  State state_;
  bool active_ = false;
  bool video_ = false;
  uint32_t last_ = 0;
};

// Used when the build has no libmpv and playback was not asked to be faked: says so on screen
// instead of showing the demo picture (which looked like broken playback on the device).
class MissingPlayer : public Player {
 public:
  bool start(const std::string&, double, bool, int, const std::vector<std::string>&) override {
    log::error("player: this build of Finch has no media engine (libmpv)");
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

 private:
  State state_;
};

#if FINCH_WITH_MPV
class MpvPlayer : public Player {
 public:
  ~MpvPlayer() override { stop(); }

  bool start(const std::string& url, double start_s, bool video, int volume,
             const std::vector<std::string>& headers) override {
    stop();
    state_ = State{};
    video_ = video;
    logged_ao_ = false;
    mpv_ = mpv_create();
    if (!mpv_) return fail("cannot create the player");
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
    opt("hwdec", "no");  // software decode: the stream is small, and v4l2m2m has been flaky on the Pi
    // RAM limits. mpv's defaults (150 MiB + 50 MiB of cache) are far too much for a 512 MB device.
    opt("cache", "yes");
    opt("demuxer-max-bytes", "12MiB");
    opt("demuxer-max-back-bytes", "2MiB");
    opt("demuxer-readahead-secs", "20");
    opt("network-timeout", "20");
    opt("audio-device", "auto");
    // Same output order as PodShelf (works on the device); FINCH_AO overrides, e.g. FINCH_AO=alsa.
    if (const char* ao = std::getenv("FINCH_AO"); ao && *ao) opt("ao", ao);
    else opt("ao", "pipewire,pulse,alsa,");
    opt("volume-max", "100");
    if (video) {
      opt("vo", "libmpv");
      opt("vf", "scale=w=320:h=170:force_original_aspect_ratio=decrease:force_divisible_by=2:flags=fast_bilinear");
      opt("framedrop", "vo");
      opt("vd-lavc-threads", "2");
    } else {
      opt("vid", "no");
      opt("vo", "null");
      opt("audio-display", "no");
    }
    if (!headers.empty()) {
      // A node list, not the string form: the Jellyfin auth header itself contains commas.
      std::vector<mpv_node> items(headers.size());
      for (size_t i = 0; i < headers.size(); ++i) {
        items[i].format = MPV_FORMAT_STRING;
        items[i].u.string = const_cast<char*>(headers[i].c_str());
      }
      mpv_node_list list{static_cast<int>(items.size()), items.data(), nullptr};
      mpv_node node;
      node.format = MPV_FORMAT_NODE_ARRAY;
      node.u.list = &list;
      const int rc = mpv_set_option(mpv_, "http-header-fields", MPV_FORMAT_NODE, &node);
      if (rc < 0) log::warn("mpv option http-header-fields rejected: %s", mpv_error_string(rc));
    }
    const int irc = mpv_initialize(mpv_);
    if (irc < 0) return fail(std::string("cannot start the player: ") + mpv_error_string(irc));
    // Warnings too: they name the cause when a stream or the audio output does not open.
    mpv_request_log_messages(mpv_, "warn");
    char* ver = mpv_get_property_string(mpv_, "mpv-version");
    log::info("player: %s, %s, start at %.1fs", ver ? ver : "mpv", video ? "video" : "audio", start_s);
    if (ver) mpv_free(ver);

    if (video) {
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

  void stop() override {
    if (render_) {
      mpv_render_context_free(render_);  // always before the core
      render_ = nullptr;
    }
    if (mpv_) {
      mpv_terminate_destroy(mpv_);
      mpv_ = nullptr;
    }
  }

  bool active() const override { return mpv_ != nullptr; }

  State poll(uint32_t now) override {
    while (mpv_) {
      mpv_event* ev = mpv_wait_event(mpv_, 0);
      if (!ev || ev->event_id == MPV_EVENT_NONE) break;
      if (ev->event_id == MPV_EVENT_LOG_MESSAGE) {
        auto* m = static_cast<mpv_event_log_message*>(ev->data);
        if (m && m->text) log::warn("mpv/%s: %s", m->prefix ? m->prefix : "?", log::redact(m->text).c_str());
      } else if (ev->event_id == MPV_EVENT_PLAYBACK_RESTART) {
        if (!video_) state_.started = true;
        if (!logged_ao_) {
          logged_ao_ = true;
          char* ao = mpv_get_property_string(mpv_, "current-ao");
          log::info("player: playing, audio output %s", ao ? ao : "none");
          if (ao) mpv_free(ao);
        }
      } else if (ev->event_id == MPV_EVENT_END_FILE) {
        auto* e = static_cast<mpv_event_end_file*>(ev->data);
        if (e && e->reason == MPV_END_FILE_REASON_EOF) {
          state_.ended = true;
        } else if (e && e->reason == MPV_END_FILE_REASON_ERROR) {
          state_.failed = true;
          state_.error = std::string("playback error: ") + mpv_error_string(e->error);
          log::error("%s", state_.error.c_str());
        }
      } else if (ev->event_id == MPV_EVENT_SHUTDOWN) {
        if (!state_.ended) {
          state_.failed = true;
          state_.error = "player stopped";
        }
        break;
      }
    }
    if (mpv_ && now - last_props_ >= 250) {
      last_props_ = now;
      double d = 0;
      if (mpv_get_property(mpv_, "time-pos", MPV_FORMAT_DOUBLE, &d) >= 0) state_.position_s = d;
      if (mpv_get_property(mpv_, "duration", MPV_FORMAT_DOUBLE, &d) >= 0) state_.duration_s = d;
      int f = 0;
      if (mpv_get_property(mpv_, "pause", MPV_FORMAT_FLAG, &f) >= 0) state_.paused = f != 0;
      f = 0;
      if (mpv_get_property(mpv_, "paused-for-cache", MPV_FORMAT_FLAG, &f) >= 0) state_.buffering = f != 0;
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
    if (mpv_) mpv_set_property_string(mpv_, "pause", p ? "yes" : "no");
    state_.paused = p;
  }

  void seek_relative(double s) override {
    if (!mpv_) return;
    char amount[32];
    std::snprintf(amount, sizeof(amount), "%.1f", s);
    const char* cmd[] = {"seek", amount, "relative", nullptr};
    mpv_command_async(mpv_, 0, cmd);  // async: a seek on a slow stream never blocks the UI
  }

  void set_volume(int percent) override {
    if (!mpv_) return;
    double v = std::clamp(percent, 0, 100);
    mpv_set_property(mpv_, "volume", MPV_FORMAT_DOUBLE, &v);
  }

 private:
  bool fail(const std::string& what) {
    log::error("player: %s", what.c_str());
    stop();
    state_.failed = true;
    state_.error = what;
    return false;
  }

  mpv_handle* mpv_ = nullptr;
  mpv_render_context* render_ = nullptr;
  State state_;
  bool video_ = false;
  bool logged_ao_ = false;
  uint32_t last_props_ = 0;
};
#endif

}  // namespace

std::unique_ptr<Player> make_player(bool fake) {
  if (fake) return std::make_unique<FakePlayer>();
#if FINCH_WITH_MPV
  return std::make_unique<MpvPlayer>();
#else
  return std::make_unique<MissingPlayer>();
#endif
}

bool has_media_engine() { return FINCH_WITH_MPV != 0; }

}  // namespace finch::player
