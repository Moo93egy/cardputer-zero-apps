// Checks of the rules, the teams and the way through the menus. Needs no 3D chip.
#include <linux/input.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <set>
#include <string>
#include <vector>

#include "angles.h"
#include "audio.h"
#include "bot.h"
#include "device.h"
#include "buttons.h"
#include "body.h"
#include "game.h"
#include "sim.h"
#include "smooth.h"
#include "teams.h"

using namespace ze;

static int g_failed = 0;
#define CHECK(x)                                              \
  do {                                                        \
    if (!(x)) {                                               \
      std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x);     \
      ++g_failed;                                             \
    }                                                         \
  } while (0)

static bool sane(const Match& m) {
  for (const Player& p : m.pl)
    if (!(std::fabs(p.p.x) < kHalfX + 8 && std::fabs(p.p.y) < kHalfY + 6 && p.stamina >= 0 && p.stamina <= 1)) return false;
  return std::fabs(m.ball.x) < 75 && std::fabs(m.ball.y) < 60 && m.ball.z > 0 && m.ball.z < 40;
}

static void run_to(Match& m, Phase phase, int limit = 60 * 60) {
  const Input none[2] = {};
  for (int i = 0; i < limit && m.phase != phase; ++i) step(m, none);
}

static void test_angles() {
  float worst = 0;
  for (float x = -30; x < 30; x += .003f) worst = std::max({worst, std::fabs(sine(x) - std::sin(x)), std::fabs(cosine(x) - std::cos(x))});
  for (float a = -3.14f; a < 3.14f; a += .001f) worst = std::max(worst, std::fabs(angle_of(3 * std::sin(a), 3 * std::cos(a)) - a));
  CHECK(worst < 3e-5f);
  CHECK(angle_of(0, 0) == 0);
}

static void test_teams() {
  std::set<std::string> codes, names;
  for (int i = 0; i < kTeamCount; ++i) {
    const Team& t = kTeams[i];
    CHECK(t.group == i / kTeamsPerGroup);
    CHECK(std::strlen(t.code) == 3);
    CHECK(codes.insert(t.code).second);
    CHECK(names.insert(t.name).second);
    for (const Team& other : kTeams) CHECK(!clash(t.home, other.home) || !clash(t.home, other.away));
    std::set<int> numbers;
    int keepers = 0;
    for (const Person& p : t.squad) {
      CHECK(numbers.insert(p.number).second && p.rating >= 60 && p.rating <= 95);
      keepers += p.role == Role::GK;
      for (const char* c = p.name; *c; ++c) CHECK(*c >= 32 && *c < 127);  // the font has no other letters
    }
    CHECK(keepers == 2);
    // Every formation gets a goalkeeper in goal and nobody twice.
    for (int f = 0; f < kFormationCount; ++f) {
      Sheet sheet;
      sheet.formation = static_cast<uint8_t>(f);
      line_up(t, sheet);
      CHECK(valid(sheet));
      for (int k = 0; k < kTeam; ++k) CHECK((t.squad[sheet.line[k]].role == Role::GK) == (k == 0));
    }
    const Bars bars = bars_of(t);
    CHECK(bars.overall >= 60 && bars.overall <= 92);
  }
  Sheet broken = best_sheet(kTeams[0]);
  broken.line[3] = broken.line[4];
  CHECK(!valid(broken));
}

// A pass to somebody behind the last defender: free kick for the others, unless the rule is off.
static void test_offside() {
  for (const bool rule : {true, false}) {
    Match m;
    m.cpu[0] = false, m.offside = rule;
    start_match(m, 9);
    m.phase = Phase::Play;
    for (int i = kTeam + 1; i < kPlayers; ++i) m.pl[i].p = {8, static_cast<float>(i - 16) * 4.f};
    for (int i = 1; i < kTeam; ++i) m.pl[i].p = {-20, static_cast<float>(i - 5) * 4.f};
    m.pl[5].p = {0, -20}, m.pl[10].p = {16, -20};
    m.ball.owner = m.ball.last = m.sel[0] = 5, m.ball.x = .6f, m.ball.y = -20;
    kick_pass(m, 5, 10, 0);
    if (rule) CHECK(m.ahead >> 10 & 1);
    const Input none[2] = {};
    bool called = false;
    for (int i = 0; i < 180 && m.phase == Phase::Play && m.ball.owner < 0; ++i) step(m, none), called = called || (m.events & kEvOffside);
    CHECK(called == rule);
    if (rule) CHECK(m.phase == Phase::Restart && m.kind == Kind::FreeKick && m.side == 1);
    // From an own player who is level with the defence it is fine.
    CHECK(offside_line(m, 0) >= 0);
  }
}

static void test_goal() {
  Match m;
  m.cpu[0] = true;
  start_match(m, 3);
  run_to(m, Phase::Play);
  CHECK(m.phase == Phase::Play);
  // Past the goalkeeper, a step from the line
  m.ball = Ball{};
  m.ball.x = m.dir[0] * (kHalfX - .3f), m.ball.y = 2.9f, m.ball.z = 1, m.ball.vx = m.dir[0] * 20.f;
  m.ball.last = 4;
  for (int i = 0; i < 20 && m.phase == Phase::Play; ++i) step(m, std::array<Input, 2>{}.data());
  CHECK(m.phase == Phase::Goal);
  CHECK(m.score[0] == 1 && m.score[1] == 0);
  CHECK(m.scorer == 4);
  CHECK(m.events & kEvGoal);
  step(m, std::array<Input, 2>{}.data());
  for (const Player& p : m.pl) CHECK(p.act != Act::Cheer);  // nobody celebrates
  run_to(m, Phase::Restart);
  CHECK(m.kind == Kind::Kickoff && m.side == 1);
}

static void test_out_of_play() {
  for (const bool sideline : {true, false}) {
    Match m;
    m.cpu[0] = true;
    start_match(m, 4);
    run_to(m, Phase::Play);
    m.ball = Ball{};
    m.ball.last = 2;  // the first team touched it last, so the second gets it
    if (sideline) m.ball.x = 3, m.ball.y = kHalfY - .1f, m.ball.vy = 12, m.ball.x = 3;
    else m.ball.x = m.dir[0] * (kHalfX - .1f), m.ball.y = 9, m.ball.vx = m.dir[0] * 12.f;
    for (int i = 0; i < 40 && m.phase == Phase::Play; ++i) step(m, std::array<Input, 2>{}.data());
    CHECK(m.phase == Phase::Restart);
    CHECK(m.kind == (sideline ? Kind::Throw : Kind::GoalKick));
    CHECK(m.side == 1);
  }
}

// Whole matches with a stand-in for the person: they end, with a winner, and nothing leaves the ground.
static void test_matches() {
  for (uint32_t seed = 1; seed <= 6; ++seed) {
    Match m;
    m.level[1] = static_cast<Level>(seed % 3);
    put_on(m, 0, kTeams[seed * 5], best_sheet(kTeams[seed * 5]));
    start_match(m, seed);
    Bot bot;
    bool ok = true;
    int steps = 0;
    for (; steps < 60 * 60 * 15 && m.phase != Phase::FullTime; ++steps) {
      const Input in[2] = {bot.play(m, 0), {}};
      step(m, in);
      ok = ok && sane(m);
    }
    CHECK(ok);
    CHECK(m.phase == Phase::FullTime);
    CHECK(winner(m) == 0 || winner(m) == 1);
    CHECK(m.shots[0] + m.shots[1] > 0);
  }
}

