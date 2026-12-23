// Draws the game: the table, menus and effects. It only reads the game, and finds out about hits and
// goals by comparing it with the previous frame, so effects look the same for host and client.
#pragma once

#include <array>
#include <cstdint>
#include <random>
#include <vector>

#include "canvas.h"
#include "game.h"

namespace cardping {

class View {
 public:
  explicit View(uint32_t seed);
  // Advances the effects. `dt` in seconds.
  void update(const Game& game, float dt);
  void draw(const Game& game, Canvas& c) const;

 private:
  struct Point {
    float x, y;
  };
  struct Spark {
    float x, y, vx, vy, life, span, size;
    Color color;
  };
  struct Confetti {
    float x, y, vx, vy, phase;
    Color color;
  };

  void update_match(const Match& m, Point ball, float dt);
  void burst(float x, float y, float dir, int count, float speed, Color color);
  void drop_confetti();
  float random(float lo, float hi);

  void draw_match(const Game& g, Canvas& c) const;
  void draw_menu(const Game& g, Canvas& c) const;
  void draw_settings(const Game& g, Canvas& c) const;
  void draw_solo(const Game& g, Canvas& c) const;
  void draw_name(const Game& g, Canvas& c) const;
  void draw_waiting(const Game& g, Canvas& c) const;
  void draw_lobby(const Game& g, Canvas& c) const;
  void draw_result(const Game& g, Canvas& c) const;
  void draw_error(const Game& g, Canvas& c) const;

  std::mt19937 rng_;
  Canvas table_, plain_;  // backgrounds, drawn once
  float time_ = 0;
  Screen screen_ = Screen::NameEntry;
  float screen_time_ = 0;  // since the screen came up

  bool tracking_ = false;  // last_* are valid
  Match last_;
  std::array<Point, 14> trail_{};  // newest first, one entry per 1/60 s
  int trail_len_ = 0;
  float trail_clock_ = 0;
  std::vector<Spark> sparks_;
  float flash_[2] = {0, 0};  // a paddle that was just hit, 1 -> 0
  float goal_[2] = {0, 0};   // the side that just scored, 1 -> 0
  float serve_ = 0;          // seconds the ball has been waiting
  float since_hit_ = 1;
  std::array<Confetti, 70> confetti_{};
  Point demo_{160, 60}, demo_v_{70, 46};  // the ball behind the menu
  float sample_ = 0;  // 0..2, there and back: the ball in the settings
};

}  // namespace cardping
