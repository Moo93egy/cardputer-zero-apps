// The rules of the game. Everything here is whole-number arithmetic: over Wi-Fi only the players'
// actions travel, and both devices must calculate exactly the same battlefield from them.
//
// Units: positions are 1/256 pixel ("Q8"), speeds are 1/65536 pixel per tick ("Q16"), 60 ticks per
// second. y points down.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace dirtduel {

constexpr int kWorldW = 320;
constexpr int kFloor = 142;      // bedrock: blasts dig no deeper
constexpr int kCeiling = 44;     // dirt piles no higher
constexpr int kWeapons = 20;
constexpr int kShots = 10;       // per player
constexpr int kMoves = 4;        // per player
constexpr int kRulesVersion = 1; // change it whenever the same actions would give another result

enum class Weapon : uint8_t {
  Popper, Thumper, Triplet, Hail, Skipper, Roller, Mole, Mudpie, Scoop, Magnet,
  Ruler, Shove, Fizz, Stilts, Popcorn, Echo, Zipper, Flatten, Swap, Jackpot,
};

struct WeaponInfo {
  const char* name;
  const char* text;  // one line for the pick screen
  int points;        // for a direct hit, per blast
  int radius;        // pixels, per blast
};
const WeaponInfo& info(Weapon w);

enum class Act : uint8_t { Pick, Drive, Fire };

// What a player does. The whole match follows from the seed and the list of actions.
struct Action {
  Act act = Act::Pick;
  uint8_t a = 0;  // Pick, Fire: weapon. Drive: 0 = left, 1 = right
  uint8_t b = 0;  // Fire: angle in degrees, 0 = right, 90 = up, 180 = left
  uint8_t c = 0;  // Fire: power, 1..100
};

enum class Phase : uint8_t { Draft, Aim, Flying, Over };

enum class Shape : uint8_t { Shell, Small, Big, Roll, Foam, Kernel, Drill };

struct Shot {
  bool alive = false;
  Shape shape = Shape::Shell;
  Weapon weapon = Weapon::Popper;
  int32_t x = 0, y = 0;    // Q16
  int32_t vx = 0, vy = 0;  // Q16
  int16_t age = 0, bounces = 0, still = 0;
};

struct Pending {  // a blast that goes off later
  int16_t ticks = 0;
  int32_t x = 0, y = 0;  // Q8
  Weapon weapon = Weapon::Popper;
  bool on_ground = false;  // take the height of the ground when it goes off
};

struct Tank {
  int32_t x = 0, y = 0;  // Q8, the middle of its tracks
};

// What happened, for the picture and the sound. Never read by the rules.
struct Event {
  enum class Kind : uint8_t { Fire, Blast, Bounce, Dirt, Beam, Split, Points, Burn, Swap, Drive, Lost } kind;
  int x = 0, y = 0;    // pixels
  int x2 = 0, y2 = 0;  // Beam: the end
  int r = 0;           // Blast, Dirt: radius
  int player = 0;      // Fire, Drive: who. Points: who gets them
  int value = 0;       // Points
};

class World {
 public:
  explicit World(uint32_t seed = 1, int first = 0);

  bool legal(const Action& action) const;
  bool apply(const Action& action);  // false, and nothing changes, when it is not legal
  void tick();
  bool busy() const { return phase_ == Phase::Flying; }

  Phase phase() const { return phase_; }
  int turn() const { return turn_; }                       // whose pick or shot it is
  int owner(Weapon w) const { return owner_[idx(w)]; }     // -1 = not picked
  bool used(Weapon w) const { return used_[idx(w)]; }
  int picked() const { return picked_; }
  int score(int p) const { return score_[p]; }
  int moves(int p) const { return moves_[p]; }
  int shots(int p) const { return shots_[p]; }             // fired so far
  const Tank& tank(int p) const { return tanks_[p]; }
  const std::array<int32_t, kWorldW>& ground() const { return h_; }  // Q8
  int32_t ground_at(int x) const { return h_[x < 0 ? 0 : x >= kWorldW ? kWorldW - 1 : x]; }
  bool buried(int p) const;
  const std::array<Shot, 48>& flying() const { return flying_; }
  // Points that came from shot number `n` (0..9) of player p, for p; what the shooter gave away to the
  // other player is negative.
  int shot_points(int p, int n) const { return per_shot_[p][n]; }
  // Closest any blast of the current shot came to tank p, in pixels. The computer aims with it.
  int nearest(int p) const { return nearest_[p]; }
  uint32_t hash() const;

  std::vector<Event> events;  // filled by apply() and tick(), emptied by the reader
  bool quiet = false;         // no events: for trial shots

  static void muzzle(const Tank& tank, int angle, int32_t& x, int32_t& y);  // Q8

 private:
  static size_t idx(Weapon w) { return static_cast<size_t>(w); }
  uint32_t random(uint32_t n);
  void make_ground();
  int32_t rest_height(int32_t x) const;
  void settle();
  void place_tanks(bool dirt_added);
  void add_points(int hit_tank, int points);
  void blast(int32_t x, int32_t y, Weapon w, int radius, int points, bool dig = true);
  void heap(int32_t x, int radius);
  void fire(Weapon w, int angle, int power);
  void beam(int angle);
  Shot* spawn(Shape shape, Weapon w, int32_t x, int32_t y, int32_t vx, int32_t vy);
  void later(int ticks, int32_t x, int32_t y, Weapon w, bool on_ground);
  void fly(Shot& s);
  void roll(Shot& s);
  void drill(Shot& s);
  void hit(Shot& s, int tank);
  void end_turn();
  void emit(const Event& e) { if (!quiet) events.push_back(e); }

  uint32_t rng_;
  Phase phase_ = Phase::Draft;
  int turn_ = 0, shooter_ = 0, picked_ = 0, rest_ = 0, ticks_ = 0;
  std::array<int32_t, kWorldW> h_{};
  std::array<Tank, 2> tanks_{};
  std::array<int8_t, kWeapons> owner_{};
  std::array<bool, kWeapons> used_{};
  int score_[2] = {}, moves_[2] = {kMoves, kMoves}, shots_[2] = {}, nearest_[2] = {999, 999};
  int per_shot_[2][kShots] = {};
  int burn_[2] = {};
  std::array<Shot, 48> flying_{};
  std::array<Pending, 16> pending_{};
};

}  // namespace dirtduel
