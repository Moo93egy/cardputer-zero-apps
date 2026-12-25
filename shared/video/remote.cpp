// The app's side of the player: keeps its process, and ends it by force when it hangs. The process is a program of its
// own, because loading libmpv takes the Zero 4 seconds, and the app is to be there at once.
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>
#include <thread>

#include "video/player.h"
#if APP_WITH_MPV
#include "video/curtain.h"
#include "video/wire.h"
#endif

namespace APP_NAMESPACE::player {
namespace {

#if APP_WITH_MPV
using Clock = std::chrono::steady_clock;
double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

class RemotePlayer : public Player {
 public:
  ~RemotePlayer() override {
    stop();
    if (pid_ > 0) kill(pid_, SIGKILL), ended_within(0.3);
    if (socket_ >= 0) close(socket_);
    if (pictures_) munmap(pictures_, sizeof(Pictures));
    if (memory_ >= 0) close(memory_);
  }

  bool start(const std::string& url, double start_s, bool video, int volume, const std::vector<std::string>& headers, const VideoOut& out,
             const Tuning& tuning) override {
    stop();
    state_ = State{};
    state_.position_s = std::max(0.0, start_s);
    answers_.clear();
    w_ = h_ = 0;
    // The black window first: what opens later comes in front of it.
    if (out.hdmi && !curtain_.is_open() && !out.desktop.wayland_displays.empty()) cover(out);
    pictures_reset();
    if (!alive() && !spawn()) return fail("cannot start the player");
    playing_ = true;
    heard_at_ = Clock::now();
    json options = json::array();
    for (const auto& [name, value] : tuning.properties) options.push_back({name, value});
    json message = where(out);
    message.update({{"do", "start"}, {"url", url}, {"at", start_s}, {"video", video}, {"volume", volume}, {"headers", headers},
                    {"live", tuning.live}, {"processor", tuning.processor}, {"buffer", tuning.buffer}, {"agent", tuning.user_agent},
                    {"local", tuning.local}, {"shortcuts", tuning.strongest_shortcuts}, {"crop", tuning.crop}, {"properties", options}, {"audio", tuning.audio}});
    tell(socket_, message);
    hdmi_ = out.hdmi;
    return true;
  }

  void prepare(const VideoOut& out) override {
    if (playing_) return;
    const json now = where(out);
    if (alive() && now == prepared_) return;
    if (pid_ <= 0 && !spawn()) return;
    prepared_ = now;
    json message = now;
    message["do"] = "prepare";
    tell(socket_, message);
  }

  void stop() override {
    if (playing_) {
      const auto began = Clock::now();
      stopped_ = false;
      tell(socket_, {{"do", "stop"}});
      while (!stopped_ && pid_ > 0) {
        const int left = 1000 - static_cast<int>(since(began) * 1000);
        pollfd p{socket_, POLLIN, 0};
        if (left <= 0 || ::poll(&p, 1, left) <= 0) {
          log::warn("player: does not stop, killing it");
          end();
        } else if (listen() == Heard::Gone) {
          end();
        }
      }
      if (since(began) > 0.5) log::info("player: stopped after %.1f s", since(began));
    }
    playing_ = hdmi_ = false;
  }

  bool active() const override { return playing_; }

  State poll(uint32_t) override {
    dying_.erase(std::remove_if(dying_.begin(), dying_.end(), [](pid_t p) { return waitpid(p, nullptr, WNOHANG) != 0; }), dying_.end());
    while (playing_) {
      const Heard h = listen();
      if (h == Heard::Nothing) break;
      if (h == Heard::Gone) {
        lost("closed unexpectedly");
        break;
      }
    }
    // It speaks once a second. Loading it can take long while the Zero is busy.
    if (playing_ && since(heard_at_) > (heard_ ? 12 : 25)) {
      lost("hangs");
    }
    return state_;
  }

  bool render(uint8_t* to, int w, int h, size_t stride) override {
    if (!playing_ || hdmi_ || static_cast<size_t>(w) * 2 * static_cast<size_t>(h) > Pictures::kRoom) return false;
    if (w != w_ || h != h_) {
      w_ = w, h_ = h;
      tell(socket_, {{"do", "size"}, {"w", w}, {"h", h}});
      return false;
    }
    uint32_t newest = pictures_->newest;
    if (!newest || newest == shown_) return false;
    do {
      newest = pictures_->newest;
      pictures_->reading = newest % 4 + 1;
    } while (newest != pictures_->newest);
    const size_t row = static_cast<size_t>(w) * 2;
    for (int y = 0; y < h; ++y) std::memcpy(to + stride * static_cast<size_t>(y), pictures_->pixels[newest % 4] + row * static_cast<size_t>(y), row);
    pictures_->reading = 0;
    shown_ = newest;
    return true;
  }