// The same inputs give the same match: replays and network play depend on it.
// The four keys: a long ball over everybody, a pass asked for before the ball arrives, a shot past the goalkeeper.
static void test_keys() {
  const auto set_up = [](Match& m) {
    m = Match{};
    m.cpu[0] = false, m.cpu[1] = true;
    start_match(m, 5);
    m.phase = Phase::Play;
    for (int i = 0; i < kPlayers; ++i) m.pl[i].p = {i < kTeam ? -30.f : 30.f, static_cast<float>(i % kTeam) * 3 - 15}, m.pl[i].v = {};
    m.pl[2].p = {-12, 0}, m.pl[4].p = {9, 0};
    for (int i : {13, 14, 15}) m.pl[i].p = {-5 + 3.f * static_cast<float>(i - 13), 0};
    m.sel[0] = 2, m.ball.owner = m.ball.last = 2, m.ball.x = -11.5f, m.ball.y = 0;
  };
  Match m;
  set_up(m);
  Input in[2];
  in[0].mx = kStick, in[0].high = true;
  float top = 0;
  step(m, in), in[0].high = false;
  CHECK(m.sel[0] == 2 && m.ball.owner == 2);  // it goes when the key comes up
  step(m, in), in[0] = {};
  CHECK(m.sel[0] == 4 && m.ball.owner < 0);
  for (int i = 0; i < 150 && m.ball.owner < 0; ++i) step(m, in), top = std::max(top, m.ball.z);
  CHECK(top > 1.8f);
  // Three opponents run for it as well, so not every one arrives.
  int arrived[2] = {};
  for (int level = 0; level < 2; ++level)
    for (uint32_t k = 1; k <= 40; ++k) {
      set_up(m);
      m.level[1] = static_cast<Level>(level), m.rng = k * 991;
      for (int i : {13, 14, 15}) m.pl[i].p = m.pl[i].p + V2{static_cast<float>(k * 7 % 11) * .5f - 2.5f, static_cast<float>(k * static_cast<uint32_t>(i) % 13) - 6};
      in[0].mx = kStick, in[0].my = 0, in[0].high = true;
      step(m, in), in[0].high = false, step(m, in);  // the direction stays pressed
      for (int i = 0; i < 150 && m.phase == Phase::Play && m.ball.owner < 0; ++i) step(m, in);
      arrived[level] += m.ball.owner >= 0 && side_of(m.ball.owner) == 0;
    }
  std::printf("high balls between three opponents: %d and %d of 40\n", arrived[0], arrived[1]);
  CHECK(arrived[0] >= 28 && arrived[1] >= 16);
  in[0] = {};

  set_up(m);
  m.pl[4].p = {-11, 13}, m.pl[5].p = {0, 13};  // a triangle: first across, then forward without stopping
  in[0].my = kStick, in[0].pass = true;
  step(m, in), in[0].pass = false, step(m, in), in[0] = {};
  CHECK(m.sel[0] == 4);
  for (int i = 0; i < 12; ++i) step(m, in);
  CHECK(m.ball.owner < 0);
  in[0].mx = kStick, in[0].pass = true;
  step(m, in), in[0].pass = false;
  CHECK(m.sel[0] == 4);  // still the same player
  bool on = false;
  for (int i = 0; i < 90 && !on; ++i) step(m, in), on = m.ball.last == 4 && m.ball.owner < 0;
  CHECK(on && m.sel[0] == 5);

  for (float keeper : {-1.f, 1.f}) {  // no direction pressed: away from the goalkeeper
    set_up(m);
    for (int i = kTeam; i < kPlayers; ++i) m.pl[i].p = {-15, 8 - static_cast<float>(i - kTeam)};
    m.pl[2].p = {27, 0}, m.ball.x = 27.5f, m.pl[kTeam].p = {41, keeper};
    in[0] = {}, in[0].shoot = true;
    for (int i = 0; i < 12; ++i) step(m, in);
    in[0] = {};
    step(m, in);
    CHECK(m.ball.shot && m.ball.vy * keeper < 0);
  }
}

// How long the key is held picks the closer or the further one of two in the same direction.
static void test_hold() {
  const auto pass = [](int steps, Pass kind, Match& m) {
    m = Match{};
    m.cpu[0] = false, m.cpu[1] = true;
    start_match(m, 9);
    m.phase = Phase::Play;
    for (int i = 0; i < kPlayers; ++i) m.pl[i].p = {-18.f, static_cast<float>(i) * 1.5f - 9}, m.pl[i].v = {};
    m.pl[2].p = {-10, 0}, m.pl[4].p = {-3, .8f}, m.pl[5].p = {9, -.8f};
    m.sel[0] = 2, m.ball.owner = m.ball.last = 2, m.ball.x = -9.5f, m.ball.y = 0, m.ball.held = 1;
    Input in[2];
    in[0].mx = kStick;
    int went = 0;
    for (int i = 0; i < 60 && m.ball.owner == 2; ++i) {
      (kind == Pass::High ? in[0].high : kind == Pass::Through ? in[0].through : in[0].pass) = i < steps;
      m.pl[2].p = {-10, 0}, m.pl[4].p = {-3, .8f}, m.pl[5].p = {9, -.8f};
      step(m, in);
      went = i;
    }
    CHECK(m.ball.owner < 0 && !m.winding[0]);
    return went;
  };
  Match m;
  for (const Pass kind : {Pass::Short, Pass::Through}) {
    CHECK(pass(4, kind, m) == 4 && m.sel[0] == 4);
    pass(27, kind, m);
    CHECK(m.sel[0] == 5);
    // The receiver stays under control although others are closer to the ball at first.
    const Input none[2];
    for (int i = 0; i < 40 && m.ball.owner < 0; ++i) {
      step(m, none);
      CHECK(m.sel[0] == 5);
    }
  }
  CHECK(pass(99, Pass::Short, m) <= static_cast<int>(kWind / kDt) + 1);  // goes by itself at the longest
  CHECK(m.sel[0] == 5);
}

// A ball at the height of the head is headed, one at the hip volleyed; a hard pass takes a touch.
static void test_acts() {
  for (const auto& [z, act] : {std::pair{kBallR, Act::Kick}, std::pair{1.1f, Act::Volley}, std::pair{2.f, Act::Header}}) {
    Match m;
    m.cpu[0] = false;
    start_match(m, 4);
    m.phase = Phase::Play;
    m.ball.owner = m.ball.last = 5, m.ball.z = z;
    m.pl[5].act = Act::Run;
    kick_shot(m, 5, .5f, 0, 1);
    CHECK(m.pl[5].act == act && m.pl[5].from == Act::Run);
  }
  // While a side has the ball somebody runs for it, and a pass back to who has just passed is possible.
  int runs = 0, touches = 0;
  Match m;
  m.cpu[0] = false;
  start_match(m, 12);
  Bot bot;
  for (int i = 0; i < 60 * 120; ++i) {
    const Input in[2] = {bot.play(m, 0), {}};
    const float was = m.offer[0].t;
    step(m, in);
    runs += m.offer[0].t > was;
    for (const Player& p : m.pl) touches += p.act == Act::Touch && p.t == 0;
    if (m.offer[0].t > 0) CHECK(m.offer[0].who > 0 && m.offer[0].who < kTeam);
  }
  std::printf("two minutes: %d runs, %d first touches\n", runs, touches);
  CHECK(runs > 5 && touches > 5);
}

static void test_same_again() {
  Match a, b;
  start_match(a, 11), start_match(b, 11);
  Bot bot;
  for (int i = 0; i < 60 * 90; ++i) {
    const Input in[2] = {bot.play(a, 0), {}};
    step(a, in), step(b, in);
  }
  CHECK(a.rng == b.rng && a.ball.x == b.ball.x && a.ball.y == b.ball.y && a.pl[17].p.x == b.pl[17].p.x);
}

static void test_shootout() {
  Match m;
  m.cpu[0] = true;
  start_match(m, 8);
  run_to(m, Phase::Play);
  m.half = 2, m.clock = kGoldenTime - .1f;
  m.ball.x = m.ball.y = 0;
  run_to(m, Phase::Shootout);
  CHECK(m.phase == Phase::Shootout);
  run_to(m, Phase::FullTime, 60 * 60 * 5);
  CHECK(m.phase == Phase::FullTime);
  CHECK(m.pens[0] != m.pens[1]);
  CHECK(winner(m) == (m.pens[1] > m.pens[0]));
}

