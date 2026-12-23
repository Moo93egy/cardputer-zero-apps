// Draws a Game: landscape, tanks, explosions, menus. Keeps only what moves on the screen.
#pragma once

#include <random>
#include <string>
#include <vector>

#include "canvas.h"
#include "game.h"

namespace dirtduel {

class View {
 public:
  explicit View(uint32_t seed) : rng_(seed) {}
  void update(Game& game, float dt);  // takes the game's events
  void draw(const Game& game, Canvas& c);

 private:
  struct Particle {
    float x, y, vx, vy, size, life, age, weight;
    Color color;
    bool light;
  };
  struct Boom {
    float x, y, r, age;
    bool dirt;
  };
  struct Popup {
    float x, y, age;
    int player, value;
  };
  struct Beam {
    float x0, y0, x1, y1, age;
  };
  struct Body {
    float x = 0, y = 0, tilt = 0, angle = 90, kick = 0;
  };

  float random(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng_); }
  void new_match(const Game& game);
  void event(const Event& e);
  void burst(float x, float y, float r, bool dirt);
  float ground(float x) const;
  void paint_sky(uint32_t theme);
  void landscape(Canvas& c) const;
  void tank(Canvas& c, int p, float alpha) const;
  void battle(const Game& game, Canvas& c);
  void hud(const Game& game, Canvas& c) const;
  void bar(const Game& game, Canvas& c) const;
  void draft(const Game& game, Canvas& c) const;
  void result(const Game& game, Canvas& c) const;
  void menu(const Game& game, Canvas& c) const;
  void lobby(const Game& game, Canvas& c) const;
  void help(Canvas& c) const;
  void pause(const Game& game, Canvas& c) const;

  std::mt19937 rng_;
  int match_ = -1;
  Canvas sky_;
  std::vector<Color> earth_;  // the inside of the ground
  Color grass_ = 0, grass_dark_ = 0, soil_ = 0;
  std::vector<float> shown_;
  Body body_[2];
  std::vector<Particle> particles_;
  std::vector<Boom> booms_;
  std::vector<Popup> popups_;
  std::vector<Beam> beams_;
  float shake_ = 0, time_ = 0, bar_ = 0, flash_ = 0, over_ = 0;
  float score_[2] = {};
};

void draw_weapon(Canvas& c, Weapon w, float x, float y, float alpha = 1);

}  // namespace dirtduel
