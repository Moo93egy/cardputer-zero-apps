#include "player/fake.h"

#include <algorithm>
#include <cstdlib>

#include "core/log.h"

namespace smartzeros::player {
namespace {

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
    state_.started = state_.loaded = true;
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
  bool command(const std::vector<std::string>& words) override {
    if (words.size() > 1 && words[0] == "seek") state_.position_s = std::clamp(state_.position_s + std::strtod(words[1].c_str(), nullptr), 0.0, state_.duration_s);
    return true;
  }
  bool set(const std::string&, const std::string&) override { return true; }
  std::string get(const std::string&) override { return {}; }
  void set_volume(int) override {}

 private:
  State state_;
  bool active_ = false;
  bool video_ = false;
  bool hdmi_ = false;
  bool live_ = false;
  uint32_t last_ = 0;
};

}  // namespace

std::unique_ptr<Player> make_fake_player() { return std::make_unique<FakePlayer>(); }

}  // namespace smartzeros::player