  bool set(const std::string& name, const std::string& value) override {
    if (!playing_) return false;
    const json a = ask({{"do", "set"}, {"name", name}, {"value", value}});
    return !a.is_object() || a.value("ok", true);  // no answer yet: it will do it later
  }

  std::string get(const std::string& name) override {
    if (!playing_) return {};
    ask({{"do", "get"}, {"name", name}});
    const auto it = answers_.find(name);
    return it == answers_.end() ? "" : it->second;  // while it is busy: what it said last
  }

  bool command(const std::vector<std::string>& words) override { return playing_ && tell(socket_, {{"do", "command"}, {"words", words}}); }
  void set_paused(bool p) override {
    if (!playing_) return;
    tell(socket_, {{"do", "tell"}, {"name", "pause"}, {"value", p ? "yes" : "no"}});
    state_.paused = p;
  }
  void set_volume(int percent) override {
    if (playing_) tell(socket_, {{"do", "tell"}, {"name", "volume"}, {"value", std::to_string(std::clamp(percent, 0, 200))}});
  }

  void hold_monitor(const VideoOut* out, uint32_t now) override {
    if (!out || !out->hdmi || out->desktop.wayland_displays.empty()) {
      if (!playing_ || !hdmi_) curtain_.close();
      return;
    }
    if (curtain_.is_open() || (playing_ && hdmi_)) return;  // one that opened now would hide the video
    if (static_cast<int32_t>(now - curtain_retry_) >= 0 && !cover(*out)) curtain_retry_ = now + 3000;
  }
  bool holds_monitor() override { return curtain_.is_open(); }

 private:
  static json where(const VideoOut& out) {
    const DesktopSession& d = out.desktop;
    return {{"hdmi", out.hdmi}, {"runtime", d.runtime_dir}, {"wayland", d.wayland_displays}, {"x11", d.x11_display}, {"xauthority", d.xauthority},
            {"card", out.drm_device}, {"connector", out.drm_connector}, {"monitor_sound", out.monitor_sound}};
  }

  // The process is there. It may have died while it had nothing to do.
  bool alive() {
    if (pid_ > 0 && waitpid(pid_, nullptr, WNOHANG) != 0) pid_ = -1;
    return pid_ > 0;
  }
  void end() {
    kill(pid_, SIGKILL);
    if (!ended_within(0.3)) dying_.push_back(pid_);  // waits for the kernel: a drive, say. Nothing holds us up.
    pid_ = -1;
    playing_ = false;
  }
  void pictures_reset() {
    if (pictures_) pictures_->newest = pictures_->reading = 0;
    shown_ = 0;
  }

  bool cover(const VideoOut& out) {
    std::vector<std::string> sockets;
    for (const auto& w : out.desktop.wayland_displays) sockets.push_back(out.desktop.runtime_dir + "/" + w);
    std::string why;
    const bool ok = curtain_.open(sockets, why);
    if (ok) log::info("player: holding the monitor");
    else if (why != curtain_error_) log::warn("player: cannot hold the monitor: %s", why.c_str());
    curtain_error_ = why;
    return ok;
  }

  bool fail(const std::string& why) {
    log::error("player: %s", why.c_str());
    state_.failed = true;
    state_.error = why;
    return false;
  }

  bool spawn() {
    if (!pictures_) {
      memory_ = memfd_create("pictures", MFD_CLOEXEC);
      if (memory_ < 0 || ftruncate(memory_, sizeof(Pictures)) != 0) return false;
      void* at = mmap(nullptr, sizeof(Pictures), PROT_READ | PROT_WRITE, MAP_SHARED, memory_, 0);
      if (at == MAP_FAILED) return false;
      pictures_ = static_cast<Pictures*>(at);
    }
    if (socket_ >= 0) close(socket_);
    socket_ = -1;
    char self[PATH_MAX];
    const ssize_t n = readlink("/proc/self/exe", self, sizeof self - 8);
    if (n <= 0) return false;
    std::strcpy(self + n, "-player");
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0) return false;
    const int room = 1 << 20;
    for (int s : pair) setsockopt(s, SOL_SOCKET, SO_SNDBUF, &room, sizeof room);
    const pid_t parent = getpid();
    pid_ = fork();
    if (pid_ == 0) {
      // Only what is safe between fork and exec in a program with threads.
      prctl(PR_SET_PDEATHSIG, SIGKILL);
      if (getppid() != parent) _exit(1);
      if (dup2(pair[1], 200) < 0 || dup2(memory_, 201) < 0) _exit(1);
      sigset_t none;
      sigemptyset(&none);
      sigprocmask(SIG_SETMASK, &none, nullptr);
      execl(self, self, "--player", "200", "201", static_cast<char*>(nullptr));
      _exit(127);
    }
    close(pair[1]);
    if (pid_ < 0) return close(pair[0]), false;
    socket_ = pair[0];
    heard_ = false;
    heard_at_ = Clock::now();
    return true;
  }