// The orders do what they say, both ends of the pitch alike, and the named players take the kicks.
static void test_plans() {
  const Team& team = kTeams[14];
  const auto ready = [&](const Sheet& mine, uint32_t seed) {
    Match m;
    m.cpu[0] = m.cpu[1] = true;
    put_on(m, 0, team, mine), put_on(m, 1, team, best_sheet(team));
    start_match(m, seed);
    return m;
  };
  Sheet plain = best_sheet(team);
  std::fill(plain.key, plain.key + kOrderKeys, uint8_t{0});
  // Mean place of everybody while the own side has the ball, and while it has not
  struct Mean {
    double x[2][kTeam] = {}, y[2][kTeam] = {}, near[2] = {};
    int n[2] = {};
  };
  const auto watch = [&](Order o, int push = 0, const Sheet* sheet = nullptr) {
    Mean mean;
    for (uint32_t k = 1; k <= 6; ++k) {
      Match m = ready(sheet ? *sheet : plain, k * 91);
      m.cards = false;
      const Input none[2] = {};
      for (int i = 0; i < 60 * 90 && m.phase != Phase::HalfTime; ++i) {
        m.brain[0] = 9;  // nobody else decides
        if (o != Order::None) m.active[0] = static_cast<uint16_t>(1u << static_cast<int>(o));
        m.push[0] = static_cast<int8_t>(push);
        step(m, none);
        if (m.phase != Phase::Play || m.ball.owner < 0) continue;
        const int w = side_of(m.ball.owner) == 0 ? 0 : 1;
        ++mean.n[w];
        double one = 99, two = 99;  // the two closest to the ball
        for (int p = 0; p < kTeam; ++p) mean.x[w][p] += m.pl[p].p.x * m.dir[0], mean.y[w][p] += m.pl[p].p.y * m.dir[0];
        for (int p = 1; p < kTeam; ++p) {
          const double far = len(m.pl[p].p - ball2(m));
          if (far < one) two = one, one = far;
          else two = std::min(two, far);
        }
        mean.near[w] += two;
      }
    }
    for (int w = 0; w < 2; ++w) {
      for (int p = 0; p < kTeam; ++p) mean.x[w][p] /= mean.n[w], mean.y[w][p] /= mean.n[w];
      mean.near[w] /= mean.n[w];
    }
    return mean;
  };
  const auto all = [](const double* v) { double sum = 0; for (int i = 1; i < kTeam; ++i) sum += v[i] / 10; return sum; };
  const auto width = [](const double* v) { double sum = 0; for (int i = 1; i < kTeam; ++i) sum += std::fabs(v[i]) / 10; return sum; };
  const Mean base = watch(Order::None), left = watch(Order::Left), right = watch(Order::Right), centre = watch(Order::Centre), press = watch(Order::Press),
             counter = watch(Order::Counter), trap = watch(Order::Trap), swap = watch(Order::Swap), back = watch(Order::Overlap), up = watch(Order::None, 2), down = watch(Order::None, -2);
  int last = 0;  // who plays furthest forward
  for (int i = 1; i < kTeam; ++i) if (kFormations[plain.formation].places[i].depth > kFormations[plain.formation].places[last].depth) last = i;
  std::printf("orders: side %.1f %.1f %.1f, width %.1f to %.1f, second man at %.2f to %.2f, forward waits at %.1f to %.1f, line %.1f to %.1f, joins in %.1f to %.1f, team %.1f %.1f %.1f\n",
              all(left.y[0]), all(base.y[0]), all(right.y[0]), width(base.y[0]), width(centre.y[0]), base.near[1], press.near[1], base.x[1][last], counter.x[1][last],
              base.x[1][2], trap.x[1][2], base.x[0][2], back.x[0][2], all(down.x[0]), all(base.x[0]), all(up.x[0]));
  CHECK(all(left.y[0]) > all(base.y[0]) + 1 && all(right.y[0]) < all(base.y[0]) - 1);
  CHECK(width(centre.y[0]) < width(base.y[0]) - 1);
  CHECK(press.near[1] < base.near[1] - .4 && counter.x[1][last] > base.x[1][last] + 2 && trap.x[1][2] > base.x[1][2] + 1 && back.x[0][2] > base.x[0][2] + 5);
  CHECK(all(up.x[0]) > all(down.x[0]) + 3);
  for (int i = 1; i < kTeam; ++i)
    if (const Place& p = kFormations[plain.formation].places[i]; p.depth > .3f && std::fabs(p.y) > 11) CHECK(swap.y[0][i] * p.y < 0);

  // Habits and moved places
  Sheet moved = plain;
  moved.will[1] = 1, moved.aside[3] = 6, moved.ahead[3] = 4;
  const Mean other = watch(Order::None, 0, &moved);
  CHECK(other.x[0][1] > base.x[0][1] + 2 && other.y[0][3] > base.y[0][3] + 2 && other.x[0][3] > base.x[0][3] + 2);
  // A man-marker stays with his man.
  Sheet marks = plain;
  marks.mark[2] = kMan + 10;
  double with = 0, without = 0;
  for (const bool on : {true, false}) {
    int n = 0;
    double sum = 0;
    for (uint32_t k = 1; k <= 8; ++k) {
      Match m = ready(on ? marks : plain, k * 7);
      const Input none[2] = {};
      for (int i = 0; i < 60 * 90; ++i) {
        step(m, none);
        if (m.phase == Phase::Play && m.ball.owner >= kTeam && m.ball.owner != 21) sum += len(m.pl[2].p - m.pl[21].p), ++n;
      }
    }
    (on ? with : without) = sum / n;
  }
  std::printf("man-marking: %.1f m away, otherwise %.1f m\n", with, without);
  CHECK(with < without - 1.5);

  // Keys: on, off, one way to attack at a time, the second formation, forward and back
  Sheet keys = plain;
  keys.key[0] = static_cast<uint8_t>(Order::Left), keys.key[1] = static_cast<uint8_t>(Order::Right), keys.key[2] = static_cast<uint8_t>(Order::Second), keys.second = 13, keys.automatic = 0;
  Match m = ready(keys, 5);
  m.cpu[0] = false;
  const auto press_key = [&m](int k) {
    Input in[2];
    in[0].order = static_cast<uint8_t>(k), step(m, in), step(m, in);
    in[0].order = 0, step(m, in);
  };
  press_key(1);
  CHECK(has(m, 0, Order::Left));
  press_key(2);
  CHECK(has(m, 0, Order::Right) && !has(m, 0, Order::Left));
  press_key(2), press_key(3), press_key(4);
  CHECK(m.active[0] == 1u << static_cast<int>(Order::Second) && m.formation[0] == 13);
  press_key(3);
  CHECK(m.active[0] == 0 && m.formation[0] == plain.formation);
  for (int i = 0; i < 4; ++i) press_key(6);
  CHECK(m.push[0] == 2);
  press_key(5);
  CHECK(m.push[0] == 1);

  // Kick takers
  Sheet jobs = plain;
  for (int i = 0; i < kJobs; ++i) jobs.job[i] = static_cast<int8_t>(jobs.line[2 + i]);
  int corners = 0, free_kicks = 0, penalties = 0;
  for (uint32_t k = 1; k <= 40; ++k) {
    m = ready(jobs, k * 3);
    m.cards = false;
    const Input none[2] = {};
    Phase before = m.phase;
    for (int i = 0; i < 60 * 60 * 7 && m.phase != Phase::FullTime; ++i) {
      step(m, none);
      if (m.phase == Phase::Restart && before != Phase::Restart && m.side == 0) {
        const float d = m.dir[0], away = kHalfX - m.spot.x * d;
        if (m.kind == Kind::Corner) {
          CHECK(m.taker == (m.spot.y * d > 0 ? 6 : 7));
          ++corners;
        }
        if (m.kind == Kind::Penalty) {
          CHECK(m.taker == 3);
          ++penalties;
        }
        if (m.kind == Kind::FreeKick && away < kHalfX) {
          CHECK(m.taker == (away < 26 ? 4 : 5));
          ++free_kicks;
        }
      }
      before = m.phase;
    }
  }
  std::printf("kick takers: %d corners, %d free kicks, %d penalties\n", corners, free_kicks, penalties);
  CHECK(corners > 1 && free_kicks > 2);
}

