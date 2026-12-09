#include <chrono>

#include "player/player.h"

namespace podshelf {

namespace {

class DemoPlayer : public Player {
 public:
  void load(const std::vector<Track>& tracks, double start, const std::vector<std::string>&) override {
    st_ = PlayerStatus{};
    st_.loaded = !tracks.empty();
    st_.position = start;
    st_.duration = total_duration(tracks);
    if (st_.duration <= 0) st_.duration = 2400;
    st_.speed = speed_;
    st_.volume = volume_;
    last_ = clock::now();
  }
  void set_paused(bool paused) override { st_.paused = paused; }
  void seek(double position) override {
    st_.position = position < 0 ? 0 : position;
    st_.ended = false;
  }
  void set_speed(double s) override { speed_ = st_.speed = s; }
  void set_volume(int v) override { volume_ = st_.volume = v; }
  void stop() override { st_ = PlayerStatus{}; }
  void poll() override {
    const auto now = clock::now();
    const double dt = std::chrono::duration<double>(now - last_).count();
    last_ = now;
    if (st_.loaded && !st_.paused && !st_.ended) {
      st_.position += dt * st_.speed;
      if (st_.duration > 0 && st_.position >= st_.duration) {
        st_.position = st_.duration;
        st_.ended = true;
      }
    }
  }
  PlayerStatus status() const override { return st_; }

 private:
  using clock = std::chrono::steady_clock;
  PlayerStatus st_;
  clock::time_point last_ = clock::now();
  double speed_ = 1.0;
  int volume_ = 100;
};

}  // namespace

std::unique_ptr<Player> make_demo_player() { return std::make_unique<DemoPlayer>(); }

}  // namespace podshelf