  bool ended_within(double seconds) {
    const auto began = Clock::now();
    do {
      if (waitpid(pid_, nullptr, WNOHANG) != 0) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    } while (since(began) < seconds);
    return false;
  }

  Heard listen() {
    json j;
    const Heard h = hear(socket_, j);
    if (h != Heard::Something || !j.is_object()) return h;
    heard_ = true;
    heard_at_ = Clock::now();
    waited_in_vain_ = false;
    if (const auto s = j.find("state"); s != j.end()) {
      State& t = state_;
      t.position_s = s->value("position", t.position_s), t.duration_s = s->value("duration", 0.0);
      t.paused = s->value("paused", false), t.buffering = s->value("buffering", false), t.started = s->value("started", false);
      t.ended = s->value("ended", false), t.failed = s->value("failed", false), t.loaded = s->value("loaded", false);
      t.has_video = s->value("video", false), t.has_audio = s->value("audio", false), t.seekable = s->value("seekable", false);
      t.direct = s->value("direct", false), t.decoder_failed = s->value("decoder_failed", false);
      t.picture_failed = s->value("picture_failed", false);
      t.error = s->value("error", ""), t.heavy = s->value("heavy", "");
    }
    if (j.contains("stopped")) stopped_ = true;
    if (j.contains("answer")) {
      if (j.contains("name")) answers_[j.value("name", "")] = j.value("value", "");
      if (j.value("answer", 0u) == asked_) answer_ = j;
    }
    return h;
  }

  // Waits a moment for the answer, but not again before it has said something.
  json ask(json question) {
    question["ask"] = ++asked_;
    answer_ = nullptr;
    if (!tell(socket_, question) || waited_in_vain_) return nullptr;
    const auto began = Clock::now();
    while (answer_.is_null()) {
      const int left = 100 - static_cast<int>(since(began) * 1000);
      pollfd p{socket_, POLLIN, 0};
      if (left <= 0 || ::poll(&p, 1, left) <= 0) {
        waited_in_vain_ = true;
        break;
      }
      if (listen() == Heard::Gone) break;  // poll() deals with it
    }
    return answer_;
  }

  void lost(const char* how) {
    log::error("player: %s", how);
    end();
    if (state_.direct) state_.decoder_failed = true;
    else if (!state_.ended) state_.failed = true, state_.error = std::string("the player ") + how;
  }

  pid_t pid_ = -1;
  int socket_ = -1, memory_ = -1;
  std::vector<pid_t> dying_;
  Pictures* pictures_ = nullptr;
  uint32_t shown_ = 0, asked_ = 0;
  int w_ = 0, h_ = 0;
  bool playing_ = false, stopped_ = false, hdmi_ = false, heard_ = false, waited_in_vain_ = false;
  Clock::time_point heard_at_;
  json answer_, prepared_;
  std::map<std::string, std::string> answers_;
  State state_;
  tv::Curtain curtain_;
  uint32_t curtain_retry_ = 0;
  std::string curtain_error_;
};

#else
// Used when the build has no libmpv: says so on the screen.
class MissingPlayer : public Player {
 public:
  bool start(const std::string&, double, bool, int, const std::vector<std::string>&, const VideoOut&,
             const Tuning&) override {
    log::error("player: this build has no media engine (libmpv)");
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
  bool set(const std::string&, const std::string&) override { return false; }
  std::string get(const std::string&) override { return {}; }
  bool command(const std::vector<std::string>&) override { return false; }
  void set_volume(int) override {}

 private:
  State state_;
};

#endif

}  // namespace

std::unique_ptr<Player> make_player() {
#if APP_WITH_MPV
  return std::make_unique<RemotePlayer>();
#else
  return std::make_unique<MissingPlayer>();
#endif
}

bool has_media_engine() { return APP_WITH_MPV != 0; }

}  // namespace APP_NAMESPACE::player
