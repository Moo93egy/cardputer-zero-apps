// mpv as a child process, driven over its JSON IPC socket (https://mpv.io/manual/stable/#json-ipc).
// Audio only. mpv does the streaming, caching and decoding; this class keeps the playlist position.
#include <fcntl.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <nlohmann/json.hpp>
#include <thread>

#include "player/player.h"

namespace podshelf {

namespace {

using nlohmann::json;

class MpvPlayer : public Player {
 public:
  MpvPlayer() {
    const char* run = std::getenv("XDG_RUNTIME_DIR");
    sock_path_ = std::string(run && *run ? run : "/tmp") + "/podshelf-mpv-" + std::to_string(getpid()) + ".sock";
    signal(SIGPIPE, SIG_IGN);
  }

  ~MpvPlayer() override {
    if (fd_ >= 0) {
      send({"quit"});
      close(fd_);
    }
    if (pid_ > 0) {
      for (int i = 0; i < 20; ++i) {
        if (waitpid(pid_, nullptr, WNOHANG) == pid_) {
          pid_ = -1;
          break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
      }
      if (pid_ > 0) {
        kill(pid_, SIGTERM);
        waitpid(pid_, nullptr, 0);
      }
    }
    unlink(sock_path_.c_str());
  }

  void load(const std::vector<Track>& tracks, double start, const std::vector<std::string>& headers) override {
    if (tracks.empty()) return;
    ensure_running();
    tracks_ = tracks;
    base_ = track_index_at(tracks_, start);
    const double local = start - tracks_[base_].offset;
    st_.loaded = true;
    st_.ended = false;
    st_.paused = false;
    st_.buffering = true;
    st_.error.clear();
    st_.position = start;
    st_.duration = total_duration(tracks_);
    playlist_pos_ = 0;
    time_pos_ = local;
    mpv_duration_ = 0;
    send({"set_property", "http-header-fields", headers});
    // Load paused, jump to the start position once the file is open, then play. This works with every
    // mpv version (per-file loadfile options changed syntax in 0.38).
    pending_seek_ = local > 0.5 ? local : 0.0;
    send({"set_property", "pause", true});
    send({"loadfile", tracks_[base_].url, "replace"});
    for (size_t i = base_ + 1; i < tracks_.size(); ++i) send({"loadfile", tracks_[i].url, "append"});
    send({"set_property", "speed", st_.speed});
    want_paused_ = false;
    awaiting_load_ = true;
  }

  void set_paused(bool paused) override {
    if (!st_.loaded) return;
    st_.paused = paused;
    want_paused_ = paused;
    if (!awaiting_load_) send({"set_property", "pause", paused});
  }

  void seek(double position) override {
    if (!st_.loaded || tracks_.empty()) return;
    if (position < 0) position = 0;
    if (st_.duration > 0 && position > st_.duration - 1) position = st_.duration - 1;
    const size_t t = track_index_at(tracks_, position);
    if (st_.ended || t != base_ + static_cast<size_t>(playlist_pos_)) {
      const bool was_paused = st_.paused;
      load(tracks_, position, headers_);
      if (was_paused) set_paused(true);
      return;
    }
    const double local = position - tracks_[t].offset;
    if (awaiting_load_) {
      pending_seek_ = local;
      st_.position = position;
      return;
    }
    send({"seek", local, "absolute"});
    time_pos_ = local;
    st_.position = position;
  }

  void set_speed(double speed) override {
    st_.speed = speed;
    send({"set_property", "speed", speed});
  }

  void set_volume(int volume) override {
    st_.volume = volume;
    send({"set_property", "volume", volume});
  }

  void stop() override {
    send({"stop"});
    tracks_.clear();
    const double speed = st_.speed;
    const int volume = st_.volume;
    st_ = PlayerStatus{};
    st_.speed = speed;
    st_.volume = volume;
  }

  void poll() override {
    reap();
    if (pid_ > 0 && fd_ < 0) try_connect();
    if (fd_ < 0) return;
    flush_queue();
    char buf[4096];
    for (;;) {
      const ssize_t n = recv(fd_, buf, sizeof buf, MSG_DONTWAIT);
      if (n > 0) {
        inbuf_.append(buf, static_cast<size_t>(n));
        continue;
      }
      if (n == 0) {  // mpv closed the socket
        close(fd_);
        fd_ = -1;
      }
      break;
    }
    size_t nl;
    while ((nl = inbuf_.find('\n')) != std::string::npos) {
      handle(inbuf_.substr(0, nl));
      inbuf_.erase(0, nl + 1);
    }
  }

  PlayerStatus status() const override { return st_; }

 private:
  void ensure_running() {
    reap();
    if (pid_ > 0) return;
    unlink(sock_path_.c_str());
    const std::string ipc = "--input-ipc-server=" + sock_path_;
    const std::string vol = "--volume=" + std::to_string(st_.volume);
    const char* ao_env = std::getenv("PODSHELF_MPV_AO");  // tests use "null"
    const std::string ao = std::string("--ao=") + (ao_env && *ao_env ? ao_env : "pulse,alsa,");
    pid_ = fork();
    if (pid_ == 0) {
      const int devnull = open("/dev/null", O_RDWR);
      if (devnull >= 0) {
        dup2(devnull, STDIN_FILENO);
        if (!std::getenv("PODSHELF_MPV_LOG")) {
          dup2(devnull, STDOUT_FILENO);
          dup2(devnull, STDERR_FILENO);
        }
      }
      execlp("mpv", "mpv", "--idle=yes", "--no-video", "--no-terminal", "--audio-display=no", "--ytdl=no",
             "--input-default-bindings=no", "--cache=yes", "--demuxer-max-bytes=24MiB", "--keep-open=no",
             "--gapless-audio=yes", ipc.c_str(), vol.c_str(), ao.c_str(), static_cast<char*>(nullptr));
      _exit(127);
    }
    if (pid_ < 0) {
      st_.error = "Could not start the audio player";
      return;
    }
    connect_deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    // Give mpv a moment so the first load goes out quickly.
    for (int i = 0; i < 40 && fd_ < 0; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(25));
      try_connect();
    }
  }

