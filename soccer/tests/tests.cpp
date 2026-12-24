// Checks of the rules, the teams and the way through the menus. Needs no 3D chip.
#include <linux/input.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <set>
#include <string>

#include "angles.h"
#include "audio.h"
#include "bot.h"
#include "device.h"
#include "buttons.h"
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
      in[0].mx = kStick, in[0].my = 0, in[0].high = true;
      step(m, in), in[0].high = false, step(m, in);  // the direction stays pressed
      for (int i = 0; i < 150 && m.phase == Phase::Play && m.ball.owner < 0; ++i) step(m, in);
      arrived[level] += m.ball.owner >= 0 && side_of(m.ball.owner) == 0;
    }
  std::printf("high balls between three opponents: %d and %d of 40\n", arrived[0], arrived[1]);
  CHECK(arrived[0] >= 28 && arrived[1] >= 16);
  in[0] = {};

  set_up(m);
  m.pl[4].p = {-7, 9}, m.pl[5].p = {2, 9};  // a triangle: first across, then forward without stopping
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
    for (int i = kTeam; i < kPlayers; ++i) m.pl[i].p = {-15, 8};
    m.pl[2].p = {12, 0}, m.ball.x = 12.5f, m.pl[6].p = {21, keeper};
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
    m.cpu[0] = m.cpu[1] = m.draws = true;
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
  keys({key::kDown, key::kEnter});
  CHECK(g.screen() == Screen::Cup && g.settings().cup.running && g.settings().cup.round == 0);
  keys({key::kEsc});
  CHECK(g.screen() == Screen::Title);
  keys({key::kEnter});
  CHECK(g.screen() == Screen::Cup);
  keys({key::kL, key::kEsc});  // not given up after all
  CHECK(g.screen() == Screen::Cup && g.settings().cup.running);
  keys({key::kEnter});
  CHECK(g.screen() == Screen::Match && g.match().draws);
  keys({key::kEsc, key::kUp, key::kEnter});  // leaving does not count
  CHECK(g.screen() == Screen::Cup && g.settings().cup.round == 0);
  keys({key::kEnter});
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
  for (const unsigned k : {key::kDown, key::kDown, key::kDown, key::kDown, key::kDown, key::kSouth, key::kDown, key::kDown, key::kDown, key::kSouth}) game.key(k);
  CHECK(game.screen() == Screen::Buttons);
  for (const unsigned k : {key::kDown, key::kSouth, key::kNorth}) game.key(k);
  CHECK(game.settings().preset[0] == kOwn && game.settings().buttons(0) == b);
  Settings again;
  again.load(game.settings().save());
  CHECK(again.buttons(0) == b && again.buttons(1) == preset(1, 0));
  for (const unsigned k : {key::kEast, key::kEast}) game.key(k);
  CHECK(game.screen() == Screen::Title);

  // In the match: the chosen buttons, and the stick in every direction
  for (const unsigned k : {key::kUp, key::kUp, key::kUp, key::kUp, key::kUp, key::kSouth, key::kSouth, key::kSouth, key::kSouth}) game.key(k);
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
      if (i != 5 && i != 6) m.pl[i].p = {-15.f + static_cast<float>(i % 6), static_cast<float>(i - 6) * 2};
    m.pl[6].p = {18, 0};  // the goalkeeper has come out
    m.pl[5].p = {12, 0};
    m.ball.owner = m.ball.last = m.sel[0] = 5;
    m.ball.x = 12.5f, m.ball.y = 0;
    kick_chip(m, 5, 0, 1);
    const Input none[2] = {};
    for (int i = 0; i < 90 && m.phase == Phase::Play; ++i) step(m, none);
    chips += m.phase == Phase::Goal;

    start_match(m, n + 1);
    m.phase = Phase::Play;
    for (int i = kTeam; i < kPlayers; ++i) m.pl[i].p.x = -10;  // nobody in the way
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
    m.pl[10].p = {4, 2}, m.ball.owner = m.ball.last = 10, m.ball.x = 3.5f, m.ball.y = 2;
    m.sel[0] = 1;  // far away: the closest one takes over
    Input in[2];
    in[0].pass = true;
    float close = 99;
    for (int i = 0; i < 300 && m.phase == Phase::Play && m.ball.owner == 10; ++i) step(m, in), close = std::min(close, len(m.pl[m.sel[0]].p - ball2(m)));
    won += close < 1.5f;
  }
  std::printf("closing down: %d of 20\n", won);
  CHECK(won >= 14);
}

