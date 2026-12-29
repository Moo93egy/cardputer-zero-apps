// Two copies of the game over a pretend network that delays, loses, doubles and reorders datagrams.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "bot.h"
#include "device.h"
#include "game.h"
#include "link.h"

using namespace ze;

static int g_failed = 0;
#define CHECK(x)                                          \
  do {                                                    \
    if (!(x)) {                                           \
      std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); \
      ++g_failed;                                         \
    }                                                     \
  } while (0)

struct Air {
  struct Flying {
    double at;
    uint32_t from, to;
    std::vector<uint8_t> data;
  };
  double now = 1, delay = .004, jitter = 0;
  float loss = 0;
  uint32_t rng = 5;
  std::vector<Flying> flying;
  std::vector<uint32_t> places;
  float random() {
    rng ^= rng << 13, rng ^= rng >> 17, rng ^= rng << 5;
    return static_cast<float>(rng % 100000) / 100000;
  }
  void send(uint32_t from, uint32_t to, const void* data, size_t len) {
    if (random() < loss) return;
    const auto* p = static_cast<const uint8_t*>(data);
    for (int copies = random() < loss / 4 ? 2 : 1; copies--;) flying.push_back({now + delay + jitter * random(), from, to, {p, p + len}});
  }
};

struct Port : Transport {
  Air& air;
  uint32_t ip;
  bool is_open = false;
  Port(Air& a, uint32_t i) : air(a), ip(i) { air.places.push_back(i); }
  bool open(std::string&) override { return is_open = true; }
  void close() override { is_open = false; }
  void send(const Peer& to, const void* d, size_t n) override { if (is_open) air.send(ip, to.ip, d, n); }
  void broadcast(const void* d, size_t n) override {
    for (uint32_t p : air.places) if (is_open) air.send(ip, p, d, n);  // one's own too, like the real one
  }
  int receive(Peer& from, void* d, size_t cap) override {
    if (!is_open) return -1;
    for (size_t i = 0; i < air.flying.size(); ++i) {
      Air::Flying& f = air.flying[i];
      if (f.to != ip || f.at > air.now) continue;
      const size_t n = std::min(cap, f.data.size());
      if (n) std::memcpy(d, f.data.data(), n);
      from = {f.from, kPort};
      air.flying.erase(air.flying.begin() + static_cast<long>(i));
      return static_cast<int>(n);
    }
    return -1;
  }
};

struct Pair {
  Air air;
  Port pa{air, 1}, pb{air, 2};
  Link a{pa, "Zero-A", "1", 11}, b{pb, "Zero-B", "1", 22};
  void run(double seconds, const std::function<void()>& each = {}) {
    for (const double end = air.now + seconds; air.now < end; air.now += 1. / 60) {
      a.update(air.now), b.update(air.now);
      if (each) each();
    }
  }
  void meet() {
    std::string e;
    CHECK(a.host(e) && b.browse(e));
    run(4, [&] { if (b.state() == Link::State::Browsing && !b.found().empty()) b.join(0); });
    CHECK(a.state() == Link::State::Room && b.state() == Link::State::Room);
  }
  void begin() {
    Sheet theirs = best_sheet(kTeams[13]);
    theirs.formation = 9, theirs.push = 1, theirs.ahead[3] = 2;
    a.choose(2, best_sheet(kTeams[2]), true), b.choose(13, theirs, true), a.set_weather(1);
    bool ba = false, bb = false;
    run(3, [&] { ba = ba || a.begins(), bb = bb || b.begins(); });
    CHECK(ba && bb);
    CHECK(a.team(0) == 2 && a.team(1) == 13 && b.team(0) == 2 && b.team(1) == 13 && b.weather() == 1 && a.seed() == b.seed());
    CHECK(a.sheet(1).formation == 9 && b.sheet(1).ahead[3] == 2 && b.game().now().formation[1] == 9 && b.game().now().push[1] == 1);
  }
};

struct Seen {
  int final_steps = 0, stalls = 0, most_back = 0;
  std::map<int, uint32_t> prints;
  bool over = false;
  int goals = 0;
};