  void try_connect() {
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, sock_path_.c_str(), sizeof(addr.sun_path) - 1);
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
      close(fd);
      if (std::chrono::steady_clock::now() > connect_deadline_ && st_.error.empty()) {
        st_.error = "The audio player did not start";
      }
      return;
    }
    fd_ = fd;
    int id = 1;
    for (const char* p : {"time-pos", "pause", "playlist-pos", "duration", "paused-for-cache", "idle-active"}) {
      queue_.push_front(json{{"command", {"observe_property", id++, p}}}.dump() + "\n");
    }
  }

  void reap() {
    if (pid_ <= 0) return;
    int status = 0;
    if (waitpid(pid_, &status, WNOHANG) == pid_) {
      pid_ = -1;
      if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
      }
      if (WIFEXITED(status) && WEXITSTATUS(status) == 127) {
        st_.error = "mpv is not installed (sudo apt install mpv)";
      } else if (st_.loaded) {
        st_.error = "The audio player stopped";
      }
      st_.loaded = false;
    }
  }

  void send(const json& command) {
    if (command.is_array() && command.size() > 1 && command[0] == "set_property" &&
        command[1] == "http-header-fields") {
      headers_ = command[2].get<std::vector<std::string>>();
    }
    queue_.push_back(json{{"command", command}}.dump() + "\n");
    flush_queue();
  }

  void flush_queue() {
    if (fd_ < 0) return;
    while (!queue_.empty()) {
      const std::string& line = queue_.front();
      const ssize_t n = ::send(fd_, line.data(), line.size(), MSG_NOSIGNAL);
      if (n != static_cast<ssize_t>(line.size())) return;  // try again next frame
      queue_.pop_front();
    }
  }

  void handle(const std::string& line) {
    const json j = json::parse(line, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return;
    const std::string ev = j.value("event", "");
    if (ev == "property-change") {
      const std::string name = j.value("name", "");
      const json& data = j.contains("data") ? j["data"] : json();
      if (name == "time-pos" && data.is_number()) {
        if (awaiting_load_) return;
        time_pos_ = data.get<double>();
        st_.buffering = false;
      } else if (name == "pause" && data.is_boolean()) {
        if (!awaiting_load_) st_.paused = data.get<bool>();
      } else if (name == "playlist-pos" && data.is_number()) {
        const int pos = data.get<int>();
        if (pos >= 0) playlist_pos_ = pos;
      } else if (name == "duration" && data.is_number()) {
        mpv_duration_ = data.get<double>();
      } else if (name == "paused-for-cache" && data.is_boolean()) {
        st_.buffering = data.get<bool>();
      }
    } else if (ev == "file-loaded" && awaiting_load_) {
      awaiting_load_ = false;
      if (pending_seek_ > 0) send({"seek", pending_seek_, "absolute"});
      pending_seek_ = 0;
      send({"set_property", "pause", want_paused_});
    } else if (ev == "end-file") {
      const std::string reason = j.value("reason", "");
      if (reason == "error") {
        st_.error = "Could not play: " + j.value("file_error", std::string("unknown error"));
        st_.loaded = false;
      } else if (reason == "eof" && base_ + static_cast<size_t>(playlist_pos_) + 1 >= tracks_.size()) {
        st_.ended = true;
        if (st_.duration > 0) st_.position = st_.duration;
      }
    }
    if (!tracks_.empty() && !st_.ended) {
      const size_t idx = std::min(tracks_.size() - 1, base_ + static_cast<size_t>(playlist_pos_));
      st_.position = tracks_[idx].offset + time_pos_;
      if (st_.duration <= 0 && tracks_.size() == 1 && mpv_duration_ > 0) st_.duration = mpv_duration_;
    }
  }

  std::string sock_path_;
  pid_t pid_ = -1;
  int fd_ = -1;
  std::chrono::steady_clock::time_point connect_deadline_;
  std::deque<std::string> queue_;
  std::string inbuf_;
  std::vector<Track> tracks_;
  std::vector<std::string> headers_;
  size_t base_ = 0;
  int playlist_pos_ = 0;
  double time_pos_ = 0;
  double mpv_duration_ = 0;
  double pending_seek_ = 0;
  bool awaiting_load_ = false;
  bool want_paused_ = false;
  PlayerStatus st_;
};

}  // namespace

std::unique_ptr<Player> make_mpv_player() { return std::make_unique<MpvPlayer>(); }

}  // namespace podshelf