// Running: no part of a player may jump from one picture to the next, and a foot on the grass stays where it is.
void test_running() {
  for (const float speed : {5.f, 6.5f, 8.f}) {
    Player p;
    p.v = {speed, 0}, p.t = 9;
    const auto foot = [&p](int bone) {  // the sole under the ankle, which stands at .115 beside the middle
      const Bones b = pose(p, 3, 0);
      const float* r = b.rows + bone * 12;
      const float y = bone == kFootR ? -.115f : .115f;
      return V3{r[1] * y + r[2] * .13f + r[3], r[5] * y + r[6] * .13f + r[7], r[9] * y + r[10] * .13f + r[11]};
    };
    float jump = 0, slip = 0;
    int stands = 0;
    V3 last[2] = {foot(kFootR), foot(kFootL)}, moved[2];
    for (int i = 0; i < 600; ++i) {
      p.p.x += speed * kDt, p.stride += speed * kDt * 1.75f;
      for (int k = 0; k < 2; ++k) {
        const V3 now = foot(k ? kFootL : kFootR), way = now - last[k];
        if (i) jump = std::max(jump, len(V2{way.x - moved[k].x, way.z - moved[k].z}));
        if (last[k].z < .135f && now.z < .135f) slip += std::fabs(way.x), ++stands;
        last[k] = now, moved[k] = way;
      }
    }
    std::printf("running %.1f m/s: a step changes by at most %.3f m per picture, a standing foot slips %.4f m\n", speed, jump, slip / static_cast<float>(stands));
    CHECK(jump < .0155f * speed && stands > 60 && slip / static_cast<float>(stands) < .012f);
  }
}

// Running one way at full speed, then back: how long until he faces and runs the other way
static void test_turning() {
  for (const bool with_ball : {false, true}) {
    Match m;
    start_match(m, 3);
    m.phase = Phase::Play, m.cpu[0] = false;
    for (int i = 0; i < kPlayers; ++i) m.pl[i].p = {i < kTeam ? -30.f : 30.f, -20 + 4.f * static_cast<float>(i % kTeam)};
    const int who = 6;
    m.sel[0] = who;
    m.pl[who].p = {-10, 0};
    m.ball.x = with_ball ? -10.f : 25.f, m.ball.y = with_ball ? 0.f : 26.f, m.ball.owner = with_ball ? who : -1;
    m.plan[0].manual = true;
    Input in[2];
    in[0].mx = kStick;
    for (int i = 0; i < 60; ++i) step(m, in);
    CHECK(m.pl[who].v.x > 4 && (m.ball.owner == who) == with_ball);
    in[0].mx = -kStick;
    int faces = 0, runs = 0;
    for (int i = 1; i < 120 && !runs; ++i) {
      step(m, in);
      if (!faces && std::cos(m.pl[who].face) < -.9f) faces = i;
      if (m.pl[who].v.x < -4) runs = i;
    }
    std::printf("turning round %s: faces the other way after %d ms, runs after %d ms\n", with_ball ? "with the ball" : "without it", faces * 1000 / 60, runs * 1000 / 60);
    CHECK(faces > 0 && faces <= 15 && runs > 0 && runs <= 24);
  }
}

// Cards, playing on with fewer, and the ways to end a level match
static void test_rules() {
  int yellow = 0, red = 0, fouls = 0;
  for (uint32_t k = 1; k <= 60; ++k) {
    Match m;
    m.cpu[0] = m.cpu[1] = true;
    m.half_time = 300;
    start_match(m, k * 51);
    const Input none[2] = {};
    for (int i = 0; i < 60 * 60 * 25 && m.phase != Phase::FullTime; ++i) {
      m.events = 0;
      step(m, none);
      yellow += (m.events & kEvYellow) != 0, red += (m.events & kEvRed) != 0;
      if (m.phase == Phase::Play && m.leaving < 0)
        for (int p = 0; p < kPlayers; ++p) if (is_off(m, p)) {
            CHECK(m.pl[p].p.y < -40 && m.ball.owner != p && m.taker != p);
          }
    }
    CHECK(m.phase == Phase::FullTime);
    fouls += m.fouls[0] + m.fouls[1];
    int off = 0;
    for (int p = 0; p < kPlayers; ++p) off += is_off(m, p);
    CHECK(off <= 6);
  }
  std::printf("cards in 60 matches: %d fouls, %d yellow, %d red\n", fouls, yellow, red);
  CHECK(yellow > 10 && yellow < fouls && red < yellow);

  // Three men down and one of them a taker: still a match with corners, penalties and all.
  for (uint32_t k = 1; k <= 8; ++k) {
    Match m;
    m.cpu[0] = m.cpu[1] = true;
    m.ending = k % 2 ? Ending::Penalties : Ending::Extra;
    m.off = 1u << 10 | 1u << 5 | 1u << 2 | 1u << 21;
    m.plan[0].penalty = m.plan[0].corner_left = m.plan[0].corner_right = 5;
    m.half_time = 60;
    start_match(m, k * 13);
    const Input none[2] = {};
    int most = 0;
    for (int i = 0; i < 60 * 60 * 20 && m.phase != Phase::FullTime; ++i) {
      if (m.phase == Phase::Play) m.score[1] = m.score[0];  // always level
      step(m, none);
      most = std::max<int>(most, m.half);
      if (m.phase == Phase::Restart || m.phase == Phase::Shootout) CHECK(!is_off(m, m.taker));
      if (m.ball.owner >= 0) CHECK(!is_off(m, m.ball.owner));
    }
    CHECK(m.phase == Phase::FullTime && (m.kicks[0] > 0 || m.score[0] != m.score[1]));
    CHECK(most <= (k % 2 ? 1 : 3) && (m.kicks[0] == 0 || most == (k % 2 ? 1 : 3)));
  }

  Match pens;
  pens.cpu[0] = pens.cpu[1] = true;
  start_penalties(pens, 4);
  CHECK(pens.phase == Phase::Shootout);
  run_to(pens, Phase::FullTime, 60 * 60 * 5);
  CHECK(winner(pens) >= 0 && pens.clock == 0);

  // Training: the ball always comes back to the same side, for every exercise.
  for (int d = 1; d <= 4; ++d) {
    Match m;
    m.cpu[0] = false;
    m.drill = static_cast<Drill>(d);
    m.goal_time = 3;
    m.off = ((1u << 10) - 1) << 12;
    start_match(m, 9);
    Bot bot;
    int restarts = 0, wrong = 0;
    Phase before = m.phase;
    Input in[2];
    for (int i = 0; i < 60 * 120; ++i) {
      in[0] = bot.play(m, 0);
      step(m, in);
      if (m.phase == Phase::Restart && before != Phase::Restart) {
        ++restarts, wrong += m.side != 0;
        if (d > 1 && restarts > 1 && before != Phase::Goal) wrong += m.kind != (d == 2 ? Kind::FreeKick : d == 3 ? Kind::Corner : Kind::Penalty);
      }
      before = m.phase;
    }
    std::printf("exercise %d: %d attempts, %d goals\n", d, restarts, m.score[0]);
    CHECK(restarts > 4 && wrong == 0 && m.clock == 0 && m.score[1] == 0);
  }
}

static void test_settings() {
  Settings a;
  a.team = 34, a.rival = 0, a.level = 2, a.daytime = 1, a.rain = 1, a.sound = 0, a.camera = 3, a.zoom = -2;
  Sheet plan = best_sheet(kTeams[34]);
  a.keep(34, plan);
  CHECK(a.sheets.empty());  // nothing to keep
  plan.formation = 12, plan.push = -1, plan.will[4] = 1, plan.mark[2] = 9, plan.ahead[7] = -3, plan.job[1] = 5, plan.key[2] = 7;
  a.keep(34, plan);
  Settings b;
  b.load(a.save());
  CHECK(b.team == 34 && b.rival == 0 && b.level == 2 && b.weather() == 3 && !b.sound && b.camera == 3 && b.zoom == -2);
  CHECK(b.save() == a.save() && b.sheet(34).formation == 12 && b.sheet(34).ahead[7] == -3 && b.sheet(34).job[1] == 5);
  b.load("plan34000 77 plan99000 1 plan34 plan 3 plan9999999999 1 zoom 9");
  CHECK(b.sheets.empty() && b.zoom == -2);  // a formation that does not exist
  b.load("team 99 rival -4 nonsense 3 level x");
  CHECK(b.team == 34 && b.rival == 0 && b.level == 2);
}

