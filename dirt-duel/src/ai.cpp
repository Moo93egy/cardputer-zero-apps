#include "ai.h"

#include <algorithm>
#include <cmath>

namespace dirtduel {
namespace {

constexpr int kSearch = 70, kRefine = 50;  // trial shots per weapon

struct Skill {
  int weapons;          // how many of its weapons it considers
  float angle, power;   // standard deviation of the first shot's error
  float learn;          // the error shrinks to this share with every shot
};
constexpr Skill kSkills[] = {{1, 7.0f, 9.0f, 0.90f}, {2, 3.2f, 4.0f, 0.88f}, {4, 1.1f, 1.3f, 0.90f}};

}  // namespace

Action Ai::pick(const World& world, Level level) {
  std::vector<Weapon> open;
  for (int i = 0; i < kWeapons; ++i) {
    if (world.owner(static_cast<Weapon>(i)) < 0) open.push_back(static_cast<Weapon>(i));
  }
  if (open.empty()) return {};
  Weapon w = open[static_cast<size_t>(between(0, static_cast<int>(open.size()) - 1))];
  if (level == Level::Hard) {  // prefers wide, strong blasts
    for (int i = 0; i < 2; ++i) {
      const Weapon other = open[static_cast<size_t>(between(0, static_cast<int>(open.size()) - 1))];
      if (info(other).points * info(other).radius > info(w).points * info(w).radius) w = other;
    }
  }
  return {Act::Pick, static_cast<uint8_t>(w), 0, 0};
}

void Ai::start(const World& world, Level level) {
  world_ = world;
  world_.quiet = true;
  world_.events.clear();
  level_ = level;
  candidates_.clear();
  for (int i = 0; i < kWeapons; ++i) {
    const Weapon w = static_cast<Weapon>(i);
    if (world.owner(w) == world.turn() && !world.used(w)) candidates_.push_back(w);
  }
  std::shuffle(candidates_.begin(), candidates_.end(), rng_);
  candidates_.resize(std::min(candidates_.size(), static_cast<size_t>(kSkills[static_cast<size_t>(level)].weapons)));
  at_ = 0;
  done_ = 0;
  best_ = best_of_weapon_ = Trial{};
}

int Ai::value_of(Weapon w, int angle, int power) {
  World trial = world_;
  const int me = trial.turn();
  const int before = trial.score(me) - trial.score(1 - me);
  if (!trial.apply({Act::Fire, static_cast<uint8_t>(w), static_cast<uint8_t>(angle), static_cast<uint8_t>(power)})) {
    return -100000;
  }
  for (int i = 0; i < 1500 && trial.busy(); ++i) trial.tick();
  const int gain = trial.score(me) - trial.score(1 - me) - before;
  return gain * 20 - std::min(trial.nearest(1 - me), 300);
}

bool Ai::think(int trials) {
  while (trials-- > 0 && at_ < candidates_.size()) {
    const Weapon w = candidates_[at_];
    const bool right = world_.tank(1 - world_.turn()).x > world_.tank(world_.turn()).x;
    int angle, power;
    if (done_ < kSearch) {
      angle = between(w == Weapon::Ruler ? 0 : 22, 84);
      power = between(28, 100);
      if (!right) angle = 180 - angle;
    } else {
      const int reach = done_ < kSearch + kRefine / 2 ? 5 : 2;
      angle = std::clamp(best_of_weapon_.angle + between(-reach, reach), 0, 180);
      power = std::clamp(best_of_weapon_.power + between(-reach, reach), 1, 100);
    }
    const int value = value_of(w, angle, power);
    if (value > best_of_weapon_.value) best_of_weapon_ = {angle, power, value};
    if (++done_ < kSearch + kRefine) continue;
    if (best_of_weapon_.value > best_.value) best_ = best_of_weapon_, best_weapon_ = w;
    best_of_weapon_ = Trial{};
    done_ = 0;
    ++at_;
  }
  if (at_ < candidates_.size()) return false;
  const Skill& skill = kSkills[static_cast<size_t>(level_)];
  const float share = std::pow(skill.learn, static_cast<float>(world_.shots(world_.turn())));
  std::normal_distribution<float> error(0.0f, share);
  const int angle = best_.angle + static_cast<int>(std::lround(error(rng_) * skill.angle));
  const int power = best_.power + static_cast<int>(std::lround(error(rng_) * skill.power));
  choice_ = {Act::Fire, static_cast<uint8_t>(best_weapon_), static_cast<uint8_t>(std::clamp(angle, 0, 180)),
             static_cast<uint8_t>(std::clamp(power, 1, 100))};
  return true;
}

}  // namespace dirtduel
