// The screens around the match: title, choosing teams, the score display, pause and the result.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "render.h"
#include "sim.h"
#include "teams.h"

namespace zk {

enum class Screen : uint8_t { Title, Mine, Theirs, Options, Match, Pause, Result, Help };

struct Settings {
  int team = 2, rival = 13;  // Egypt against Germany
  int level = 0, weather = 0;
  bool sound = true;
  std::string save() const;
  void load(const std::string& text);  // ignores what it does not understand
};

class Game {
 public:
  using Held = std::function<bool(unsigned)>;  // is this key down?

  Game(uint32_t seed, const Settings& settings);
  void key(unsigned code);
  void update(float dt, const Held& held);
  void draw(Renderer& r);

  bool quit() const { return quit_; }
  Screen screen() const { return screen_; }
  const Settings& settings() const { return set_; }
  const Match& match() const { return m_; }
  Match& match() { return m_; }

 private:
  struct Banner {
    std::string big, small;
    Color color{255, 255, 255, 255};
    float t = 99, length = 0;
  };
  void go(Screen s);
  void dress();
  void demo();
  void kick_off();
  void tick(const Input& in);
  void listen();
  void announce(const std::string& big, const std::string& small, Color c, float seconds);
  void start_replay();
  void aim_camera(float dt);

  void draw_title(Renderer& r);
  void draw_choice(Renderer& r, bool mine);
  void draw_options(Renderer& r);
  void draw_match(Renderer& r);
  void draw_pause(Renderer& r);
  void draw_result(Renderer& r);
  void draw_help(Renderer& r);
  void draw_menu(Renderer& r, const std::vector<std::string>& items, float x, float y, float w);
  void draw_radar(Renderer& r);
  void draw_marker(Renderer& r);
  void draw_shootout(Renderer& r);

  Settings set_;
  Screen screen_ = Screen::Title, back_ = Screen::Title;
  int item_ = 0;
  bool quit_ = false, demo_ = true, pass_down_ = false;
  uint32_t seed_;
  Match m_;
  Look look_;
  Banner banner_;
  Camera camera_;
  float time_ = 0, since_ = 0, left_ = 0, excite_ = 0, cheer_ = 0, hint_ = 0;
  float cam_x_ = 0, cam_y_ = 0;
  Phase phase_ = Phase::Restart;
  std::vector<Match> past_;  // the last seconds, for the replay
  float replay_ = -1;
  bool replayed_ = false;
};

}  // namespace zk