static void test_cup() {
  int titles[2] = {}, through = 0;
  for (uint32_t k = 1; k <= 300; ++k) {
    Settings set;
    Cup& cup = set.cup;
    const int team = static_cast<int>(k * 7 % kTeamCount);
    cup.start(team, static_cast<int>(k % 3), k * 977);
    CHECK(cup.team[cup.me] == team && cup.my_rival() != team);
    std::set<int> teams(cup.team, cup.team + kCupTeams);
    CHECK(teams.size() == kCupTeams);
    int matches = 0;
    while (cup.round < kCupRounds) {
      const int round = cup.round, rival = cup.my_rival();
      CHECK(cup.my_game() >= first_game(round) && rival >= 0 && rival != team);
      // Every place plays at most once in a round.
      std::set<int> playing;
      for (int g = first_game(round); g < first_game(round) + game_count(round); ++g) {
        const auto [a, b] = cup.pairing(g);
        CHECK(a >= 0 && b >= 0 && playing.insert(a).second && playing.insert(b).second);
        if (round < 3) CHECK(a / 4 == b / 4);
      }
      ++matches;
      const int mine = static_cast<int>((k + static_cast<uint32_t>(round) * 5) % 4);
      if (k % 2) cup.finish(3, 0, 0, 0);
      else if (cup.knockout() && mine == 1) cup.finish(1, 1, k % 4 ? 5 : 3, 4);
      else cup.finish(mine, 1, 0, 0);
      // The same after saving and loading
      Settings again;
      again.load(set.save());
      CHECK(again.save() == set.save() && again.cup.running && again.cup.my_rival() == cup.my_rival());
    }
    CHECK(cup.champion() >= 0 && cup.my_game() < 0);
    if (k % 2) CHECK(cup.champion() == cup.me && matches == kCupRounds);
    else titles[0] += cup.champion() == cup.me, ++titles[1], through += matches > 3;
    int points = 0, difference = 0;
    for (int g = 0; g < kCupGroups; ++g) {
      CupRow rows[4];
      cup.table(g, rows);
      for (int i = 0; i < 4; ++i) {
        CHECK(rows[i].played == 3 && rows[i].won + rows[i].drawn + rows[i].lost == 3);
        CHECK(i == 0 || rows[i].points <= rows[i - 1].points);
        points += rows[i].points, difference += rows[i].scored - rows[i].conceded;
      }
    }
    CHECK(points >= 48 && points <= 72 && difference == 0);
    // Files that somebody changed: a cup that makes no sense is dropped.
    Settings bad;
    bad.load(set.save() + "cup_round 2\n");
    CHECK(!bad.cup.running);
    bad.load(set.save() + "cup_team3 " + std::to_string(cup.team[4]) + "\n");
    CHECK(!bad.cup.running);
    bad.load(set.save() + "cup_me 16\n");
    CHECK(!bad.cup.running);
  }
  std::printf("cups: %d of %d won, %d past the groups\n", titles[0], titles[1], through);

  // A match that may end level does.
  int level = 0;
  for (uint32_t k = 1; k <= 12; ++k) {
    Match m;
    m.cpu[0] = m.cpu[1] = true, m.ending = Ending::Draw;
    start_match(m, k * 31);
    const Input in[2];
    for (int i = 0; i < 60 * 60 * 10 && m.phase != Phase::FullTime; ++i) step(m, in);
    CHECK(m.phase == Phase::FullTime && m.half == 1 && m.kicks[0] == 0);
    CHECK((winner(m) < 0) == (m.score[0] == m.score[1]));
    level += winner(m) < 0;
  }
  CHECK(level > 0);

  // From the menu: choose, leave, go on, play one match.
  const Game::Held none = [](unsigned) { return false; };
  Game g(5, Settings{});
  const auto keys = [&](std::initializer_list<unsigned> codes) { for (const unsigned k : codes) g.key(k); };
  keys({key::kDown, key::kEnter});
  CHECK(g.screen() == Screen::Mine);
  keys({key::kX, key::kEnter});
  CHECK(g.screen() == Screen::Options && !g.settings().cup.running);
  keys({key::kUp, key::kEnter});
  CHECK(g.screen() == Screen::Cup && g.settings().cup.running && g.settings().cup.round == 0);
  keys({key::kEsc});
  CHECK(g.screen() == Screen::Title);
  keys({key::kEnter});
  CHECK(g.screen() == Screen::Cup);
  keys({key::kL, key::kEsc});  // not given up after all
  CHECK(g.screen() == Screen::Cup && g.settings().cup.running);
  keys({key::kEnter});
  CHECK(g.screen() == Screen::Ready);
  keys({key::kEsc});
  CHECK(g.screen() == Screen::Cup);
  keys({key::kEnter, key::kEnter});
  CHECK(g.screen() == Screen::Match && g.match().ending == Ending::Draw);
  keys({key::kEsc, key::kUp, key::kEnter});  // leaving does not count
  CHECK(g.screen() == Screen::Cup && g.settings().cup.round == 0);
  keys({key::kEnter, key::kEnter});
  for (int i = 0; i < 60 * 60 * 15 && g.screen() == Screen::Match; ++i) g.update(1.f / 60, none);
  CHECK(g.screen() == Screen::Result && g.settings().cup.round >= 1);
  const Cup& cup = g.settings().cup;
  for (int i = 0; i < 8; ++i)
    if (const auto [a, b] = cup.pairing(i); a == cup.me || b == cup.me) CHECK(cup.games[i].goals[a == cup.me ? 0 : 1] == g.match().score[0] && cup.games[i].goals[a == cup.me ? 1 : 0] == g.match().score[1]);
  for (int i = 0; i < 60; ++i) g.update(1.f / 60, none);
  keys({key::kEnter});
  CHECK(g.screen() == Screen::Cup);
  keys({key::kL, key::kL});
  CHECK(g.screen() == Screen::Mine && !g.settings().cup.running);
  keys({key::kEsc, key::kEnter, key::kEnter});
  CHECK(g.screen() == Screen::Theirs);  // a single match again
}

