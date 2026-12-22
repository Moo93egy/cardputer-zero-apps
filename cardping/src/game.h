// The game: screens, match rules and the host/client protocol of CardPing_Multi. No I/O of its own:
// time, keys and the transport come from outside, so tests can run two games against each other.
//
// The match is always simulated on the original 240x135 field and only scaled when drawn, so both
// sides agree whatever screen they have.
#pragma once

#include <array>
#include <cstdint>
#include <random>
#include <string>

#include "canvas.h"
#include "keys.h"
#include "net.h"

namespace cardping {

namespace field {
constexpr float kW = 240.0f;
constexpr float kH = 135.0f;
constexpr float kPaddleW = 8.0f;
constexpr float kPaddleH = 34.0f;
constexpr float kPaddleHalf = kPaddleH / 2;
constexpr float kHostX = 16.0f;
constexpr float kClientX = kW - kHostX - kPaddleW;
constexpr float kPaddleSpeed = 170.0f;  // per second
constexpr float kBallR = 5.0f;
constexpr float kBallSpeed = 170.0f;
constexpr float kBallGrowth = 1.06f;  // per paddle hit
constexpr int kMaxScore = 7;
}  // namespace field

enum class Role { None, Host, Client };
enum class Screen { NameEntry, Menu, HostWaiting, Searching, Lobby, Playing, GameOver, Error };

struct Match {
  float ball_x = field::kW / 2, ball_y = field::kH / 2;
  float ball_vx = 0, ball_vy = 0;
  float host_y = field::kH / 2, client_y = field::kH / 2;
  int host_score = 0, client_score = 0;
  bool active = false, waiting_serve = false, over = false, paused = false;
  int serve_dir = 1;  // +1 to the client, -1 to the host
};

class Game {
 public:
  Game(Transport& net, uint32_t seed, std::string name);

  void key(const ui::KeyEvent& key);
  void set_paddle(int direction) { paddle_ = direction; }  // -1 up, 0, +1 down
  void set_net_status(const NetStatus& s) { status_ = s; }
  void update(uint32_t now_ms);
  void draw(Canvas& c) const;
  // Tells the opponent that we are going, then forgets them. Call before exiting.
  void leave();

  bool quit() const { return quit_; }
  Screen screen() const { return screen_; }
  Role role() const { return role_; }
  const Match& match() const { return m_; }
  const std::string& name() const { return name_; }
  const std::string& opponent() const { return opponent_; }
  const std::string& error() const { return error_; }

 private:
  void show(Screen s);
  void to_menu();
  void start_role(Role role);
  void host_start();
  void fail(const std::string& title, const std::string& text);

  void receive();
  void on_join(const Peer& from, const char* data, bool ack);
  void on_state(const Peer& from, const char* data);
  bool from_peer(const Peer& from) const { return peer_.ip != 0 && from.ip == peer_.ip; }
  void send_name(uint8_t type, bool broadcast);
  void send_state();
  void send_paddle();

  void step_host(float dt);
  void step_client(float dt);
  void step_ball(float dt);
  void prepare_serve(int direction);
  void end_match();
  void move_paddle(float& y, float dt) const;

  void step_stars(float dt);
  void step_confetti(float dt);
  void draw_match(Canvas& c) const;
  float random(float lo, float hi);

  Transport& net_;
  std::mt19937 rng_;
  Screen screen_ = Screen::NameEntry;
  Role role_ = Role::None;
  Match m_;
  std::string name_, opponent_, edit_;
  std::string error_title_, error_;
  NetStatus status_;
  Peer peer_;
  int paddle_ = 0;
  bool quit_ = false;

  uint32_t now_ = 0;
  bool started_ = false;
  uint32_t serve_at_ = 0;       // when the waiting ball flies off
  uint32_t last_sent_ = 0;      // state (host) or paddle (client)
  uint32_t last_join_ = 0;
  uint32_t last_heard_ = 0;     // anything from the opponent
  uint32_t frame_id_ = 0;       // sent (host) or newest seen (client)

  struct Particle {
    float x, y, vx, vy;
    uint16_t color;
  };
  std::array<Particle, 24> stars_{};
  std::array<Particle, 60> confetti_{};
};

// Trims a player name to what fits a packet: printable ASCII, 15 characters.
std::string clean_name(const std::string& raw);

}  // namespace cardping
