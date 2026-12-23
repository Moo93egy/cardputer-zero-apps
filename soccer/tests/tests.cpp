// Checks of the rules, the teams and the way through the menus. Needs no 3D chip.
#include <linux/input.h>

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
// The four keys: a long ball over everybody, a pass asked for before the ball arrives, a shot past the goalkeeper.
static void test_keys() {
  const auto set_up = [](Match& m) {
    m = Match{};
    m.cpu[0] = false, m.cpu[1] = true;
    start_match(m, 5);
    m.phase = Phase::Play;
    for (int i = 0; i < kPlayers; ++i) m.pl[i].p = {i < kTeam ? -18.f : 18.f, static_cast<float>(i % kTeam) * 2 - 5}, m.pl[i].v = {};
    m.pl[2].p = {-8, 0}, m.pl[4].p = {5, 0};
    for (int i : {8, 9, 10}) m.pl[i].p = {-3 + 2.f * static_cast<float>(i - 8), 0};
    m.sel[0] = 2, m.ball.owner = m.ball.last = 2, m.ball.x = -7.5f, m.ball.y = 0;
  };
  Match m;
  set_up(m);
  Input in[2];
  in[0].mx = 1, in[0].high = true;
  float top = 0;
  step(m, in), in[0] = {};
  CHECK(m.sel[0] == 4 && m.ball.owner < 0);
  for (int i = 0; i < 150 && m.ball.owner < 0; ++i) step(m, in), top = std::max(top, m.ball.z);
  CHECK(top > 1.8f);
  CHECK(m.ball.owner == 4);

  set_up(m);
  m.pl[4].p = {-7, 9}, m.pl[5].p = {2, 9};  // a triangle: first across, then forward without stopping
  in[0].my = 1, in[0].pass = true;
  step(m, in), in[0] = {};
  CHECK(m.sel[0] == 4);
  for (int i = 0; i < 12; ++i) step(m, in);
  CHECK(m.ball.owner < 0);
  in[0].mx = 1, in[0].pass = true;
  step(m, in), in[0].pass = false;
  CHECK(m.sel[0] == 4);  // still the same player
  bool on = false;
  for (int i = 0; i < 90 && !on; ++i) step(m, in), on = m.ball.last == 4 && m.ball.owner < 0;
  CHECK(on && m.sel[0] == 5);

  for (float keeper : {-1.f, 1.f}) {  // no direction pressed: away from the goalkeeper
    set_up(m);
    for (int i = kTeam; i < kPlayers; ++i) m.pl[i].p = {-15, 8};
    m.pl[2].p = {12, 0}, m.ball.x = 12.5f, m.pl[6].p = {21, keeper};
    in[0] = {}, in[0].shoot = true;
    for (int i = 0; i < 12; ++i) step(m, in);
    in[0] = {};
    step(m, in);
    CHECK(m.ball.shot && m.ball.vy * keeper < 0);
  }
}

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

static void test_pads() {
  Axis none[Pad::kAxes];
  Pad pad;
  // Xbox: sticks -32768..32767, analogue triggers on Z and RZ.
  Axis xbox[Pad::kAxes];
  xbox[ABS_X] = xbox[ABS_Y] = {0, -32768, 32767}, xbox[ABS_Z] = xbox[ABS_RZ] = {0, 0, 1023}, xbox[ABS_HAT0X] = xbox[ABS_HAT0Y] = {0, -1, 1};
  pad.start(0x045e, 0, xbox);
  CHECK(pad.held() == 0 && pad.style() == Pad::Style::Letters);
  pad.event(EV_KEY, BTN_SOUTH, 1), pad.event(EV_ABS, ABS_RZ, 1000);
  CHECK(pad.held() == (Pad::South | Pad::Shoulder));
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
  CHECK(pad.held() == 0);
  // Two shoulder buttons with one meaning
  pad.event(EV_KEY, BTN_TL, 1), pad.event(EV_KEY, BTN_TR, 1), pad.event(EV_KEY, BTN_TL, 0);
  CHECK(pad.held() == Pad::Shoulder);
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
  CHECK(pad.held() == Pad::West);
  pad.event(EV_KEY, BTN_BASE3, 0);
  const auto push = [&pad](int x, double now) { return pad.event(EV_ABS, ABS_X, x), pad.held(now); };
  CHECK(push(255, 1) == Pad::Right && push(127, 1.1) == 0);
  CHECK(push(255, 1.2) == (Pad::Right | Pad::Shoulder));  // twice: sprint until the direction is let go
  CHECK(push(255, 4) == (Pad::Right | Pad::Shoulder) && push(127, 4.1) == 0);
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

// A tap on sprint keeps running until the player stops; a longer press ends with the key.
static void test_sprint() {
  Settings settings;
  Game game(3, settings);
  for (int i = 0; i < 4; ++i) game.key(key::kEnter);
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
  down = {key::kRight, key::kShoulder};
  CHECK(run(30));
  down = {key::kRight};
  CHECK(!run(5));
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
  test_keys();
  test_same_again();
  test_shootout();
  test_settings();
  test_menus();
  test_sounds();
  test_pads();
  test_sprint();
  std::printf(g_failed ? "%d checks failed\n" : "all checks passed\n", g_failed);
  return g_failed != 0;
}