// A whole match on both sides at once. b's clock runs `skew` faster.
static void play(Pair& p, Seen out[2], double limit, float skew = 0, const std::function<void(double)>& weather = {}) {
  Bot bots[2];
  Link* link[2] = {&p.a, &p.b};
  double due[2] = {0, 0};
  const double begin = p.air.now;
  while (p.air.now - begin < limit && !(out[0].over && out[1].over)) {
    p.air.now += 1. / 240;
    if (weather) weather(p.air.now - begin);
    for (int s = 0; s < 2; ++s) {
      if (p.air.now < due[s]) continue;
      due[s] = std::max(due[s], p.air.now - .1) + 1. / 60 / (1 + (s ? skew : 0));
      Link& l = *link[s];
      l.update(p.air.now);
      if (l.state() != Link::State::Playing) continue;
      Rollback& g = l.game();
      if (g.should_wait()) continue;
      Input in = bots[s].play(g.now(), s);
      in.order = static_cast<uint8_t>(g.frame() / 90 % 4 ? 0 : 1 + (g.frame() / 360 + static_cast<uint32_t>(s)) % 6);  // strategies now and then
      if (s == 0) {  // a controller: slanted directions and its own moves, now and then
        const uint32_t n = g.frame() / 20;
        in.mx = static_cast<int8_t>(in.mx * 5 / 7);
        in.through = n % 11 == 3, in.change = n % 13 == 5, in.close = n % 7 == 2;
        in.ax = static_cast<int8_t>(n % 17 == 4), in.ay = static_cast<int8_t>(n % 19 == 6 ? -1 : 0);
      }
      if (!g.step(in)) ++out[s].stalls;
      while (const Match* m = g.next_final()) {
        out[s].prints[++out[s].final_steps] = fingerprint(*m);
        out[s].goals = m->score[0] + m->score[1];
        if (m->phase == Phase::FullTime && m->timer > 2) out[s].over = true;
      }
      out[s].most_back = std::max(out[s].most_back, static_cast<int>(g.frame()) - out[s].final_steps);
    }
  }
}

static void check_match(const char* name, double delay, double jitter, float loss, float skew) {
  Pair p;
  p.meet();
  p.air.delay = delay, p.air.jitter = jitter, p.air.loss = loss;
  p.begin();
  Seen seen[2];
  play(p, seen, 60 * 15, skew);
  CHECK(seen[0].over && seen[1].over);
  int same = 0, other = 0;
  for (const auto& [f, h] : seen[0].prints)
    if (const auto it = seen[1].prints.find(f); it != seen[1].prints.end()) ++(it->second == h ? same : other);
  CHECK(other == 0 && same > 60 * 60 * 3);
  CHECK(!p.a.game().apart() && !p.b.game().apart());
  std::printf("%-26s %6d steps equal, %d goals, waited %d and %d steps, at most %d steps guessed\n", name, same, seen[0].goals, seen[0].stalls,
              seen[1].stalls, std::max(seen[0].most_back, seen[1].most_back));
  // Again, with the same opponent
  p.air.loss = 0;
  p.a.back_to_room(), p.b.back_to_room();
  p.begin();
}

static void test_leaving() {
  {
    Pair p;
    p.meet(), p.begin();
    p.b.leave();
    p.run(.5);
    CHECK(p.a.state() == Link::State::Off && p.a.take_problem() == "Zero-B has left.");
    CHECK(p.a.take_problem().empty());
  }
  {  // out of reach for a moment, then for good
    Pair p;
    p.meet(), p.begin();
    Seen seen[2];
    play(p, seen, 14, 0, [&](double t) { p.air.loss = t > 4 && t < 7 ? 1.f : 0.f; });
    CHECK(p.a.state() == Link::State::Playing && p.b.state() == Link::State::Playing);
    CHECK(seen[0].stalls > 100 && seen[0].final_steps > 60 * 9);
    p.air.loss = 1;
    p.run(2);
    CHECK(p.a.waiting_for_them());
    p.run(8);
    CHECK(p.a.state() == Link::State::Off && p.a.take_problem() == "The connection to Zero-B is lost.");
  }
}

static void test_third_and_versions() {
  Pair p;
  Port pc(p.air, 3), pd(p.air, 4);
  Link c(pc, "Zero-C", "1", 33), d(pd, "Zero-D", "2", 44);
  std::string e;
  p.a.host(e), c.browse(e), d.browse(e), p.b.browse(e);
  p.run(2, [&] { c.update(p.air.now), d.update(p.air.now); });
  CHECK(d.found().size() == 1 && !d.found()[0].same_version);
  d.join(0);
  CHECK(d.state() == Link::State::Browsing);
  CHECK(c.found().size() == 1 && p.b.found().size() == 1);
  p.b.join(0);
  p.run(.1);
  CHECK(p.a.state() == Link::State::Room);
  c.join(0);
  p.run(1, [&] { c.update(p.air.now); });
  CHECK(c.state() == Link::State::Off && c.take_problem() == "Zero-A already has an opponent.");
  CHECK(p.a.theirs().name == "Zero-B");
}

