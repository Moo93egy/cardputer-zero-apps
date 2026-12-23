// The match: rules, ball, players and the computer's decisions. No drawing, no input devices, no clock:
// step() advances exactly 1/60 s. The whole state is one plain struct, so it can be copied, stored for
// replays and sent over the network.
//
// Metres. x runs along the pitch, y away from the camera, z up. The middle of the pitch is 0, 0.
#pragma once

#include <cmath>
#include <cstdint>

namespace zk {

constexpr float kDt = 1.f / 60;
constexpr float kHalfX = 22, kHalfY = 13;           // half the pitch
constexpr float kGoalY = 3, kGoalZ = 2.9f;          // half the goal's width, its height
constexpr float kGoalDeep = 1.9f;
constexpr float kBoxX = 6.5f, kBoxY = 6.6f;         // penalty area: depth, half width
constexpr float kSpot = 4.6f;                       // penalty spot, from the goal line
constexpr float kGravity = 15;
constexpr float kBallR = .27f;
constexpr int kTeam = 6, kPlayers = 12;             // player 0 of each team is the goalkeeper
constexpr float kHalfTime = 120, kGoldenTime = 60;  // seconds

struct V2 {
  float x = 0, y = 0;
};
inline V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
inline V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
inline V2 operator*(V2 a, float k) { return {a.x * k, a.y * k}; }
inline float dot(V2 a, V2 b) { return a.x * b.x + a.y * b.y; }
inline float len(V2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
inline V2 unit(V2 a, V2 fallback = {1, 0}) {
  const float l = len(a);
  return l > 1e-4f ? a * (1 / l) : fallback;
}

constexpr float kTap = .1f, kWind = .5f;  // pass keys: this short is the shortest pass, this long the longest
constexpr int kStick = 7;  // the stick pushed all the way

struct Input {
  int8_t mx = 0, my = 0;  // -kStick..kStick; my > 0 is away from the camera
  bool pass = false, shoot = false, high = false, sprint = false;  // high: a long ball over the opponents
  // Only controllers have buttons for these.
  bool through = false;   // a pass into the space in front of a team-mate
  bool change = false;    // another player
  bool close = false;     // slow with the ball close, or facing the opponent who has it
  int8_t ax = 0, ay = 0;  // -1, 0, 1: pass to, or change to, the player over there
};

// 0 for a tap, 1 for the longest press
inline float strength(float hold) {
  const float k = (hold - kTap) / (kWind - kTap);
  return k < 0 ? 0 : k > 1 ? 1 : k;
}
inline V2 stick_of(const Input& in) {  // up to length 1
  const V2 v{static_cast<float>(in.mx) / kStick, static_cast<float>(in.my) / kStick};
  const float l = len(v);
  return l < .25f ? V2{} : l > 1 ? unit(v) : v;
}
// Up or down for shots: all the way with a diagonal, too.
inline float aim_of(const Input& in) {
  const int most = in.mx < 0 ? -in.mx : in.mx, side = in.my < 0 ? -in.my : in.my;
  return in.my == 0 ? 0 : static_cast<float>(in.my) / static_cast<float>(most > side ? most : side);
}

// Touch: bringing the ball under control; Toss: the end of a throw-in
enum class Act : uint8_t { Run, Kick, Volley, Header, Toss, Touch, Slide, Fall, Dive, Hold, Throw, Cheer, Sad };
enum class Phase : uint8_t { Restart, Play, Goal, HalfTime, Shootout, FullTime };
enum class Kind : uint8_t { Kickoff, Throw, Corner, GoalKick, FreeKick, Penalty };
enum class Pass : uint8_t { Short, High, Through };
enum class Level : uint8_t { Easy, Normal, Hard };

enum Event : uint32_t {
  kEvKick = 1, kEvShot = 2, kEvWhistle = 4, kEvGoal = 8, kEvPost = 16, kEvSave = 32, kEvTackle = 64,
  kEvFoul = 128, kEvBounce = 256, kEvNet = 512, kEvEnd = 1024, kEvMiss = 2048, kEvSteal = 4096
};

struct Stats {
  float speed = 1, shot = 1, defence = 1;  // around 1
};

struct Player {
  V2 p, v;
  float face = 0;       // radians
  Act act = Act::Run;
  float t = 0;          // time in this act
  float stride = 0;     // running phase
  float cool = 0;       // cannot touch the ball until 0
  float stamina = 1;
  float side = 0;       // Dive: -1 or 1, towards which y
  float think = 0;      // the computer decides again at 0
  V2 plan;              // where the computer wants to run with the ball
  // Only for the picture: the action before this one, where it stopped, how fast he turns, how far he swings back.
  Act from = Act::Run;
  float from_t = 0, turn = 0, wind = 0;
};

inline void set_act(Player& p, Act act) {
  if (p.act != act) p.from = p.act, p.from_t = p.t;
  p.act = act;
  p.t = 0;
}

// A run to be played into: behind the defence, or on after a pass (one-two).
struct Offer {
  int8_t who = -1;
  float t = 0, rest = 0;  // still running; until the next one
  V2 to;
};

struct Ball {
  float x = 0, y = 0, z = kBallR, vx = 0, vy = 0, vz = 0;
  int8_t owner = -1, last = -1;  // player who has it / touched it last
  float held = 0;                // time with this owner
  float loose = 0;               // time since the last kick
  bool shot = false, tried = false;  // tried: the goalkeeper had his chance at this shot
};

struct Match {
  Player pl[kPlayers];
  Ball ball;
  Phase phase = Phase::Restart;
  Kind kind = Kind::Kickoff;
  float timer = 0;       // time in this phase
  float clock = 0;       // time played in this half
  uint8_t half = 0;      // 0, 1, 2 = golden goal
  uint8_t score[2] = {0, 0};
  int8_t dir[2] = {1, -1};  // which way each team attacks
  int8_t sel[2] = {5, 11};  // the player under control
  bool cpu[2] = {false, true};
  Level level[2] = {Level::Normal, Level::Normal};  // how good the computer plays for this side
  Stats stats[2];
  bool draws = false;      // may end level; otherwise golden goal and penalties
  float goal_time = 4.2f;  // how long the celebration takes; longer over Wi-Fi, where the match runs on behind the replay
  float power[2] = {0, 0};
  bool charging[2] = {false, false};
  float buffered[2] = {0, 0};  // a shot asked for before the ball arrives
  float asked[2] = {0, 0};     // the same for a pass
  bool winding[2] = {false, false};  // a pass key is down and the ball is there: it goes when the key comes up
  float hold[2] = {0, 0};            // how long that key was held: how far the pass goes
  Pass asked_kind[2] = {Pass::Short, Pass::Short};
  V2 asked_way[2];             // where to; nothing: where the stick points when the ball comes
  float run[2] = {0, 0};       // the receiver of a through ball runs on with it instead of coming back for it
  float pressing[2] = {0, 0};  // how long the pass key is held without the ball: closes the opponent down
  float settle[2] = {0, 0};    // changed to this player by itself: he first goes on as he was
  Offer offer[2];
  Input before[2];
  // Restart
  int8_t side = 0, taker = -1, scorer = -1;
  V2 spot;
  bool taken = false;       // Shootout: the kick was made
  float aim = 0;            // the computer's penalty
  // Shootout
  uint8_t kicks[2] = {0, 0}, pens[2] = {0, 0};
  uint8_t pen_log[2] = {0, 0};  // one bit per kick, 1 = goal
  uint32_t events = 0;      // set by step(), cleared by the caller
  uint32_t rng = 1;
  // Statistics
  uint16_t shots[2] = {0, 0}, saves[2] = {0, 0}, steals[2] = {0, 0}, fouls[2] = {0, 0}, passes[2] = {0, 0}, received[2] = {0, 0};
  uint32_t ball_time[2] = {0, 0};
};

inline int side_of(int player) { return player / kTeam; }
inline bool is_keeper(int player) { return player % kTeam == 0; }
inline V2 ball2(const Match& m) { return {m.ball.x, m.ball.y}; }

void start_match(Match& m, uint32_t seed);
void step(Match& m, const Input in[2]);
// 0 or 1 once the match is over, -1 for a draw (only with Match::draws).
int winner(const Match& m);
// A pass is on its way to the player this side has under control.
bool pass_coming(const Match& m, int s);
V2 meet(const Match& m, const Player& p);  // where he can reach the free ball

// Shared by the rules (sim.cpp) and the computer players (ai.cpp).
float rnd(Match& m);                   // 0..1
float rnd2(Match& m);                  // -1..1, more often near 0
void kick_shot(Match& m, int player, float power, float aim, float error);
void kick_chip(Match& m, int player, float aim, float error);  // over the goalkeeper
void kick_pass(Match& m, int player, int to, float error);
void kick_high(Match& m, int player, int to, float error);
void kick_through(Match& m, int player, int to, float error, float lead = 6);
void kick_clear(Match& m, int player, V2 direction);
int pick_receiver(const Match& m, int player, V2 direction, Pass kind, float hold);
float lane(const Match& m, V2 a, V2 b, int against);  // distance of the closest opponent to a line
V2 home(const Match& m, int player);                  // where a player without a job stands
V2 ai_move(Match& m, int player, bool& sprint);
V2 ai_keeper(Match& m, int player);
void ai_with_ball(Match& m, int player, V2& want, bool& sprint);
float keeper_skill(const Match& m, int side);

}  // namespace zk