// Two players with two controllers of the same kind on one device
static void test_duo() {
  Settings settings;
  Game game(3, settings);
  Axis axes[Pad::kAxes];
  axes[ABS_X] = axes[ABS_Y] = {127, 0, 255};
  Pad pads[2];
  for (Pad& p : pads) p.start(0x081f, 0xe401, axes);
  std::vector<Controller> all{{1, &pads[0]}, {2, &pads[1]}};
  std::set<std::pair<unsigned, int>> down;
  const auto press = [&](unsigned code, int source) {
    game.set_pad(source > 0 ? &pads[0] : nullptr), game.set_controllers(all);
    game.key(code, source);
  };
  const auto run = [&](int steps) {
    while (steps-- > 0) {
      game.set_controllers(all);
      game.update(kDt, [](unsigned) { return false; }, [&down](unsigned c, int source) { return down.count({c, source}) != 0; });
    }
  };
  for (const unsigned k : {key::kDown, key::kDown, key::kEnter}) press(k, kKeyboards);
  CHECK(game.screen() == Screen::Join);
  press(key::kEast, 2);
  press(key::kEast, 2);  // alone nothing goes on
  CHECK(game.screen() == Screen::Join);
  press(key::kStart, 1);
  press(key::kLeft, 1);  // change places: 1 is the first player now
  press(key::kEast, 2);
  CHECK(game.screen() == Screen::Mine);
  const int before = game.settings().team;
  press(key::kDown, 2), press(key::kEast, 2);  // not theirs to choose
  CHECK(game.screen() == Screen::Mine && game.settings().team == before);
  press(key::kDown, 1), press(key::kEast, 1);
  CHECK(game.screen() == Screen::Theirs && game.settings().team != before);
  press(key::kEast, 1);
  CHECK(game.screen() == Screen::Theirs);
  press(key::kEast, 2);
  CHECK(game.screen() == Screen::Options);
  press(key::kDown, 1), press(key::kEast, 2);
  CHECK(game.screen() == Screen::Match && !game.match().cpu[0] && !game.match().cpu[1]);

  down = {{key::kRight, 1}, {key::kSouth, 1}, {key::kUp, 2}, {key::kWest, 2}};
  run(3);
  const Input &a = game.match().before[0], &b = game.match().before[1];
  const Buttons layout = preset(kRetroStyle, 0);
  CHECK(layout[kBottom] == Action::Pass && layout[kLeft] == Action::High);
  CHECK(a.mx == kStick && a.my == 0 && a.pass && !a.high);
  CHECK(b.mx == 0 && b.my == kStick && b.high && !b.pass);
  down = {{key::kRight, kKeyboards}};  // the keyboard does not play
  run(3);
  CHECK(a.mx == 0 && b.mx == 0);

  // The second controller is unplugged, then connected again under a new number
  all.pop_back();
  run(1);
  CHECK(game.screen() == Screen::Join);
  const float still = game.match().timer + game.match().clock;
  run(30);
  CHECK(game.match().timer + game.match().clock == still);
  all.push_back({3, &pads[1]});
  press(key::kEast, 3);
  CHECK(game.screen() == Screen::Pause);
  press(key::kEast, 1);
  down = {{key::kLeft, 3}};
  run(3);
  CHECK(game.screen() == Screen::Match && b.mx == -kStick && a.mx == 0);
  // The keyboard can take a place as well
  all.erase(all.begin());
  run(1);
  press(key::kEnter, kKeyboards);
  press(key::kEsc, kKeyboards);
  down = {{key::kC, kKeyboards}};
  run(3);
  CHECK(game.screen() == Screen::Match && a.mx == kStick && b.mx == 0);
  // Back to playing alone
  for (const unsigned k : {key::kEsc, key::kUp, key::kEnter, key::kEnter, key::kEnter, key::kEnter, key::kEnter}) press(k, kKeyboards);
  CHECK(game.screen() == Screen::Match && !game.match().cpu[0] && game.match().cpu[1]);
}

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
  down = {key::kRight, key::kR1};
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
  test_hold();
  test_acts();
  test_same_again();
  test_shootout();
  test_settings();
  test_cup();
  test_menus();
  test_sounds();
  test_pads();
  test_buttons();
  test_moves();
  test_receiving();
  test_sprint();
  test_duo();
  std::printf(g_failed ? "%d checks failed\n" : "all checks passed\n", g_failed);
  return g_failed != 0;
}