// Rubbish from the network must do nothing, also with the right head.
static void test_rubbish() {
  Pair p;
  p.meet(), p.begin();
  for (int i = 0; i < 60000; ++i) {
    std::vector<uint8_t> junk(static_cast<size_t>(p.air.random() * 200));
    for (uint8_t& b : junk) b = static_cast<uint8_t>(p.air.random() * 256);
    if (junk.size() > 9) std::memcpy(junk.data(), "ZKCK", 4), junk[4] = static_cast<uint8_t>(i % 7);
    p.air.send(i % 3 ? 2 : 9, 1, junk.data(), junk.size());
    if (i % 40 == 0) p.air.now += .01, p.a.update(p.air.now), p.b.update(p.air.now);
  }
  CHECK(p.a.state() == Link::State::Playing);
  Rollback r;
  Match m;
  start_match(m, 1);
  r.start(m, 0);
  for (int i = 0; i < 200000; ++i) {
    uint8_t junk[96];
    for (uint8_t& b : junk) b = static_cast<uint8_t>(p.air.random() * (i % 2 ? 256 : 3));
    const size_t len = static_cast<size_t>(p.air.random() * 97);
    if (len > 21) junk[21] = static_cast<uint8_t>(len - 22);
    r.read(junk, len);
    if (i % 50 == 0) r.step({}), r.next_final();
  }
}

// The way through the screens on both devices: find, choose, play to the end, play again, leave.
static void test_screens() {
  Air air;
  air.jitter = .02, air.loss = .03f;
  Port pa(air, 1), pb(air, 2);
  Link la(pa, "Zero", "1", 11), lb(pb, "Zero", "1", 22);
  Settings sa, sb;
  sa.team = 2, sb.team = 2;  // the same team on both sides is fine
  Game games[2] = {Game(1, sa, &la), Game(2, sb, &lb)};
  Bot bots[2];
  const auto run = [&](double seconds, const std::function<bool()>& until = {}) {
    for (const double end = air.now + seconds; air.now < end; air.now += 1. / 60) {
      for (int s = 0; s < 2; ++s) {
        const Input in = games[s].screen() == Screen::Match ? bots[s].play(games[s].match(), s) : Input{};
        games[s].update(1.f / 60, [&in](unsigned code) {
          return (code == key::kC && in.mx > 0) || (code == key::kZ && in.mx < 0) || (code == key::kF && in.my > 0) ||
                 (code == key::kX && in.my < 0) || (code == key::kJ && in.pass) || (code == key::kK && in.shoot);
        });
      }
      if (until && until()) return;
    }
  };
  const auto both = [&](Screen s) { return games[0].screen() == s && games[1].screen() == s; };
  for (Game& g : games) g.key(key::kX), g.key(key::kX), g.key(key::kX), g.key(key::kX), g.key(key::kEnter);
  CHECK(both(Screen::Lobby));
  games[0].key(key::kEnter);
  run(2);
  games[1].key(key::kEnter);  // the found match is already chosen
  run(1);
  CHECK(both(Screen::Room));
  for (int again = 0; again < 2; ++again) {
    games[0].key(key::kC);
    for (Game& g : games) g.key(key::kEnter);
    run(1);
    CHECK(both(Screen::Match));
    if (again) break;
    run(60 * 15, [&] { return both(Screen::Result); });
    CHECK(both(Screen::Result));
    for (int s = 0; s < 2; ++s) CHECK(games[0].match().score[s] == games[1].match().score[s]);
    run(1);
    for (Game& g : games) g.key(key::kEnter);
    run(1);
    CHECK(both(Screen::Room));
  }
  games[0].key(key::kEsc), games[0].key(key::kUp), games[0].key(key::kEnter);
  run(1);
  CHECK(games[0].screen() == Screen::Title && games[1].screen() == Screen::Lobby);
}

int main() {
  check_match("good Wi-Fi", .004, .004, .01f, 0);
  check_match("busy Wi-Fi", .015, .06, .08f, .001f);
  check_match("bad Wi-Fi", .05, .12, .2f, -.002f);
  test_leaving();
  test_third_and_versions();
  test_rubbish();
  test_screens();
  std::printf(g_failed ? "%d checks failed\n" : "all network checks passed\n", g_failed);
  return g_failed != 0;
}
