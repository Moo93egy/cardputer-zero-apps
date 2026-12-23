// Checks of the rules, the teams and the way through the menus. Needs no 3D chip.
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

#include "angles.h"
#include "audio.h"
#include "bot.h"
#include "device.h"
#include "game.h"
#include "sim.h"
#include "teams.h"

using namespace zk;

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
  return std::fabs(m.ball.x) < 40 && std::fabs(m.ball.y) < 40 && m.ball.z > 0 && m.ball.z < 40;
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
  std::set<std::string> codes, names, players;
  for (int i = 0; i < kTeamCount; ++i) {
    const Team& t = kTeams[i];
    CHECK(t.group == i / kTeamsPerGroup);
    CHECK(std::strlen(t.code) == 3);
    CHECK(codes.insert(t.code).second);
    CHECK(names.insert(t.name).second);
    for (const Team& other : kTeams) CHECK(!clash(t.home, other.home) || !clash(t.home, other.away));
    for (int v : {int(t.speed), int(t.shot), int(t.defence)}) CHECK(v >= 1 && v <= 5);
    for (const char* p : t.players) {
      CHECK(players.insert(p).second);
      for (const char* c = p; *c; ++c) CHECK(*c >= 32 && *c < 127);  // the font has no other letters
    }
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
  m.ball.x = m.dir[0] * (kHalfX - .3f), m.ball.y = 2.2f, m.ball.z = 1, m.ball.vx = m.dir[0] * 20.f;
  m.ball.last = 4;
  for (int i = 0; i < 20 && m.phase == Phase::Play; ++i) step(m, std::array<Input, 2>{}.data());
  CHECK(m.phase == Phase::Goal);
  CHECK(m.score[0] == 1 && m.score[1] == 0);
  CHECK(m.scorer == 4);
  CHECK(m.events & kEvGoal);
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
    if (sideline) m.ball.x = 3, m.ball.y = kHalfY - .1f, m.ball.vy = 12;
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
    m.stats[0] = stats_of(kTeams[seed * 5]);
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
static void test_same_again() {
  Match a, b;
  start_match(a, 11), start_match(b, 11);
  Bot bot;
  for (int i = 0; i < 60 * 90; ++i) {
    const Input in[2] = {bot.play(a, 0), {}};
    step(a, in), step(b, in);
  }
  CHECK(a.rng == b.rng && a.ball.x == b.ball.x && a.ball.y == b.ball.y && a.pl[7].p.x == b.pl[7].p.x);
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

static void test_settings() {
  Settings a;
  a.team = 34, a.rival = 0, a.level = 2, a.weather = 1, a.sound = false;
  Settings b;
  b.load(a.save());
  CHECK(b.team == 34 && b.rival == 0 && b.level == 2 && b.weather == 1 && !b.sound);
  b.load("team 99 rival -4 nonsense 3 level x");
  CHECK(b.team == 34 && b.rival == 0 && b.level == 2);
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
  g.key(key::kRight);
  CHECK(g.settings().level == 1);
  g.key(key::kEnter);
  CHECK(g.screen() == Screen::Match);
  CHECK(!g.match().cpu[0] && g.match().cpu[1] && g.match().level[1] == Level::Normal);
  for (int i = 0; i < 200; ++i) g.update(1.f / 60, none);
  const float clock = g.match().clock;
  g.key(key::kEsc);
  CHECK(g.screen() == Screen::Pause);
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
  test_out_of_play();
  test_matches();
  test_same_again();
  test_shootout();
  test_settings();
  test_menus();
  test_sounds();
  std::printf(g_failed ? "%d checks failed\n" : "all checks passed\n", g_failed);
  return g_failed != 0;
}
