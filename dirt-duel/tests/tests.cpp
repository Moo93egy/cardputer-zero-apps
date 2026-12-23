// Rules, whole matches, and two games linked in memory over a line that loses packets.
#include <cstdio>
#include <cstring>
#include <deque>
#include <random>
#include <string>
#include <vector>

#include "canvas.h"
#include "game.h"
#include "view.h"

using namespace dirtduel;

static int g_failed = 0;
#define CHECK(x) \
  do { if (!(x)) { ++g_failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

static void pick_all(World& w) {
  for (uint8_t i = 0; i < kWeapons; ++i) CHECK(w.apply({Act::Pick, i, 0, 0}));
}

// Lets the shot finish. Returns the ticks it took.
static int run_out(World& w) {
  int n = 0;
  while (w.busy() && n < 5000) w.tick(), ++n;
  return n;
}

static Action random_action(const World& w, std::mt19937& r) {
  for (;;) {
    const Action a{static_cast<Act>(r() % 3), static_cast<uint8_t>(r() % 21), static_cast<uint8_t>(r() % 183), static_cast<uint8_t>(r() % 102)};
    if (w.legal(a)) return a;
  }
}

static void test_rules() {
  World w(5, 0);
  CHECK(w.phase() == Phase::Draft && w.turn() == 0);
  CHECK(!w.apply({Act::Fire, 0, 60, 60}));
  CHECK(w.apply({Act::Pick, 3, 0, 0}));
  CHECK(!w.apply({Act::Pick, 3, 0, 0}) && w.turn() == 1);  // taken
  CHECK(!w.apply({Act::Pick, 20, 0, 0}));
  World v(5, 0);
  pick_all(v);
  CHECK(v.phase() == Phase::Aim && v.turn() == 1);  // who picks second shoots first
  int each[2] = {};
  for (int i = 0; i < kWeapons; ++i) ++each[v.owner(static_cast<Weapon>(i))];
  CHECK(each[0] == 10 && each[1] == 10);
  CHECK(!v.legal({Act::Fire, 0, 60, 60}));     // the other player's weapon
  CHECK(!v.legal({Act::Fire, 1, 181, 60}) && !v.legal({Act::Fire, 1, 90, 0}) && !v.legal({Act::Fire, 1, 90, 101}));
  for (int i = 0; i < kMoves; ++i) CHECK(v.apply({Act::Drive, 1, 0, 0}));
  CHECK(!v.legal({Act::Drive, 0, 0, 0}) && v.turn() == 1);  // driving does not end the turn
  CHECK(v.apply({Act::Fire, 1, 90, 50}) && v.busy() && !v.legal({Act::Fire, 3, 90, 50}));
  run_out(v);
  CHECK(!v.busy() && v.turn() == 0 && v.used(static_cast<Weapon>(1)));
}

static void test_self_hit() {
  World w(7, 0);
  pick_all(w);  // player 1 has the odd weapons and starts: Thumper straight up comes back down
  CHECK(w.apply({Act::Fire, static_cast<uint8_t>(Weapon::Thumper), 90, 40}));
  run_out(w);
  CHECK(w.score(0) > 0 && w.score(1) == 0 && w.shot_points(1, 0) == -w.score(0));
}

// Every weapon ends its turn, from any angle, and the picture of the ground stays sane.
static void test_every_weapon() {
  std::mt19937 r(3);
  bool hit[kWeapons] = {};
  for (int round = 0; round < 240; ++round) {
    World w(r(), round & 1);
    while (w.phase() != Phase::Over) {
      const Action a = random_action(w, r);
      const int before = w.score(0) + w.score(1);
      CHECK(w.apply(a));
      CHECK(run_out(w) < 1200);
      if (a.act == Act::Fire && w.score(0) + w.score(1) > before) hit[a.a] = true;
      for (int x = 0; x < kWorldW; ++x) CHECK(w.ground_at(x) >= kCeiling * 256 - 256 && w.ground_at(x) <= kFloor * 256);
      for (int p = 0; p < 2; ++p) CHECK(w.tank(p).x >= 10 * 256 && w.tank(p).x <= 310 * 256 && w.tank(p).y <= kFloor * 256);
      CHECK(std::abs(w.tank(0).x - w.tank(1).x) >= 20 * 256);
      w.events.clear();
    }
    CHECK(w.shots(0) == 10 && w.shots(1) == 10);
  }
  for (int i = 0; i < kWeapons; ++i) {
    if (!hit[i]) std::printf("%s never scored\n", info(static_cast<Weapon>(i)).name);
    CHECK(hit[i]);
  }
}

// Known results. If they change, two versions cannot play each other: raise kRulesVersion. The same
// numbers must come out on the arm64 build, which is what makes play between devices possible.
static void test_same_everywhere() {
  std::mt19937 r(99);
  uint32_t all = 0;
  for (int i = 0; i < 25; ++i) {
    World w(r(), i & 1);
    while (w.phase() != Phase::Over) {
      w.apply(random_action(w, r));
      run_out(w);
      all = all * 31 + w.hash();
    }
  }
  std::printf("rules version %d, fingerprint %08x\n", kRulesVersion, all);
  CHECK(all == 0xcf34af9eu);
}

struct Wire : Transport {
  uint32_t ip;
  Wire* other = nullptr;
  bool is_open = false;
  int lose = 0;  // percent of the packets
  std::mt19937 rng{42};
  std::deque<std::string> inbox;
  explicit Wire(uint32_t i) : ip(i) {}
  bool open(std::string&) override { inbox.clear(); return is_open = true; }
  void close() override { is_open = false; }
  void send(const Peer& to, const void* d, size_t n) override {
    if (is_open && other->is_open && to.ip == other->ip && static_cast<int>(rng() % 100) >= lose) other->inbox.emplace_back(static_cast<const char*>(d), n);
  }
  void broadcast(const void* d, size_t n) override { send({other->ip, proto::kPort}, d, n); }
  int receive(Peer& from, void* d, size_t cap) override {
    if (inbox.empty()) return -1;
    const std::string p = inbox.front();
    inbox.pop_front();
    from = {other->ip, proto::kPort};
    const size_t n = std::min(cap, p.size());
    std::memcpy(d, p.data(), n);
    return static_cast<int>(n);
  }
};

struct Pair {
  Wire wa{1}, wb{2};
  Game host{wa, 1, {"Osama", true, 1}}, client{wb, 2, {"Friend", true, 1}};
  uint32_t now = 1000;
  std::mt19937 rng{17};
  Pair() { wa.other = &wb; wb.other = &wa; run(20); }
  void run(uint32_t ms) {
    for (uint32_t end = now + ms; now < end; now += 16) { host.update(now); client.update(now); host.take_events(); client.take_events(); host.take_sounds(); client.take_sounds(); }
  }
  static void press(Game& g, ui::Key k, int times = 1) { while (times--) g.key({k}); }
  void link() {
    press(host, ui::Key::Down, 2), press(host, ui::Key::Enter);
    press(client, ui::Key::Down, 3), press(client, ui::Key::Enter);
    run(3000);
  }
  // One key of a player who presses whatever, but keeps the match going.
  void play_key() {
    for (Game* g : {&host, &client}) {
      const World& w = g->world();
      if (g->screen() != Screen::Match || w.busy() || !g->mine(w.turn())) continue;
      static const ui::Key kKeys[] = {ui::Key::Left, ui::Key::Right, ui::Key::Up, ui::Key::Down, ui::Key::Tab, ui::Key::Enter};
      if (rng() % 12 == 0) g->key({ui::Key::Char, 'm'});
      else g->key({kKeys[rng() % 6]});
    }
  }
};

static void test_wifi_match(int lose) {
  Pair p;
  p.wa.lose = p.wb.lose = lose;
  p.link();
  CHECK(p.host.connected() && p.client.connected());
  CHECK(p.host.name(1) == "Friend" && p.client.name(0) == "Osama");
  for (int match = 0; match < 2; ++match) {
    p.press(p.host, ui::Key::Enter);  // start, then rematch
    p.run(1500);
    CHECK(p.client.screen() == Screen::Match && !p.client.result());
    for (int i = 0; i < 60000 && !(p.host.result() && p.client.result()); ++i) {
      p.play_key();
      p.run(48);
      if (p.host.screen() != Screen::Match || p.client.screen() != Screen::Match) break;
    }
    CHECK(p.host.result() && p.client.result());
    CHECK(p.host.world().hash() == p.client.world().hash());
    CHECK(p.host.mine(0) && !p.host.mine(1) && p.client.mine(1) && !p.client.mine(0));
  }
  p.press(p.client, ui::Key::Esc);
  p.wa.lose = p.wb.lose = 0;
  p.run(200);
  if (!lose) CHECK(p.client.screen() == Screen::Menu && p.host.result() && p.host.gone());
}

// The game picks the weapons: by the setting, by the key, for one player or for both.
static void test_auto_pick() {
  const auto ten_each = [](const World& w) {
    int n[2] = {0, 0};
    for (int i = 0; i < kWeapons; ++i) if (w.owner(static_cast<Weapon>(i)) >= 0) ++n[w.owner(static_cast<Weapon>(i))];
    return w.phase() == Phase::Aim && n[0] == kShots && n[1] == kShots;
  };
  Pair p;  // over Wi-Fi: the host by the setting, the guest by hand, then with the key
  p.press(p.host, ui::Key::Down, 4), p.press(p.host, ui::Key::Enter), p.press(p.host, ui::Key::Up, 4);
  CHECK(p.host.settings().auto_pick);
  p.link();
  p.press(p.host, ui::Key::Enter);
  p.run(8000);
  CHECK(p.host.world().phase() == Phase::Draft && p.host.picks_itself() && !p.client.picks_itself());
  CHECK(p.client.world().turn() == 1 && p.client.world().picked() <= 1);  // waits for the guest
  p.press(p.client, ui::Key::Enter);
  p.run(500);
  CHECK(p.client.world().turn() == 1 && p.client.world().picked() >= 2);
  p.client.key({ui::Key::Char, 'a'});
  p.run(6000);
  CHECK(ten_each(p.host.world()) && p.host.world().hash() == p.client.world().hash());

  for (int item = 0; item < 2; ++item) {  // against the computer, and two players on one device
    Wire net{1};
    Game g(net, 5, {"Osama", true, 2, true});
    if (item) g.key({ui::Key::Down});
    g.key({ui::Key::Enter});
    if (!item) g.key({ui::Key::Enter});
    for (uint32_t now = 0; now < 3000; now += 16) g.update(now);
    CHECK(ten_each(g.world()));
  }
  Wire net{1};  // on one device, the key counts only for the player who presses it
  Game g(net, 5, {"Osama", true, 1});
  g.key({ui::Key::Down}), g.key({ui::Key::Enter});
  const int first = g.world().turn();
  g.key({ui::Key::Char, 'A'});
  for (uint32_t now = 0; now < 1000; now += 16) g.update(now);
  CHECK(g.world().picked() == 1 && g.world().turn() != first && !g.picks_itself());
}

static void test_clock_and_silence() {
  Pair p;
  p.link();
  p.press(p.host, ui::Key::Enter);
  p.run(500);
  CHECK(p.host.world().phase() == Phase::Draft && p.host.seconds_left() > 25);
  p.run(20 * 31000);  // nobody presses anything: the clock picks
  CHECK(p.host.world().phase() != Phase::Draft && p.host.world().hash() == p.client.world().hash());
  const int shots = p.host.world().shots(0) + p.host.world().shots(1);
  p.run(70000);  // and fires
  CHECK(p.host.world().shots(0) + p.host.world().shots(1) > shots);
  p.wa.lose = p.wb.lose = 100;
  p.run(5000);
  CHECK(p.host.silent() && p.client.silent() && p.host.screen() == Screen::Match);
  p.wa.lose = p.wb.lose = 0;
  p.run(40000);  // the match goes on where it was
  CHECK(!p.host.silent() && p.host.screen() == Screen::Match && p.client.screen() == Screen::Match);
  p.press(p.host, ui::Key::Esc), p.press(p.host, ui::Key::Up), p.press(p.host, ui::Key::Enter);
  p.run(200);
  CHECK(p.host.screen() == Screen::Menu && p.client.screen() == Screen::Menu && p.client.message() == "Osama left the game.");
}

static void test_bad_packets() {
  Pair p;
  p.link();
  p.press(p.host, ui::Key::Enter);
  p.run(500);
  std::mt19937 r(5);
  for (int i = 0; i < 20000; ++i) {  // damaged packets must never crash or break the rules
    if (!p.wa.inbox.empty() && !p.wa.inbox.back().empty() && r() % 3 == 0) {
      std::string& s = p.wa.inbox.back();
      s[r() % s.size()] = static_cast<char>(r());
      if (r() % 9 == 0) s.resize(r() % (s.size() + 1));
    }
    std::string junk(r() % 300, '\0');
    for (char& c : junk) c = static_cast<char>(r());
    if (junk.size() > 4 && r() & 1) std::memcpy(junk.data(), "DD\1\2", 4);
    p.wa.inbox.push_back(junk);
    p.play_key();
    p.run(16);
  }
  // A different version gets an answer, not a match.
  Pair q;
  q.press(q.host, ui::Key::Down, 2), q.press(q.host, ui::Key::Enter);
  proto::Packet other;
  other.version = kRulesVersion + 1;
  other.type = static_cast<uint8_t>(proto::Type::Join);
  other.nonce = 7;
  q.wa.inbox.emplace_back(reinterpret_cast<const char*>(&other), sizeof(other));
  q.run(50);
  CHECK(!q.host.connected() && q.host.message() == "The other player needs the same version.");
}

// Random keys through every screen, drawn all the time.
static void test_any_key() {
  std::mt19937 r(8);
  Wire net{1}, nobody{2};
  net.other = &nobody;
  Game g(net, 4, {"", true, 9});
  CHECK(g.settings().name == "Player" && g.settings().level == 2);
  View v(1);
  Canvas c;
  uint32_t now = 50;
  int finished = 0;
  for (int i = 0; i < 60000; ++i) {
    const ui::Key k = static_cast<ui::Key>(r() % 20);
    const bool leaves = k == ui::Key::Esc && (g.screen() == Screen::Menu || r() % 150);
    if (!leaves) g.key({k, static_cast<char>(32 + r() % 95), r() % 4 == 0});
    g.hold(static_cast<int>(r() % 3) - 1, static_cast<int>(r() % 3) - 1);
    now += 16;
    g.update(now);
    v.update(g, 0.016f);
    g.take_sounds();
    finished += g.result();
    if (i % 23 == 0) v.draw(g, c);
    CHECK(!g.quit());
  }
  CHECK(finished > 0);
}

static void test_computer() {
  int wins = 0;
  for (uint32_t m = 0; m < 6; ++m) {
    World w(m + 40, static_cast<int>(m & 1));
    w.quiet = true;
    Ai ai(m);
    while (w.phase() != Phase::Over) {
      const Level level = w.turn() ? Level::Hard : Level::Easy;
      if (w.phase() == Phase::Draft) { CHECK(w.apply(ai.pick(w, level))); continue; }
      ai.start(w, level);
      while (!ai.think(20)) {}
      CHECK(w.apply(ai.choice()));
      run_out(w);
    }
    wins += w.score(1) > w.score(0);
  }
  CHECK(wins >= 5);
}

int main(int argc, char** argv) {
  const std::string only = argc > 1 ? argv[1] : "";
  const auto run = [&](const char* name, void (*test)()) { if (only.empty() || only == name) test(); };
  run("rules", test_rules);
  run("self_hit", test_self_hit);
  run("every_weapon", test_every_weapon);
  run("same", test_same_everywhere);
  run("wifi", [] { test_wifi_match(0); });
  run("wifi_loss", [] { test_wifi_match(35); });
  run("auto_pick", test_auto_pick);
  run("clock", test_clock_and_silence);
  run("bad_packets", test_bad_packets);
  run("any_key", test_any_key);
  run("computer", test_computer);
  std::printf(g_failed ? "%d checks failed\n" : "all tests passed\n", g_failed);
  return g_failed != 0;
}
