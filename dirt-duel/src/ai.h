// The computer player. It tries shots on a copy of the battlefield, then spoils its aim by an amount
// that depends on the level and gets smaller with every shot, as a person's does.
#pragma once

#include <random>
#include <vector>

#include "world.h"

namespace dirtduel {

enum class Level : uint8_t { Easy, Normal, Hard };

class Ai {
 public:
  explicit Ai(uint32_t seed) : rng_(seed) {}
  Action pick(const World& world, Level level);
  void start(const World& world, Level level);  // begin to think about a shot
  bool think(int trials);                       // true when choice() is ready
  const Action& choice() const { return choice_; }

 private:
  struct Trial {
    int angle = 90, power = 50;
    int value = -100000;
  };
  int between(int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng_); }
  int value_of(Weapon w, int angle, int power);

  std::mt19937 rng_;
  World world_;
  Level level_ = Level::Normal;
  std::vector<Weapon> candidates_;
  size_t at_ = 0;
  int done_ = 0;
  Trial best_, best_of_weapon_;
  Weapon best_weapon_ = Weapon::Popper;
  Action choice_;
};

}  // namespace dirtduel