static void test_menus() {
  const Game::Held none = [](unsigned) { return false; };
  Game g(1, Settings{});
  CHECK(g.screen() == Screen::Title);
  g.key(key::kEnter);
  CHECK(g.screen() == Screen::Mine);
  // Through every team, on both screens; both teams are never the same.
  for (int pass = 0; pass < 2; ++pass) {
    for (int i = 0; i < 80; ++i) {
      g.key(i % 6 == 5 ? key::kC : key::kX);
      CHECK(g.settings().team != g.settings().rival);
      g.update(1.f / 60, none);
    }
    g.key(key::kEnter);
  }
  CHECK(g.screen() == Screen::Options);
  g.key(key::kDown), g.key(key::kRight);
  CHECK(g.settings().level == 1);
  g.key(key::kUp), g.key(key::kUp), g.key(key::kEnter);
  CHECK(g.screen() == Screen::Ready);
  // The opponent's setup: a formation, kept for that team only
  g.key(key::kDown), g.key(key::kDown), g.key(key::kEnter);
  CHECK(g.screen() == Screen::Tactics);
  g.key(key::kDown), g.key(key::kRight), g.key(key::kEsc);
  CHECK(g.screen() == Screen::Ready && g.settings().sheets.size() == 1 && g.settings().sheets.count(g.settings().rival));
  g.key(key::kUp), g.key(key::kUp), g.key(key::kEnter);
  CHECK(g.screen() == Screen::Match);
  CHECK(g.match().formation[1] == (kTeams[g.settings().rival].formation + 1) % kFormationCount);
  CHECK(!g.match().cpu[0] && g.match().cpu[1] && g.match().level[1] == Level::Normal);
  for (int i = 0; i < 200; ++i) g.update(1.f / 60, none);
  const float clock = g.match().clock;
  g.key(key::kEsc);
  CHECK(g.screen() == Screen::Pause);
  // Tactics from the pause: another formation, one change of players, and nobody comes back.
  g.key(key::kDown), g.key(key::kEnter);
  CHECK(g.screen() == Screen::Tactics);
  const int before = g.match().formation[0];
  g.key(key::kDown), g.key(key::kRight), g.key(key::kUp), g.key(key::kEnter);
  for (int i = 0; i < 9; ++i) g.key(key::kDown);
  g.key(key::kEnter);
  for (int i = 0; i < 2; ++i) g.key(key::kDown);
  g.key(key::kEnter);
  const std::string on = g.player_name(9);
  g.key(key::kEnter), g.key(key::kUp), g.key(key::kUp), g.key(key::kEnter);  // refused
  CHECK(g.player_name(9) == on);
  g.key(key::kEsc), g.key(key::kEsc);
  CHECK(g.screen() == Screen::Pause && g.match().formation[0] == (before + 1) % kFormationCount);
  for (int i = 0; i < 60; ++i) g.update(1.f / 60, none);
  CHECK(g.match().clock == clock);
  g.key(key::kEsc);
  CHECK(g.screen() == Screen::Match);
  // To the end, goals and replays included
  Bot bot;
  Input in;
  const Game::Held held = [&in](unsigned code) {
    return (code == key::kC && in.mx > 0) || (code == key::kZ && in.mx < 0) || (code == key::kF && in.my > 0) ||
           (code == key::kX && in.my < 0) || (code == key::kJ && in.pass) || (code == key::kK && in.shoot);
  };
  for (int i = 0; i < 60 * 60 * 15 && g.screen() == Screen::Match; ++i) {
    in = bot.play(g.match(), 0);
    g.update(1.f / 60, held);
  }
  CHECK(g.screen() == Screen::Result);
  g.key(key::kEnter);
  CHECK(g.screen() == Screen::Result);  // a key still pressed from the match does not start the next one
  for (int i = 0; i < 60; ++i) g.update(1.f / 60, none);
  g.key(key::kEsc);
  CHECK(g.screen() == Screen::Title);
  g.key(key::kUp), g.key(key::kEnter);
  CHECK(g.quit());
}

static void test_pads() {
  Axis none[Pad::kAxes];
  Pad pad;
  // Xbox: sticks -32768..32767, analogue triggers on Z and RZ.
  Axis xbox[Pad::kAxes];
  xbox[ABS_X] = xbox[ABS_Y] = {0, -32768, 32767}, xbox[ABS_Z] = xbox[ABS_RZ] = {0, 0, 1023}, xbox[ABS_HAT0X] = xbox[ABS_HAT0Y] = {0, -1, 1};
  pad.start(0x045e, 0, xbox);
  CHECK(pad.held() == 0 && pad.style() == Pad::Style::Letters);
  pad.event(EV_KEY, BTN_SOUTH, 1), pad.event(EV_ABS, ABS_RZ, 1000);
  CHECK(pad.held() == (Pad::South | Pad::R2));
  pad.event(EV_KEY, BTN_SOUTH, 0), pad.event(EV_ABS, ABS_RZ, 0);
  pad.event(EV_ABS, ABS_X, 5000);  // a worn stick
  CHECK(pad.held() == 0);
  pad.event(EV_ABS, ABS_X, 30000);
  CHECK(pad.held() == Pad::Right);
  pad.event(EV_ABS, ABS_Y, -30000);
  CHECK(pad.held() == (Pad::Right | Pad::Up));
  pad.event(EV_ABS, ABS_X, 0), pad.event(EV_ABS, ABS_Y, 0), pad.event(EV_ABS, ABS_HAT0Y, 1);
  CHECK(pad.held() == Pad::Down);
  // PlayStation: 0..255, and the right stick is not mistaken for shoulder buttons on others.
  Axis sticks[Pad::kAxes];
  for (int i : {ABS_X, ABS_Y, ABS_Z, ABS_RZ}) sticks[i] = {128, 0, 255};
  pad.start(0x054c, 0, sticks);
  CHECK(pad.held() == 0 && pad.style() == Pad::Style::Shapes);
  pad.event(EV_ABS, ABS_RZ, 255);
  CHECK(pad.held() == Pad::AimDown);
  pad.event(EV_ABS, ABS_RZ, 128);
  // The left button has different codes: Sony's go by the place, Xbox drivers by the letter.
  pad.event(EV_KEY, BTN_WEST, 1);
  CHECK(pad.held() == Pad::West);
  pad.event(EV_KEY, BTN_WEST, 0);
  pad.event(EV_KEY, BTN_TL, 1), pad.event(EV_KEY, BTN_TR, 1), pad.event(EV_KEY, BTN_TL, 0);
  CHECK(pad.held() == Pad::R1);
  pad.event(EV_KEY, BTN_TR, 0);
  CHECK(pad.held() == 0);
  // A simple USB controller with numbered buttons
  pad.start(0x0079, 0, none);
  pad.event(EV_KEY, BTN_THUMB2, 1), pad.event(EV_KEY, BTN_BASE4, 1);
  CHECK(pad.held() == (Pad::South | Pad::Start));
  // USB copy of a NES controller. The kernel says 0 until the first report, which is not a direction.
  Axis cross[Pad::kAxes];
  cross[ABS_X] = cross[ABS_Y] = {0, 0, 255};
  pad.start(0x081f, 0xe401, cross);
  CHECK(pad.held() == 0 && pad.style() == Pad::Style::Retro);
  pad.event(EV_KEY, BTN_BASE3, 1);
  CHECK(pad.held() == Pad::Select);
  pad.event(EV_KEY, BTN_BASE3, 0);
  const auto push = [&pad](int x, double now) { return pad.event(EV_ABS, ABS_X, x), pad.held(now); };
  CHECK(push(255, 1) == Pad::Right && push(127, 1.1) == 0);
  CHECK(push(255, 1.2) == (Pad::Right | Pad::Twice));  // twice: sprint until the direction is let go
  CHECK(push(255, 4) == (Pad::Right | Pad::Twice) && push(127, 4.1) == 0);
  CHECK(push(255, 5) == Pad::Right && push(127, 5.1) == 0 && push(0, 5.2) == Pad::Left);  // another direction
  Settings settings;
  Game game(3, settings);
  game.set_pad(&pad);
  game.key(key::kEast);  // A means yes in the menus
  CHECK(game.screen() == Screen::Mine);
  game.key(key::kSouth);
  CHECK(game.screen() == Screen::Title);
  // PlayStation 3 controller without its own driver
  pad.start(0x054c, 0x0268, sticks);
  pad.event(EV_KEY, BTN_JOYSTICK + 14, 1), pad.event(EV_KEY, BTN_JOYSTICK + 7, 1);
  CHECK(pad.held() == (Pad::South | Pad::Left));
}

