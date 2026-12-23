// Two games linked in memory, plus a hand-made peer that behaves like the original firmware.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <random>
#include <string>
#include <vector>

#include "game.h"
#include "protocol.h"

using namespace cardping;

static int g_failed = 0;
#define CHECK(x) \
  do { if (!(x)) { ++g_failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

struct Wire : Transport {
  uint32_t ip;
  Wire* other = nullptr;
  bool is_open = false;
  bool drop = false;  // lose what we send
  std::deque<std::string> inbox;
  explicit Wire(uint32_t i) : ip(i) {}
  bool open(std::string&) override { inbox.clear(); return is_open = true; }
  void close() override { is_open = false; }
  void send(const Peer& to, const void* d, size_t n) override {
    if (is_open && !drop && other->is_open && to.ip == other->ip) other->inbox.emplace_back(static_cast<const char*>(d), n);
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
  Game host, client;
  uint32_t now = 1000;
  explicit Pair(int host_speed = kSpeedDefault, int client_speed = kSpeedDefault)
      : host(wa, 1, "Osama", host_speed), client(wb, 2, "Friend", client_speed) {
    wa.other = &wb; wb.other = &wa;
    run(20);
  }
  void run(uint32_t ms) {
    for (uint32_t end = now + ms; now < end; now += 16) { host.update(now); client.update(now); }
  }
  static void press(Game& g, char c) { g.key({ui::Key::Char, c}); }
  static void esc(Game& g) { g.key({ui::Key::Esc}); }
  void link() { press(host, 'h'); press(client, 'j'); run(100); }
};

static void test_match() {
  Pair p;
  p.link();
  CHECK(p.host.screen() == Screen::Lobby && p.client.screen() == Screen::Lobby);
  CHECK(p.host.opponent() == "Friend" && p.client.opponent() == "Osama");
  p.press(p.client, ' ');  // only the host serves
  p.run(50);
  CHECK(p.client.screen() == Screen::Lobby);
  p.press(p.host, ' ');
  p.run(50);
  CHECK(p.host.screen() == Screen::Playing && p.client.screen() == Screen::Playing);
  CHECK(p.client.match().waiting_serve);

  p.client.set_paddle(1);
  p.run(1000);
  CHECK(p.host.match().client_y == field::kH - field::kPaddleHalf);
  CHECK(p.client.match().client_y == p.host.match().client_y);
  p.client.set_paddle(0);

  // The host follows the ball, the client stands still in its corner: the host has to win 7.
  float worst = 0;
  for (int i = 0; i < 60 * 600 && p.host.screen() == Screen::Playing; ++i) {
    const Match& m = p.host.match();
    const float d = m.ball_y - m.host_y;
    p.host.set_paddle(d > 4 ? 1 : d < -4 ? -1 : 0);
    p.run(16);
    if (p.client.screen() == Screen::Playing && !m.waiting_serve && !p.client.match().waiting_serve) {
      worst = std::max(worst, std::fabs(m.ball_x - p.client.match().ball_x));
    }
  }
  p.run(50);
  CHECK(p.host.match().host_score == 7 && p.client.match().host_score == 7);
  CHECK(p.client.screen() == Screen::GameOver);
  CHECK(worst < 8);  // the client foresees bounces, so it stays close between packets

  p.run(10000);  // nobody times out on the result screen
  CHECK(p.client.screen() == Screen::GameOver);
  p.press(p.host, ' ');
  p.run(50);
  CHECK(p.client.screen() == Screen::Playing && p.client.match().host_score == 0);
}

static void test_fast_ball_hits_paddle() {
  // Both paddles follow the ball, so rallies get fast. A ball that moves further than a paddle's
  // width per frame must still not pass through it.
  Pair p;
  p.link();
  p.press(p.host, ' ');
  float fastest = 0;
  for (int i = 0; i < 60 * 300 && p.host.screen() == Screen::Playing; ++i) {
    const Match& m = p.host.match();
    fastest = std::max(fastest, std::fabs(m.ball_vx));
    p.host.set_paddle(m.ball_y > m.host_y + 3 ? 1 : m.ball_y < m.host_y - 3 ? -1 : 0);
    p.client.set_paddle(m.ball_y > m.client_y + 3 ? 1 : m.ball_y < m.client_y - 3 ? -1 : 0);
    p.run(16);
  }
  CHECK(fastest > 400);
}

static void test_pause_and_leave() {
  Pair p;
  p.link();
  p.press(p.host, ' ');
  p.run(1600);
  p.esc(p.client);  // only the host pauses
  p.run(50);
  CHECK(!p.host.match().paused);
  p.esc(p.host);
  p.run(50);
  CHECK(p.host.match().paused && p.client.match().paused);
  const float x = p.host.match().ball_x;
  p.run(10000);
  CHECK(p.host.match().ball_x == x && p.host.screen() == Screen::Playing && p.client.screen() == Screen::Playing);
  p.esc(p.host);
  p.run(100);
  CHECK(!p.client.match().paused && p.host.match().ball_x != x);
  p.press(p.client, 'q');
  p.run(50);
  CHECK(p.client.screen() == Screen::Menu && p.host.screen() == Screen::Error);
  CHECK(p.host.error() == "Friend left the game.");
}

static void test_losses() {
  Pair p;
  p.wa.drop = true;  // the first answers of the host get lost
  p.link();
  CHECK(p.host.screen() == Screen::Lobby && p.client.screen() == Screen::Searching);
  p.wa.drop = false;
  p.run(1700);
  CHECK(p.client.screen() == Screen::Lobby);
  p.press(p.host, ' ');
  p.run(100);
  p.wa.drop = p.wb.drop = true;
  p.run(4200);
  CHECK(p.host.screen() == Screen::Error && p.client.screen() == Screen::Error);
}

static void test_original_packets() {
  // Bytes as the ESP32 firmware lays them out.
  Wire us(1), adv(2);
  us.other = &adv;
  adv.other = &us;
  std::string e;
  adv.open(e);
  Game g(us, 3, "Zero");
  uint32_t now = 0;
  g.update(now);
  Pair::press(g, 'j');
  g.update(now += 16);
  CHECK(adv.inbox.size() == 1 && adv.inbox[0] == std::string("\x01Zero\0\0\0\0\0\0\0\0\0\0\0\0", 17));
  const std::string ack("\x02" "ADV\0\0\0\0\0\0\0\0\0\0\0\0\0", 17);
  adv.send({1, proto::kPort}, ack.data(), ack.size());
  g.update(now += 16);
  CHECK(g.screen() == Screen::Lobby && g.opponent() == "ADV");
  // flags: active + paused; score 2:3; frame 1; ball 60,30 moving 170,-10; paddles 40 and 90
  const std::string state("\x03\x09\x02\x03\x01\0\0\0\0\0\x70\x42\0\0\xF0\x41\0\0\x2A\x43\0\0\x20\xC1\0\0\x20\x42\0\0\xB4\x42", 32);
  adv.send({1, proto::kPort}, state.data(), state.size());
  g.update(now += 16);
  const Match& m = g.match();
  CHECK(g.screen() == Screen::Playing && m.paused && m.host_score == 2 && m.client_score == 3);
  CHECK(m.ball_x == 60 && m.ball_y == 30 && m.ball_vx == 170 && m.ball_vy == -10 && m.host_y == 40 && m.client_y == 90);

  // Garbage does not disturb the game.
  std::string bad = state;
  std::memcpy(&bad[8], "\xFF\xFF\xFF\xFF", 4);  // NaN
  for (const std::string& s : {bad, state.substr(0, 10), std::string("\x05"), std::string("\xFF"), std::string()}) {
    adv.send({1, proto::kPort}, s.data(), s.size());
  }
  g.update(now += 16);
  CHECK(m.ball_x == 60 && g.screen() == Screen::Playing);
}

static void test_drawn_ball_is_smooth() {
  // The client sees packets late and in bursts; the ball it draws must still not jump.
  Pair p;
  p.link();
  p.press(p.host, ' ');
  std::deque<std::string> held;
  float worst = 0, last = -1;
  for (int i = 0; i < 60 * 20 && p.host.screen() == Screen::Playing; ++i) {
    const Match& m = p.host.match();
    p.host.set_paddle(m.ball_y > m.host_y + 3 ? 1 : m.ball_y < m.host_y - 3 ? -1 : 0);
    p.client.set_paddle(m.ball_y > m.client_y + 3 ? 1 : m.ball_y < m.client_y - 3 ? -1 : 0);
    p.now += 16;
    p.host.update(p.now);
    held.insert(held.end(), p.wb.inbox.begin(), p.wb.inbox.end());
    p.wb.inbox.clear();
    if (i % 6 == 0) std::swap(held, p.wb.inbox);  // about every 100 ms
    p.client.update(p.now);
    const Match& c = p.client.match();
    const bool moving = p.client.screen() == Screen::Playing && !c.waiting_serve && !m.waiting_serve;
    if (moving && last >= 0) worst = std::max(worst, std::fabs(p.client.ball_x() - last) - std::fabs(c.ball_vx) * 0.016f);
    last = moving ? p.client.ball_x() : -1;
  }
  std::printf("largest extra step of the drawn ball: %.1f\n", worst);
  CHECK(worst < 10);
}

// Plays solo matches with a player who follows the ball at full speed but misjudges it by up to
// `error`. Returns the points of the player and the computer.
static std::pair<int, int> solo_points(char level, float error, int matches, int speed = kSpeedDefault) {
  Wire w(1);
  Wire nobody(2);
  w.other = &nobody;
  Game g(w, 7, "Osama", speed);
  std::mt19937 rng(5);
  uint32_t now = 0;
  g.update(now);
  Pair::press(g, 's');
  Pair::press(g, level);
  int won = 0, lost = 0;
  float aim = 0;
  bool away = true;
  for (int i = 0; i < matches; ++i) {
    for (int f = 0; f < 60 * 1200 && g.screen() == Screen::Playing; ++f) {
      const Match& m = g.match();
      if (m.ball_vx < 0 && away) aim = std::uniform_real_distribution<float>(-error, error)(rng);
      away = m.ball_vx >= 0;
      const float d = m.ball_y + aim - m.host_y;
      g.set_paddle(d > 3 ? 1 : d < -3 ? -1 : 0);
      g.update(now += 16);
    }
    CHECK(g.screen() == Screen::GameOver);
    won += g.match().host_score;
    lost += g.match().client_score;
    Pair::press(g, ' ');
  }
  CHECK(!w.is_open && nobody.inbox.empty());  // solo never touches the network
  return {won, lost};
}

static void test_solo() {
  // A decent player: easy should be a clear win, normal close, hard a clear loss.
  int share[3];
  for (int i = 0; i < 3; ++i) {
    const auto [won, lost] = solo_points(static_cast<char>('1' + i), 19.5f, 40);
    share[i] = 100 * won / (won + lost);
    std::printf("level %d: a decent player wins %d%% of the points\n", i + 1, share[i]);
  }
  CHECK(share[0] > 60 && share[1] > 38 && share[1] < 62 && share[2] < 40);

  for (int speed : {kSpeedMin, 150, kSpeedMax}) {
    int at[3];
    for (int i = 0; i < 3; ++i) {
      const auto [won, lost] = solo_points(static_cast<char>('1' + i), 19.5f, 40, speed);
      at[i] = 100 * won / (won + lost);
    }
    std::printf("ball speed %d%%: %d%% / %d%% / %d%% on easy / normal / hard\n", speed, at[0], at[1], at[2]);
    CHECK(at[0] > at[1] && at[1] > at[2]);
  }

  Pair p;
  Pair::press(p.host, 's');
  CHECK(p.host.screen() == Screen::SoloSetup && p.host.level() == Level::Normal);
  Pair::press(p.host, 'c');
  p.host.key({ui::Key::Enter});
  CHECK(p.host.screen() == Screen::Playing && p.host.solo() && p.host.level() == Level::Hard);
  p.run(1000);
  Pair::esc(p.host);
  const float y = p.host.match().client_y;
  p.run(6000);  // no connection timeout, and the computer pauses too
  CHECK(p.host.match().paused && p.host.match().client_y == y && p.host.screen() == Screen::Playing);
  Pair::press(p.host, 'q');
  p.link();  // two players right after a solo match
  CHECK(!p.host.solo() && p.host.screen() == Screen::Lobby && p.client.screen() == Screen::Lobby);
}

static void test_ball_speed() {
  Wire quiet(1), nobody(2);
  quiet.other = &nobody;
  Game menu(quiet, 1, "Osama", 999);
  CHECK(menu.ball_speed() == kSpeedMax);  // a damaged settings file
  Pair::press(menu, 't');
  CHECK(menu.screen() == Screen::Settings);
  Pair::press(menu, 'c');
  CHECK(menu.ball_speed() == kSpeedMax);
  for (int i = 0; i < 50; ++i) menu.key({ui::Key::Left, 0, true});
  CHECK(menu.ball_speed() == kSpeedMin);
  Pair::press(menu, 'r');
  CHECK(menu.ball_speed() == kSpeedDefault);
  Pair::press(menu, 'q');
  CHECK(menu.screen() == Screen::Menu);

  // Speeds that differ: the host's counts on both sides, and the client still draws the ball smoothly.
  for (int percent : {kSpeedMin, kSpeedMax}) {
    Pair p(percent, kSpeedMin + kSpeedMax - percent);
    p.link();
    Pair::press(p.host, ' ');
    p.run(1500);
    const float want = field::kBallSpeed * static_cast<float>(percent) / 100;
    CHECK(p.host.match().ball_vx == want && p.client.match().ball_vx == want);
    float worst = 0;
    int hits = 0;
    for (int i = 0; i < 60 * 300 && p.host.screen() == Screen::Playing; ++i) {
      const Match& m = p.host.match();
      const float vx = m.ball_vx;
      p.host.set_paddle(m.ball_y > m.host_y + 3 ? 1 : m.ball_y < m.host_y - 3 ? -1 : 0);
      p.client.set_paddle(m.ball_y > m.client_y + 3 ? 1 : m.ball_y < m.client_y - 3 ? -1 : 0);
      p.run(16);
      hits += vx * m.ball_vx < 0;
      if (!m.waiting_serve && !p.client.match().waiting_serve && p.client.screen() == Screen::Playing) {
        worst = std::max(worst, std::fabs(m.ball_x - p.client.match().ball_x) / std::max(std::fabs(m.ball_vx), want));
      }
    }
    std::printf("ball speed %d%%: %d hits, client at most %.0f ms off\n", percent, hits, worst * 1000);
    CHECK(hits > 10 && worst < 0.05f);
  }
}

static void test_name() {
  CHECK(clean_name("  A\tB \xC3\xA9 ") == "AB");
  CHECK(clean_name("12345678901234567890").size() == 15);
  Wire w(1);
  w.other = &w;
  Game g(w, 1, "");
  CHECK(g.screen() == Screen::NameEntry);
  for (int i = 0; i < 6; ++i) g.key({ui::Key::Backspace});
  Pair::press(g, 'Q');
  g.key({ui::Key::Enter});
  CHECK(g.screen() == Screen::Menu && g.name() == "Q");
}

int main() {
  test_match();
  test_fast_ball_hits_paddle();
  test_pause_and_leave();
  test_losses();
  test_original_packets();
  test_drawn_ball_is_smooth();
  test_solo();
  test_ball_speed();
  test_name();
  std::printf(g_failed ? "%d checks failed\n" : "all tests passed\n", g_failed);
  return g_failed != 0;
}
