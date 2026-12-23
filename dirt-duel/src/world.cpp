#include "world.h"

#include <algorithm>
#include <cstdlib>

namespace dirtduel {
namespace {

constexpr int32_t kOne8 = 256;
constexpr int32_t kGravity = 2590;     // Q16 per tick
constexpr int32_t kFullSpeed = 285000; // Q16 per tick at power 100: a 45 degree shot flies about 480 px
constexpr int kSteps = 4;              // collision checks per tick
constexpr int kTankHit = 9;            // px, a shell this close to the tank's middle hits it
constexpr int kTankBody = 6;           // px, blasts are measured to the edge of the tank
constexpr int kDriveStep = 18;         // px
constexpr int32_t kMaxStep = 2 * kOne8 + 128;  // loose dirt slides when it is steeper than this per column

constexpr int32_t kSin[91] = {
    0, 286, 572, 857, 1143, 1428, 1713, 1997, 2280, 2563, 2845, 3126, 3406, 3686, 3964, 4240, 4516, 4790, 5063,
    5334, 5604, 5872, 6138, 6402, 6664, 6924, 7182, 7438, 7692, 7943, 8192, 8438, 8682, 8923, 9162, 9397, 9630,
    9860, 10087, 10311, 10531, 10749, 10963, 11174, 11381, 11585, 11786, 11982, 12176, 12365, 12551, 12733, 12911,
    13085, 13255, 13421, 13583, 13741, 13894, 14044, 14189, 14330, 14466, 14598, 14726, 14849, 14968, 15082, 15191,
    15296, 15396, 15491, 15582, 15668, 15749, 15826, 15897, 15964, 16026, 16083, 16135, 16182, 16225, 16262, 16294,
    16322, 16344, 16362, 16374, 16382, 16384};

int32_t sin14(int deg) {  // Q14
  deg = ((deg % 360) + 360) % 360;
  if (deg > 180) return -sin14(deg - 180);
  return kSin[deg > 90 ? 180 - deg : deg];
}
int32_t cos14(int deg) { return sin14(deg + 90); }

int32_t isqrt(int64_t v) {
  if (v <= 0) return 0;
  int64_t r = 0, bit = int64_t{1} << 40;
  while (bit > v) bit >>= 2;
  while (bit) {
    if (v >= r + bit) {
      v -= r + bit;
      r = (r >> 1) + bit;
    } else {
      r >>= 1;
    }
    bit >>= 2;
  }
  return static_cast<int32_t>(r);
}

int32_t distance(int32_t dx, int32_t dy) {
  return isqrt(static_cast<int64_t>(dx) * dx + static_cast<int64_t>(dy) * dy);
}

int32_t scale(int32_t v, int32_t q14) { return static_cast<int32_t>(static_cast<int64_t>(v) * q14 / 16384); }

constexpr WeaponInfo kInfo[kWeapons] = {
    {"Popper", "A plain shell. Always useful.", 42, 15},
    {"Thumper", "One very big blast.", 42, 27},
    {"Triplet", "Three shells in a fan.", 16, 11},
    {"Hail", "Splits at the top into six small shells.", 9, 9},
    {"Skipper", "Bounces three times, then bursts.", 48, 16},
    {"Roller", "Rolls downhill until it stops.", 46, 16},
    {"Mole", "Digs in, then bursts underground.", 50, 22},
    {"Mudpie", "Drops a heap of dirt to bury a tank.", 40, 26},
    {"Scoop", "Takes away a lot of dirt.", 31, 33},
    {"Magnet", "Bends to the enemy when it is close.", 32, 12},
    {"Ruler", "A straight beam. Power does not matter.", 58, 9},
    {"Shove", "Pushes a tank away from the blast.", 32, 22},
    {"Fizz", "Burning foam that runs downhill.", 3, 9},
    {"Stilts", "Lifts your own tank, then fires.", 36, 13},
    {"Popcorn", "Small blasts that hop at random.", 10, 8},
    {"Echo", "Bursts twice in the same place.", 24, 15},
    {"Zipper", "A line of blasts along the ground.", 15, 9},
    {"Flatten", "Levels the ground where it lands.", 34, 20},
    {"Swap", "A blast, then the tanks change places.", 36, 14},
    {"Jackpot", "Tiny blast. 100 for a direct hit.", 100, 4},
};

}  // namespace

const WeaponInfo& info(Weapon w) { return kInfo[static_cast<size_t>(w)]; }

World::World(uint32_t seed, int first) : rng_(seed * 2654435761u ^ 0x9E3779B9u), turn_(first & 1) {
  if (!rng_) rng_ = 1;
  owner_.fill(-1);
  make_ground();
}

uint32_t World::random(uint32_t n) {
  rng_ ^= rng_ << 13;
  rng_ ^= rng_ >> 17;
  rng_ ^= rng_ << 5;
  return n ? (rng_ >> 8) % n : 0;
}

void World::make_ground() {
  const int32_t base = 98 + static_cast<int32_t>(random(12));
  struct Wave { int step, phase, height; } waves[4];  // step in 1/16 degree per pixel
  const int steps[4] = {14, 27, 55, 110}, heights[4] = {15, 11, 5, 2};
  for (int i = 0; i < 4; ++i) {
    waves[i] = {steps[i] + static_cast<int>(random(static_cast<uint32_t>(steps[i]))), static_cast<int>(random(360)),
                heights[i] / 2 + static_cast<int>(random(static_cast<uint32_t>(heights[i])))};
  }
  // A hill or a valley in the middle, so that a flat shot rarely works.
  const int bump = random(4) == 0 ? -22 : 16 + static_cast<int>(random(26));
  const int middle = 130 + static_cast<int>(random(60)), width = 38 + static_cast<int>(random(30));
  for (int x = 0; x < kWorldW; ++x) {
    int32_t y = base * kOne8;
    for (const Wave& w : waves) y += w.height * sin14(w.phase + x * w.step / 16) / 64;
    const int d = std::abs(x - middle);
    if (d < width) y -= bump * (16384 + cos14(d * 180 / width)) / 128;
    h_[static_cast<size_t>(x)] = std::clamp(y, 58 * kOne8, 132 * kOne8);
  }
  settle();
  tanks_[0].x = (30 + static_cast<int32_t>(random(28))) * kOne8;
  tanks_[1].x = (kWorldW - 30 - static_cast<int32_t>(random(28))) * kOne8;
  for (Tank& t : tanks_) t.y = rest_height(t.x);
}

int32_t World::rest_height(int32_t x) const {
  const int c = x / kOne8;
  return (ground_at(c - 6) + 2 * ground_at(c) + ground_at(c + 6)) / 4;
}

bool World::buried(int p) const { return tanks_[p].y > rest_height(tanks_[p].x) + 3 * kOne8; }

// Loose dirt slides until no step is too steep.
void World::settle() {
  for (int pass = 0; pass < 200; ++pass) {
    bool moved = false;
    for (int i = 0; i + 1 < kWorldW; ++i) {
      const int x = pass & 1 ? kWorldW - 2 - i : i;
      const int32_t step = h_[static_cast<size_t>(x)] - h_[static_cast<size_t>(x) + 1];
      if (std::abs(step) <= kMaxStep) continue;
      const int32_t half = (std::abs(step) - kMaxStep + 1) / 2 * (step > 0 ? 1 : -1);
      h_[static_cast<size_t>(x)] -= half;
      h_[static_cast<size_t>(x) + 1] += half;
      moved = true;
    }
    if (!moved) break;
  }
}

// Tanks fall when the ground under them goes. Dirt from above buries them; a little is shaken off.
void World::place_tanks(bool dirt_added) {
  for (Tank& t : tanks_) {
    const int32_t rest = rest_height(t.x);
    if (rest > t.y || (!dirt_added && t.y - rest < 5 * kOne8)) t.y = rest;
  }
}

void World::add_points(int hit_tank, int points) {
  if (points <= 0) return;
  const int to = 1 - hit_tank;
  score_[to] += points;
  per_shot_[shooter_][shots_[shooter_] - 1] += to == shooter_ ? points : -points;
  emit({Event::Kind::Points, tanks_[hit_tank].x / kOne8, tanks_[hit_tank].y / kOne8 - 18, 0, 0, 0, to, points});
}

void World::blast(int32_t x, int32_t y, Weapon w, int radius, int points, bool dig) {
  for (int p = 0; p < 2; ++p) {
    const int32_t d = std::max(distance(x - tanks_[p].x, y - (tanks_[p].y - 5 * kOne8)) - kTankBody * kOne8, 0);
    nearest_[p] = std::min(nearest_[p], d / kOne8);
    // Full points up to a third of the radius, then less with the distance.
    const int32_t full = radius * kOne8 / 3, reach = radius * kOne8;
    if (d < reach) add_points(p, d <= full ? points : std::max(points * (reach - d) / (reach - full), 1));
  }
  emit({Event::Kind::Blast, x / kOne8, y / kOne8, 0, 0, radius, static_cast<int>(w), points});
  if (!dig) return;
  const int cx = x / kOne8;
  const int64_t rr = static_cast<int64_t>(radius * kOne8) * (radius * kOne8);
  for (int c = std::max(cx - radius, 0); c <= std::min(cx + radius, kWorldW - 1); ++c) {
    const int64_t dx = c * kOne8 + kOne8 / 2 - x;
    const int32_t half = isqrt(rr - dx * dx);
    int32_t& top = h_[static_cast<size_t>(c)];
    const int32_t gone = std::min(y + half, kFloor * kOne8) - std::max(y - half, top);
    if (gone > 0) top = std::min(top + gone, kFloor * kOne8);
  }
  settle();
  place_tanks(false);
}

void World::heap(int32_t x, int radius) {
  const int cx = x / kOne8;
  for (int c = std::max(cx - radius, 0); c <= std::min(cx + radius, kWorldW - 1); ++c) {
    const int64_t dx = c - cx;
    const int32_t add = isqrt((static_cast<int64_t>(radius) * radius - dx * dx) * kOne8 * kOne8);
    int32_t& top = h_[static_cast<size_t>(c)];
    top = std::max(top - add, std::min(top, kCeiling * kOne8));
  }
  settle();
}

void World::muzzle(const Tank& tank, int angle, int32_t& x, int32_t& y) {
  x = tank.x + 14 * cos14(angle) / 64;
  y = tank.y - 9 * kOne8 - 14 * sin14(angle) / 64;
}

bool World::legal(const Action& a) const {
  switch (a.act) {
    case Act::Pick: return phase_ == Phase::Draft && a.a < kWeapons && owner_[a.a] < 0;
    case Act::Drive: return phase_ == Phase::Aim && a.a < 2 && moves_[turn_] > 0;
    case Act::Fire:
      return phase_ == Phase::Aim && a.a < kWeapons && owner_[a.a] == turn_ && !used_[a.a] && a.b <= 180 && a.c >= 1 &&
             a.c <= 100;
  }
  return false;
}

bool World::apply(const Action& a) {
  if (!legal(a)) return false;
  if (a.act == Act::Pick) {
    owner_[a.a] = static_cast<int8_t>(turn_);
    // Who picks first shoots second: after the 20th pick the turn stays with the last picker.
    if (++picked_ == kWeapons) phase_ = Phase::Aim;
    else turn_ = 1 - turn_;
  } else if (a.act == Act::Drive) {
    --moves_[turn_];
    Tank& t = tanks_[turn_];
    const Tank& other = tanks_[1 - turn_];
    const int dir = a.a ? 1 : -1;
    int32_t x = std::clamp(t.x + dir * kDriveStep * kOne8, 10 * kOne8, (kWorldW - 10) * kOne8);
    // Never through the other tank.
    constexpr int32_t kGap = 24 * kOne8;
    if ((t.x < other.x) != (x < other.x) || std::abs(x - other.x) < kGap) {
      x = t.x < other.x ? std::min(x, std::max(other.x - kGap, t.x)) : std::max(x, std::min(other.x + kGap, t.x));
    }
    t.x = x;
    t.y = rest_height(x);
    emit({Event::Kind::Drive, x / kOne8, t.y / kOne8, 0, 0, 0, turn_, dir});
  } else {
    fire(static_cast<Weapon>(a.a), a.b, a.c);
  }
  return true;
}

Shot* World::spawn(Shape shape, Weapon w, int32_t x, int32_t y, int32_t vx, int32_t vy) {
  for (Shot& s : flying_) {
    if (s.alive) continue;
    s = Shot{};
    s.alive = true;
    s.shape = shape;
    s.weapon = w;
    s.x = x, s.y = y, s.vx = vx, s.vy = vy;
    return &s;
  }
  return nullptr;
}

void World::later(int ticks, int32_t x, int32_t y, Weapon w, bool on_ground) {
  for (Pending& p : pending_) {
    if (p.ticks > 0) continue;
    p = {static_cast<int16_t>(ticks), x, y, w, on_ground};
    return;
  }
}

void World::fire(Weapon w, int angle, int power) {
  shooter_ = turn_;
  used_[idx(w)] = true;
  ++shots_[turn_];
  phase_ = Phase::Flying;
  rest_ = ticks_ = 0;
  nearest_[0] = nearest_[1] = 999;
  burn_[0] = burn_[1] = 0;
  Tank& tank = tanks_[turn_];
  if (w == Weapon::Stilts) {
    const int cx = tank.x / kOne8;
    for (int c = std::max(cx - 24, 0); c <= std::min(cx + 24, kWorldW - 1); ++c) {
      const int d = std::abs(c - cx), up = d <= 10 ? 28 : 28 * (24 - d) / 14;
      int32_t& top = h_[static_cast<size_t>(c)];
      top = std::max(top - up * kOne8, std::min(top, kCeiling * kOne8));
    }
    settle();
    tank.y = rest_height(tank.x);
    emit({Event::Kind::Dirt, cx, tank.y / kOne8, 0, 0, 20});
  }
  int32_t mx, my;
  muzzle(tank, angle, mx, my);
  emit({Event::Kind::Fire, mx / kOne8, my / kOne8, 0, 0, angle, turn_, static_cast<int>(w)});
  if (w == Weapon::Ruler) return beam(angle);
  const int32_t speed = kFullSpeed / 100 * power;
  const Shape shape = w == Weapon::Thumper || w == Weapon::Mudpie || w == Weapon::Scoop ? Shape::Big
                      : w == Weapon::Triplet || w == Weapon::Jackpot                    ? Shape::Small
                                                                                         : Shape::Shell;
  const int fan = w == Weapon::Triplet ? 4 : 0;
  for (int a = angle - fan; a <= angle + fan; a += 4) {
    spawn(shape, w, mx * kOne8, my * kOne8, scale(speed, cos14(a)), -scale(speed, sin14(a)));
  }
}

// The beam burns through some dirt, so it can cross a hilltop but not a whole mountain.
void World::beam(int angle) {
  int32_t x, y;
  muzzle(tanks_[turn_], angle, x, y);
  const int x0 = x / kOne8, y0 = y / kOne8;
  int dirt = 0;
  for (int i = 0; i < 700; ++i) {
    x += cos14(angle) / 64;
    y -= sin14(angle) / 64;
    const int cx = x / kOne8;
    if (x < 0 || cx >= kWorldW || y < -20 * kOne8) break;
    const Tank& enemy = tanks_[1 - turn_];
    if (distance(x - enemy.x, y - (enemy.y - 5 * kOne8)) < kTankHit * kOne8) break;
    if (y >= ground_at(cx) && ++dirt > 90) break;
  }
  emit({Event::Kind::Beam, x0, y0, x / kOne8, y / kOne8});
  // Cut the slit the beam made through hilltops.
  for (int c = std::max(std::min(x0, x / kOne8), 0); c <= std::min(std::max(x0, x / kOne8), kWorldW - 1); ++c) {
    const int32_t span = x - x0 * kOne8;
    if (std::abs(span) < kOne8) break;
    const int32_t at = y0 * kOne8 + static_cast<int32_t>(static_cast<int64_t>(y - y0 * kOne8) * (c - x0) * kOne8 / span);
    int32_t& top = h_[static_cast<size_t>(c)];
    if (at > top) top = std::min(top + 3 * kOne8, kFloor * kOne8);
  }
  blast(x, y, Weapon::Ruler, info(Weapon::Ruler).radius, info(Weapon::Ruler).points);
}

void World::fly(Shot& s) {
  const Tank& enemy = tanks_[1 - shooter_];
  if (s.weapon == Weapon::Magnet) {
    const int32_t dx = enemy.x - s.x / kOne8, dy = enemy.y - 5 * kOne8 - s.y / kOne8;
    const int32_t d = distance(dx, dy);
    if (d < 48 * kOne8 && d > kOne8) {
      s.vx += static_cast<int32_t>(int64_t{11000} * dx / d);
      s.vy += static_cast<int32_t>(int64_t{11000} * dy / d);
      s.vx -= s.vx / 24;
      s.vy -= s.vy / 24;
    }
  }
  s.vy += kGravity;
  if (s.weapon == Weapon::Hail && s.shape == Shape::Shell && s.vy >= 0) {
    emit({Event::Kind::Split, s.x >> 16, s.y >> 16});
    const int32_t x = s.x, y = s.y, vx = s.vx;
    s.alive = false;
    for (int i = 0; i < 6; ++i) spawn(Shape::Small, Weapon::Hail, x, y, vx + (2 * i - 5) * 4200, 0);
    return;
  }
  for (int i = 0; i < kSteps; ++i) {
    s.x += s.vx / kSteps;
    s.y += s.vy / kSteps;
    const int cx = s.x >> 16;
    if (cx < -60 || cx > kWorldW + 60) {
      s.alive = false;
      emit({Event::Kind::Lost, cx, s.y >> 16});
      return;
    }
    for (int p = 0; p < 2; ++p) {
      if (p == shooter_ && s.age < 14) continue;
      if (distance(s.x / kOne8 - tanks_[p].x, s.y / kOne8 - (tanks_[p].y - 5 * kOne8)) < kTankHit * kOne8) {
        return hit(s, p);
      }
    }
    if (cx < 0 || cx >= kWorldW) {
      if ((s.y >> 16) > kFloor) {
        s.alive = false;
        emit({Event::Kind::Lost, cx, s.y >> 16});
        return;
      }
      continue;
    }
    if (s.y / kOne8 >= ground_at(cx)) return hit(s, -1);
  }
}

void World::hit(Shot& s, int tank) {
  const int32_t x = s.x / kOne8, y = s.y / kOne8;
  const WeaponInfo& w = info(s.weapon);
  s.alive = false;
  switch (s.weapon) {
    case Weapon::Skipper:
      if (tank < 0 && s.bounces < 3) {
        // Mirror the speed at the slope of the ground.
        const int cx = std::clamp(x / kOne8, 0, kWorldW - 1);
        const int32_t rise = ground_at(cx + 4) - ground_at(cx - 4), run = 8 * kOne8;
        const int32_t len = std::max(distance(run, rise), 1);
        const int32_t nx = rise * 16384 / len, ny = -run * 16384 / len;  // points out of the ground
        const int32_t into = scale(s.vx, nx) + scale(s.vy, ny);
        if (into < 0) {
          s.vx -= 2 * scale(into, nx);
          s.vy -= 2 * scale(into, ny);
        }
        s.vx = s.vx / 100 * 74;
        s.vy = s.vy / 100 * 74;
        s.y = (ground_at(cx) - kOne8) * kOne8;
        ++s.bounces;
        s.alive = true;
        emit({Event::Kind::Bounce, cx, y / kOne8});
        return;
      }
      break;
    case Weapon::Roller:
      if (tank < 0 && s.shape == Shape::Shell) {
        s.shape = Shape::Roll;
        s.age = 0;
        s.vx = s.vx / 2;
        s.vy = 0;
        s.alive = true;
        emit({Event::Kind::Bounce, x / kOne8, y / kOne8});
        return;
      }
      break;
    case Weapon::Mole:
      if (tank < 0 && s.shape == Shape::Shell) {
        const int32_t v = std::max(distance(s.vx / 16, s.vy / 16), 1) * 16;
        s.shape = Shape::Drill;
        s.age = 0;
        s.vx = static_cast<int32_t>(int64_t{s.vx} * 65536 / v);
        s.vy = static_cast<int32_t>(int64_t{s.vy} * 65536 / v);
        s.alive = true;
        emit({Event::Kind::Bounce, x / kOne8, y / kOne8});
        return;
      }
      break;
    case Weapon::Mudpie:
      blast(x, y, s.weapon, w.radius / 2, w.points, false);
      heap(x, w.radius);
      place_tanks(true);
      emit({Event::Kind::Dirt, x / kOne8, y / kOne8, 0, 0, w.radius});
      return;
    case Weapon::Shove: {
      blast(x, y, s.weapon, w.radius, w.points);
      for (int p = 0; p < 2; ++p) {
        Tank& t = tanks_[p];
        const Tank& o = tanks_[1 - p];
        const int32_t d = distance(x - t.x, y - (t.y - 5 * kOne8));
        if (d >= (w.radius + 10) * kOne8) continue;
        const int dir = t.x >= x ? 1 : -1;
        const int32_t far = std::clamp(t.x + dir * 44 * kOne8, 10 * kOne8, (kWorldW - 10) * kOne8);
        if (std::abs(far - o.x) >= 24 * kOne8) t.x = far;
        t.y = rest_height(t.x);
      }
      return;
    }
    case Weapon::Fizz:
      blast(x, y, s.weapon, w.radius, 8);
      for (int i = 0; i < 9; ++i) {
        spawn(Shape::Foam, Weapon::Fizz, s.x, s.y, s.vx / 4 + (i - 4) * 11000, 0);
      }
      return;
    case Weapon::Popcorn:
      if (s.shape != Shape::Kernel) {
        blast(x, y, s.weapon, w.radius, w.points);
        for (int i = 0; i < 8; ++i) {
          const int32_t vx = static_cast<int32_t>(random(120000)) - 60000;
          const int32_t vy = -60000 - static_cast<int32_t>(random(70000));
          if (Shot* k = spawn(Shape::Kernel, Weapon::Popcorn, s.x, s.y - 3 * 65536, vx, vy)) k->bounces = 0;
        }
        return;
      }
      break;
    case Weapon::Echo: later(34, x, y, s.weapon, false); break;
    case Weapon::Zipper: {
      const int dir = s.vx < 0 ? -1 : 1;
      blast(x, y, s.weapon, w.radius, w.points);
      for (int i = 1; i <= 7; ++i) {
        const int32_t px = x + dir * i * 10 * kOne8;
        if (px >= 0 && px < kWorldW * kOne8) later(i * 5, px, 0, s.weapon, true);
      }
      return;
    }
    case Weapon::Flatten: {
      blast(x, y, s.weapon, w.radius, w.points, false);
      const int cx = std::clamp(x / kOne8, 0, kWorldW - 1), lo = std::max(cx - 34, 0), hi = std::min(cx + 34, kWorldW - 1);
      int64_t sum = 0;
      for (int c = lo; c <= hi; ++c) sum += h_[static_cast<size_t>(c)];
      const int32_t level = static_cast<int32_t>(sum / (hi - lo + 1));
      for (int c = lo; c <= hi; ++c) h_[static_cast<size_t>(c)] = level;
      settle();
      for (Tank& t : tanks_) {  // tanks stand on the new level
        if (std::abs(t.x - x) < 40 * kOne8) t.y = rest_height(t.x);
      }
      place_tanks(false);
      emit({Event::Kind::Dirt, cx, level / kOne8, 0, 0, 30});
      return;
    }
    case Weapon::Swap:
      blast(x, y, s.weapon, w.radius, w.points);
      std::swap(tanks_[0], tanks_[1]);
      emit({Event::Kind::Swap});
      return;
    default: break;
  }
  blast(x, y, s.weapon, w.radius, w.points);
}

void World::drill(Shot& s) {
  s.x += s.vx * 3 / 2;
  s.y += s.vy * 3 / 2;
  const int cx = s.x >> 16;
  if (s.age >= 14 || cx < 0 || cx >= kWorldW || (s.y >> 16) >= kFloor - 4) {
    s.x = std::clamp(s.x, 0, (kWorldW - 1) * 65536);
    hit(s, -1);
  }
}

// Balls and foam on the ground: faster downhill, slowed by the ground.
void World::roll(Shot& s) {
  const bool foam = s.shape == Shape::Foam;
  const int cx = std::clamp(s.x >> 16, 0, kWorldW - 1);
  const int32_t slope = std::clamp(ground_at(cx + 3) - ground_at(cx - 3), -1536, 1536);
  s.vx += slope * (foam ? 3 : 5);
  s.vx -= s.vx / (foam ? 14 : 40);
  s.vx = std::clamp(s.vx, -220000, 220000);
  s.x += s.vx;
  if (s.x < 0 || s.x >= kWorldW * 65536) {
    s.alive = false;
    return;
  }
  s.y = (ground_at(s.x >> 16) - 2 * kOne8) * kOne8;
  if (foam) {
    if (s.age % 12 == 0) {
      if (s.age % 24 == 0) emit({Event::Kind::Burn, s.x >> 16, s.y >> 16});
      for (int p = 0; p < 2; ++p) {
        const int32_t d = distance(s.x / kOne8 - tanks_[p].x, s.y / kOne8 - (tanks_[p].y - 3 * kOne8));
        nearest_[p] = std::min(nearest_[p], d / kOne8);
        if (d < 12 * kOne8 && burn_[p] < 44) {
          burn_[p] += info(Weapon::Fizz).points;
          add_points(p, info(Weapon::Fizz).points);
        }
      }
    }
    if (s.age > 110) s.alive = false;
    return;
  }
  for (int p = 0; p < 2; ++p) {
    if (p == shooter_ && s.age < 10) continue;
    if (distance(s.x / kOne8 - tanks_[p].x, s.y / kOne8 - (tanks_[p].y - 5 * kOne8)) < (kTankHit + 2) * kOne8) {
      return hit(s, p);
    }
  }
  s.still = std::abs(s.vx) < 14000 ? static_cast<int16_t>(s.still + 1) : int16_t{0};
  if (s.still > 16 || s.age > 260) hit(s, 1 - shooter_);  // it stopped: burst here
}

void World::tick() {
  if (phase_ != Phase::Flying) return;
  bool active = false;
  ++ticks_;
  for (Shot& s : flying_) {
    if (!s.alive) continue;
    active = true;
    ++s.age;
    if (s.shape == Shape::Roll || s.shape == Shape::Foam) roll(s);
    else if (s.shape == Shape::Drill) drill(s);
    else fly(s);
  }
  for (Pending& p : pending_) {
    if (p.ticks <= 0) continue;
    active = true;
    if (--p.ticks > 0) continue;
    const int32_t y = p.on_ground ? ground_at(p.x / kOne8) : p.y;
    blast(p.x, y, p.weapon, info(p.weapon).radius, info(p.weapon).points);
  }
  rest_ = active ? 0 : rest_ + 1;
  if (rest_ >= 40) end_turn();
}

void World::end_turn() {
  turn_ = 1 - turn_;
  phase_ = shots_[0] >= kShots && shots_[1] >= kShots ? Phase::Over : Phase::Aim;
}

uint32_t World::hash() const {
  uint32_t h = 2166136261u;
  const auto add = [&h](int32_t v) {
    for (int i = 0; i < 4; ++i) h = (h ^ (static_cast<uint32_t>(v) >> (8 * i) & 255u)) * 16777619u;
  };
  for (int32_t v : h_) add(v);
  for (int p = 0; p < 2; ++p) add(tanks_[p].x), add(tanks_[p].y), add(score_[p]), add(moves_[p]), add(shots_[p]);
  add(static_cast<int32_t>(rng_));
  add(turn_);
  return h;
}

}  // namespace dirtduel