// Two people on one device, each with a controller of his own; both controllers are of the same type.
static void test_two_players() {
  Game g(5, Settings{});
  Axis hat[Pad::kAxes];
  hat[ABS_HAT0X] = hat[ABS_HAT0Y] = {0, -1, 1}, hat[ABS_X] = hat[ABS_Y] = {0, -32768, 32767};
  Pad pads[2];
  std::vector<unsigned> down[2];
  bool there[2] = {true, true};
  int ids[2] = {1, 2};
  for (Pad& p : pads) p.start(0x045e, 0, hat);
  const auto run = [&](int steps) {
    for (int i = 0; i < steps; ++i) {
      for (int s = 0; s < 2; ++s) {
        const int at = g.seat(s) == ids[1];
        g.set_hand(s, g.seat(s) == 0 || (g.seat(s) == ids[at] && there[at]), &pads[at], [&down, at](unsigned c) { return std::count(down[at].begin(), down[at].end(), c) > 0; });
      }
      g.update(kDt, [](unsigned) { return false; });
    }
  };
  const auto press = [&](int who, unsigned code) { g.set_pad(&pads[who]), g.key(code, ids[who]), run(1); };
  for (int i = 0; i < 3; ++i) press(0, key::kDown);
  press(0, key::kSouth);
  CHECK(g.screen() == Screen::Join && g.seat(0) == -1);
  press(1, key::kDown);
  CHECK(g.seat(0) == -1);  // a direction is not enough
  press(1, key::kWest);
  CHECK(g.seat(0) == 2);
  press(1, key::kSouth);
  CHECK(g.screen() == Screen::Join && g.seat(1) == -1);  // the same one is not both players
  press(1, key::kEast);
  CHECK(g.screen() == Screen::Title && g.seat(0) == -1);  // the last one has left
  press(1, key::kSouth), press(1, key::kSouth), press(0, key::kEast);
  CHECK(g.seat(0) == 2 && g.seat(1) == 1);
  press(0, key::kSouth);
  CHECK(g.screen() == Screen::Mine);
  const int team = g.settings().team, rival = g.settings().rival;
  press(0, key::kDown), press(0, key::kSouth);
  CHECK(g.screen() == Screen::Mine && g.settings().team == team);  // that is for player 1
  press(1, key::kDown), press(1, key::kSouth);
  CHECK(g.screen() == Screen::Theirs && g.settings().team != team);
  press(1, key::kDown);
  CHECK(g.settings().rival == rival);
  press(0, key::kDown), press(0, key::kSouth);
  CHECK(g.screen() == Screen::Options && g.settings().rival != rival);
  press(0, key::kSouth), press(0, key::kSouth);
  CHECK(g.screen() == Screen::Match && !g.match().cpu[0] && !g.match().cpu[1]);
  // Everybody moves his own player
  pads[1].event(EV_ABS, ABS_X, -32000), pads[0].event(EV_ABS, ABS_Y, -32000);
  down[1] = {key::kSouth};
  run(3);
  CHECK(g.match().before[0].mx == -kStick && g.match().before[0].my == 0 && g.match().before[0].pass);
  CHECK(g.match().before[1].mx == 0 && g.match().before[1].my == kStick && !g.match().before[1].pass);
  down[1].clear(), down[0] = {key::kEast};
  run(3);
  CHECK(!g.match().before[0].shoot && g.match().before[1].shoot);
  down[0].clear();
  // Player 2's controller is unplugged: the match waits until one is there again
  there[0] = false;
  run(2);
  CHECK(g.screen() == Screen::Pause);
  press(1, key::kEast), run(2);
  CHECK(g.screen() == Screen::Pause);
  // The same one comes back: the match goes on by itself
  there[0] = false, run(2);
  there[0] = true, run(30);
  CHECK(g.screen() == Screen::Pause);
  run(40);
  CHECK(g.screen() == Screen::Match);
  there[0] = false, run(2);
  CHECK(g.screen() == Screen::Pause);
  ids[0] = 3, there[0] = true;
  press(0, key::kSouth);
  CHECK(g.screen() == Screen::Pause && g.seat(0) == 2 && g.seat(1) == 3);
  // The second setup in the pause is player 2's
  press(0, key::kDown), press(0, key::kDown), press(0, key::kSouth);
  CHECK(g.screen() == Screen::Tactics);
  const int before[2] = {g.match().formation[0], g.match().formation[1]};
  press(0, key::kDown), press(0, key::kRight), press(0, key::kEast);
  CHECK(g.match().formation[0] == before[0] && g.match().formation[1] != before[1]);
  press(1, key::kEast), run(2);
  CHECK(g.screen() == Screen::Match);
  // The goal is felt by the one who scored
  g.match().phase = Phase::Play;
  g.match().ball = Ball{};
  g.match().ball.x = g.match().dir[1] * (kHalfX - .2f), g.match().ball.y = 2.9f, g.match().ball.vx = g.match().dir[1] * 20.f, g.match().ball.last = kTeam + 4;
  for (int i = 0; i < 20 && g.match().phase == Phase::Play; ++i) run(1);
  CHECK(g.match().phase == Phase::Goal);
  const Rumble one = g.take_rumble(0), two = g.take_rumble(1);
  CHECK(one.ms == 0 && two.ms == 600 && two.from == 3);  // one at a time
  // A match against the computer afterwards is for one again
  press(1, key::kStart);
  g.key(key::kEsc);
  run(1);
  if (g.screen() == Screen::Match) press(1, key::kStart);
  CHECK(g.screen() == Screen::Pause);
  press(1, key::kUp), press(1, key::kSouth);
  CHECK(g.screen() == Screen::Title);
  for (int i = 0; i < 5; ++i) g.key(key::kEnter);
  CHECK(g.screen() == Screen::Match && !g.match().cpu[0] && g.match().cpu[1]);
}

static void test_buttons() {
  Buttons b = preset(0, 0);
  CHECK(buttons_for(b, 0, Action::Sprint) == "RB, RT" && buttons_for(b, 0, Action::Pass) == "A");
  assign(b, kTop, Action::Pass);  // the two change places
  CHECK(buttons_for(b, 0, Action::Pass) == "Y" && buttons_for(b, 0, Action::Through) == "A");
  CHECK(to_buttons(to_number(b)) == b);
  CHECK(button_for(preset(kRetroStyle, 0), kRetroStyle, Action::High) == "Select");

  // Through the menus: Settings, Controller, the second row (Pass), then the upper button
  Settings settings;
  Game game(3, settings);
  Axis hat[Pad::kAxes];
  hat[ABS_HAT0X] = hat[ABS_HAT0Y] = {0, -1, 1}, hat[ABS_X] = hat[ABS_Y] = {0, -32768, 32767};
  Pad pad;
  pad.start(0x045e, 0, hat);
  game.set_pad(&pad);
  for (const unsigned k : {key::kDown, key::kDown, key::kDown, key::kDown, key::kDown, key::kDown, key::kSouth, key::kUp, key::kSouth}) game.key(k);
  CHECK(game.screen() == Screen::Buttons);
  for (const unsigned k : {key::kDown, key::kSouth, key::kNorth}) game.key(k);
  CHECK(game.settings().preset[0] == kOwn && game.settings().buttons(0) == b);
  Settings again;
  again.load(game.settings().save());
  CHECK(again.buttons(0) == b && again.buttons(1) == preset(1, 0));
  for (const unsigned k : {key::kEast, key::kEast}) game.key(k);
  CHECK(game.screen() == Screen::Title);

  // In the match: the chosen buttons, and the stick in every direction
  for (const unsigned k : {key::kDown, key::kDown, key::kSouth, key::kSouth, key::kSouth, key::kUp, key::kSouth, key::kSouth}) game.key(k);
  CHECK(game.screen() == Screen::Match);
  pad.event(EV_ABS, ABS_X, 30000), pad.event(EV_ABS, ABS_Y, -8000);
  game.set_pad(&pad);
  const auto input = [&game](unsigned key) {
    for (int i = 0; i < 3; ++i) game.update(kDt, [key](unsigned c) { return c == key; });
    return game.match().before[0];
  };
  CHECK(input(key::kNorth).pass && !input(key::kNorth).through && input(key::kSouth).through && input(key::kL1).change && input(key::kL2).close);
  CHECK(input(key::kAimUp).ay == 1 && input(key::kJ).pass);
  CHECK(input(0).mx == kStick && input(0).my > 0 && input(0).my < kStick / 2);
}

// Moves that only controllers have
static void test_moves() {
  int chips = 0, arrived = 0;
  float won = 0;
  for (unsigned n = 0; n < 40; ++n) {
    Match m;
    m.cpu[0] = false;
    start_match(m, n + 1);
    m.phase = Phase::Play;
    for (int i = 0; i < kPlayers; ++i)
      if (i != 5 && i != kTeam) m.pl[i].p = {-15.f + static_cast<float>(i % 6), static_cast<float>(i - 11) * 2};
    m.pl[kTeam].p = {36, 0};  // the goalkeeper has come out
    m.pl[5].p = {27, 0};
    m.ball.owner = m.ball.last = m.sel[0] = 5;
    m.ball.x = 27.5f, m.ball.y = 0;
    kick_chip(m, 5, 0, 1);
    const Input none[2] = {};
    for (int i = 0; i < 90 && m.phase == Phase::Play; ++i) step(m, none);
    chips += m.phase == Phase::Goal;

    start_match(m, n + 1);
    m.phase = Phase::Play;
    for (int i = kTeam; i < kPlayers; ++i) m.pl[i].p.x = -10;  // nobody in the way
    for (int i = 5; i < kTeam; ++i) m.pl[i].p.x = -20;
    m.offside = false;
    m.ball.owner = m.ball.last = m.sel[0] = 3;
    m.pl[3].p = {-6, 0}, m.pl[4].p = {2, 3};
    m.ball.x = -5.5f, m.ball.y = 0;
    kick_through(m, 3, 4, .5f);
    for (int i = 0; i < 150 && m.ball.owner < 0; ++i) step(m, none);
    if (m.ball.owner == 4) ++arrived, won += m.pl[4].p.x - 2;
  }
  std::printf("chips over the goalkeeper: %d of 40; through balls: %d of 40, %.1f m gained\n", chips, arrived, won / static_cast<float>(std::max(1, arrived)));
  CHECK(chips >= 14 && arrived >= 34 && won / static_cast<float>(std::max(1, arrived)) > 3);
}

// A tap on sprint keeps running until the player stops; a longer press ends with the key.
// The receiver comes for a pass, whatever direction is still held.
static void test_receiving() {
  int arrived[3] = {}, passes[3] = {};
  for (int l = 0; l < 3; ++l)
    for (uint32_t k = 1; k <= 25; ++k) {
      Match m;
      m.cpu[0] = false, m.cpu[1] = true, m.level[1] = static_cast<Level>(l);
      start_match(m, k * 77);
      Bot bot;
      Input in[2];
      bool coming = false;
      for (int i = 0; i < 60 * 60 * 3 && m.phase != Phase::FullTime; ++i) {
        in[0] = bot.play(m, 0);
        if (coming) in[0].mx = static_cast<int8_t>(m.dir[0] * kStick), in[0].my = 0;
        const int before = m.passes[0];
        step(m, in);
        if (m.phase != Phase::Play) coming = false;
        else if (m.passes[0] != before) coming = true, ++passes[l];
        else if (coming && m.ball.owner >= 0) coming = false, arrived[l] += side_of(m.ball.owner) == 0;
      }
    }
  std::printf("passes that arrive: %d%%, %d%%, %d%%\n", arrived[0] * 100 / passes[0], arrived[1] * 100 / passes[1], arrived[2] * 100 / passes[2]);
  CHECK(arrived[0] * 100 > passes[0] * 82 && arrived[1] * 100 > passes[1] * 65 && arrived[2] * 100 > passes[2] * 55);

  // Holding the pass key without the ball closes the opponent down, without a direction.
  int won = 0;
  for (uint32_t k = 1; k <= 20; ++k) {
    Match m;
    m.cpu[0] = false, m.cpu[1] = true, m.level[1] = Level::Easy;
    start_match(m, k * 13);
    m.phase = Phase::Play;
    m.pl[20].p = {4, 2}, m.ball.owner = m.ball.last = 20, m.ball.x = 3.5f, m.ball.y = 2;
    m.sel[0] = 1;  // far away: the closest one takes over
    Input in[2];
    in[0].pass = true;
    float close = 99;
    for (int i = 0; i < 300 && m.phase == Phase::Play && m.ball.owner == 20; ++i) step(m, in), close = std::min(close, len(m.pl[m.sel[0]].p - ball2(m)));
    won += close < 1.5f;
  }
  std::printf("closing down: %d of 20\n", won);
  CHECK(won >= 14);
}

static void test_sprint() {
  Settings settings;
  Game game(3, settings);
  for (const unsigned k : {key::kEnter, key::kEnter, key::kEnter, key::kUp, key::kEnter, key::kEnter}) game.key(k);
  CHECK(game.screen() == Screen::Match);
  std::vector<unsigned> down;
  const auto run = [&](int steps) {
    for (int i = 0; i < steps; ++i)
      game.update(kDt, [&down](unsigned c) { return std::find(down.begin(), down.end(), c) != down.end(); });
    return game.match().before[0].sprint;
  };
  down = {key::kC};
  CHECK(!run(5));
  down = {key::kC, key::kL};
  CHECK(run(5));
  down = {key::kC};
  CHECK(run(20));
  down = {};
  CHECK(!run(5));
  down = {key::kRight, key::kR1};
  CHECK(run(30));
  down = {key::kRight};
  CHECK(!run(5));
}

// Pictures at any pace show even movement: neither the match's own steps nor late pictures may be seen.
static void test_smooth() {
  Match a, b;
  a.pl[3].p = {1, 2}, b.pl[3].p = {1.1f, 2}, a.pl[3].face = 3.1f, b.pl[3].face = -3.1f;
  b.pl[4].p = {20, 0};  // put somewhere else
  const Match half = between(a, b, .5f);
  CHECK(std::fabs(half.pl[3].p.x - 1.05f) < 1e-4f && std::fabs(std::cos(half.pl[3].face) + 1) < 1e-3f);
  CHECK(half.pl[4].p.x == 20);

  // The ball rolls freely while the pictures come 55 times a second, a little early or late.
  for (const double rate : {60., 55., 47.}) {
    Game game(5, Settings{});
    Pace pace;
    double t = 10, at = pace.next(t, 1 / rate), before = 0;
    std::vector<double> changes;
    unsigned noise = 1;
    for (int i = 0; i < 1500; ++i) {
      noise = noise * 1664525u + 1013904223u;
      t = 10 + (i + 1) / rate + (static_cast<double>(noise >> 24) / 255 - .5) * .003;
      const double next = pace.next(t, 1 / rate), dt = next - at;
      at = next;
      const Ball was = game.shown().ball;
      game.update(static_cast<float>(dt), [](unsigned) { return false; });
      const Ball& now = game.shown().ball;
      const double speed = std::hypot(now.x - was.x, now.y - was.y) * rate;  // as the eye sees it
      if (now.owner < 0 && was.owner < 0 && now.loose > .1f && was.loose > .1f && now.loose > was.loose && before > 6 && game.match().phase == Phase::Play)
        changes.push_back(std::fabs(speed / before - 1));
      before = speed;
    }
    std::sort(changes.begin(), changes.end());
    CHECK(changes.size() > 100 && changes[changes.size() * 97 / 100] < .08);  // the rest are bounces and touches
  }
}

static void test_sounds() {
  for (int i = 0; i < static_cast<int>(Sfx::kCount); ++i) {
    float peak = 0;
    for (float s : audio::make(static_cast<Sfx>(i))) peak = std::max(peak, std::fabs(s));
    CHECK(peak > .1f && peak < 1.5f);
  }
  const auto crowd = audio::make_crowd();
  CHECK(std::fabs(crowd.front() - crowd.back()) < .1f);
}

int main() {
  test_angles();
  test_teams();
  test_goal();
  test_offside();
  test_out_of_play();
  test_matches();
  test_keys();
  test_hold();
  test_acts();
  test_same_again();
  test_shootout();
  test_running();
  test_turning();
  test_plans();
  test_rules();
  test_settings();
  test_cup();
  test_menus();
  test_two_players();
  test_sounds();
  test_smooth();
  test_pads();
  test_buttons();
  test_moves();
  test_receiving();
  test_sprint();
  std::printf(g_failed ? "%d checks failed\n" : "all checks passed\n", g_failed);
  return g_failed != 0;
}
