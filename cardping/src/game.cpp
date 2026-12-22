#include "game.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "protocol.h"

namespace cardping {
namespace {

using namespace field;

constexpr uint32_t kServeDelayMs = 1300;
constexpr uint32_t kStateEveryMs = 32;
constexpr uint32_t kIdleStateEveryMs = 500;  // lobby, pause and result screens
constexpr uint32_t kPaddleEveryMs = 45;
constexpr uint32_t kJoinEveryMs = 800;
constexpr uint32_t kTimeoutMs = 4000;
constexpr uint32_t kMaxGlideMs = 120;  // how long the client moves the ball by itself between packets
constexpr float kMaxStep = 0.004f;     // seconds; the ball never crosses a paddle in one step

constexpr float kScaleX = kScreenW / kW;
constexpr float kScaleY = kScreenH / kH;

int sx(float x) { return static_cast<int>(std::lround(x * kScaleX)); }
int sy(float y) { return static_cast<int>(std::lround(y * kScaleY)); }

float clamp_paddle(float y) { return std::clamp(y, kPaddleHalf, kH - kPaddleHalf); }

}  // namespace

std::string clean_name(const std::string& raw) {
  std::string s;
  for (char c : raw) {
    if (c >= 32 && c < 127) s += c;
  }
  const size_t first = s.find_first_not_of(' ');
  if (first == std::string::npos) return "";
  s = s.substr(first, proto::kNameLen - 1);
  s.erase(s.find_last_not_of(' ') + 1);
  return s;
}

Game::Game(Transport& net, uint32_t seed, std::string name) : net_(net), rng_(seed), name_(clean_name(name)) {
  for (Particle& p : stars_) p = {random(0, kScreenW), random(0, kScreenH), 0, random(50, 140), kNet};
  if (name_.empty()) {
    edit_ = "Player";
  } else {
    screen_ = Screen::Menu;
  }
}

float Game::random(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng_); }

// --- Screens -----------------------------------------------------------------

void Game::show(Screen s) {
  if (screen_ == s) return;
  screen_ = s;
  if (s == Screen::GameOver) {
    static constexpr uint16_t kColors[] = {0xF800, 0x07E0, 0x001F, 0xFFE0, 0xF81F};
    for (Particle& p : confetti_) {
      p = {random(0, kScreenW), random(-kScreenH, 0), random(-24, 24), random(40, 95), kColors[rng_() % 5]};
    }
  }
}

void Game::leave() {
  if (peer_.ip != 0) {
    const proto::Leave p{static_cast<uint8_t>(proto::Type::Leave)};
    for (int i = 0; i < 3; ++i) net_.send(peer_, &p, sizeof(p));  // UDP may lose one
  }
  peer_ = {};
  role_ = Role::None;
  m_ = {};
  net_.close();
}

void Game::to_menu() {
  leave();
  show(Screen::Menu);
}

void Game::fail(const std::string& title, const std::string& text) {
  leave();
  error_title_ = title;
  error_ = text;
  show(Screen::Error);
}

void Game::start_role(Role role) {
  std::string error;
  if (!net_.open(error)) return fail("Connection Error", error);
  role_ = role;
  m_ = {};
  frame_id_ = 0;
  opponent_ = role == Role::Host ? "Challenger" : "Host";
  last_join_ = now_ - kJoinEveryMs;
  show(role == Role::Host ? Screen::HostWaiting : Screen::Searching);
}

void Game::key(const ui::KeyEvent& e) {
  using ui::Key;
  const char ch = e.key == Key::Char ? static_cast<char>(std::tolower(static_cast<unsigned char>(e.ch))) : 0;

  if (screen_ == Screen::NameEntry) {
    if (e.key == Key::Backspace && !edit_.empty()) edit_.pop_back();
    if (e.key == Key::Char && e.ch >= 32 && edit_.size() < proto::kNameLen - 1) edit_ += e.ch;
    if (e.key == Key::Enter) {
      name_ = clean_name(edit_);
      if (name_.empty()) name_ = "Player";
      show(Screen::Menu);
    } else if (e.key == Key::Esc) {
      if (name_.empty()) quit_ = true;
      show(Screen::Menu);
    }
    return;
  }
  if (e.repeat) return;

  const bool back = ch == 'q' || e.key == Key::Esc;
  const bool go = ch == ' ' || e.key == Key::Enter;
  switch (screen_) {
    case Screen::Menu:
      if (ch == 'h') start_role(Role::Host);
      if (ch == 'j') start_role(Role::Client);
      if (ch == 'n') {
        edit_ = name_;
        show(Screen::NameEntry);
      }
      if (back) quit_ = true;
      break;
    case Screen::Lobby:
    case Screen::GameOver:
      if (back) to_menu();
      else if (go && role_ == Role::Host) host_start();
      break;
    case Screen::Playing:
      if (ch == 'q') {
        to_menu();
      } else if (e.key == Key::Esc && role_ == Role::Host) {
        m_.paused = !m_.paused;
        last_heard_ = now_;  // a paused client sends nothing
        send_state();
      }
      break;
    case Screen::Error:
      if (back || go) to_menu();
      break;
    default:  // waiting or searching
      if (back) to_menu();
      break;
  }
}

// --- Network -----------------------------------------------------------------

void Game::send_name(uint8_t type, bool broadcast) {
  proto::Name p{};
  p.type = type;
  std::memcpy(p.name, name_.data(), std::min(name_.size(), sizeof(p.name) - 1));
  if (broadcast) {
    net_.broadcast(&p, sizeof(p));
  } else {
    net_.send(peer_, &p, sizeof(p));
  }
}

void Game::send_state() {
  proto::State p{};
  p.type = static_cast<uint8_t>(proto::Type::State);
  p.flags = static_cast<uint8_t>((m_.active ? proto::kFlagMatchActive : 0) |
                                 (m_.waiting_serve ? proto::kFlagWaitingServe : 0) |
                                 (m_.over ? proto::kFlagGameOver : 0) | (m_.paused ? proto::kFlagPaused : 0));
  p.host_score = static_cast<uint8_t>(m_.host_score);
  p.client_score = static_cast<uint8_t>(m_.client_score);
  p.frame_id = ++frame_id_;
  p.ball_x = m_.ball_x;
  p.ball_y = m_.ball_y;
  p.ball_vx = m_.ball_vx;
  p.ball_vy = m_.ball_vy;
  p.host_y = m_.host_y;
  p.client_y = m_.client_y;
  net_.send(peer_, &p, sizeof(p));
  last_sent_ = now_;
}

void Game::send_paddle() {
  const proto::Paddle p{static_cast<uint8_t>(proto::Type::Paddle), m_.client_y};
  net_.send(peer_, &p, sizeof(p));
  last_sent_ = now_;
}

void Game::on_join(const Peer& from, const char* data, bool ack) {
  proto::Name p;
  std::memcpy(&p, data, sizeof(p));
  p.name[proto::kNameLen - 1] = '\0';
  const std::string name = clean_name(p.name);

  if (!ack && role_ == Role::Host && (screen_ == Screen::HostWaiting || from_peer(from))) {
    // A known opponent asks again when our answer got lost, or when they left and came back.
    peer_ = from;
    opponent_ = name.empty() ? "Challenger" : name;
    last_heard_ = now_;
    send_name(static_cast<uint8_t>(proto::Type::JoinAck), false);
    if (screen_ == Screen::HostWaiting) show(Screen::Lobby);
  } else if (ack && screen_ == Screen::Searching) {
    peer_ = from;
    opponent_ = name.empty() ? "Host" : name;
    last_heard_ = now_;
    show(Screen::Lobby);
  }
}

void Game::on_state(const Peer& from, const char* data) {
  proto::State p;
  std::memcpy(&p, data, sizeof(p));
  for (float v : {p.ball_x, p.ball_y, p.ball_vx, p.ball_vy, p.host_y, p.client_y}) {
    if (!std::isfinite(v)) return;
  }
  // Drop a packet that was overtaken on the way. A much older number is a new match: hosts restart
  // the count.
  if (p.frame_id < frame_id_ && frame_id_ - p.frame_id < 20) return;
  frame_id_ = p.frame_id;
  // Our join answer may have got lost; a host only sends states to its opponent, so this is ours.
  if (screen_ == Screen::Searching) peer_ = from;
  last_heard_ = now_;

  const float own_y = m_.client_y;
  const bool was_playing = screen_ == Screen::Playing;
  m_.host_score = p.host_score;
  m_.client_score = p.client_score;
  m_.ball_x = std::clamp(p.ball_x, -kW, 2 * kW);
  m_.ball_y = std::clamp(p.ball_y, 0.0f, kH);
  m_.ball_vx = p.ball_vx;
  m_.ball_vy = p.ball_vy;
  m_.host_y = clamp_paddle(p.host_y);
  // Our own paddle is ours: the copy in the packet is one round trip old and would pull it back.
  m_.client_y = was_playing ? own_y : clamp_paddle(p.client_y);
  m_.over = p.flags & proto::kFlagGameOver;
  m_.waiting_serve = p.flags & proto::kFlagWaitingServe;
  m_.paused = p.flags & proto::kFlagPaused;
  m_.active = (p.flags & proto::kFlagMatchActive) || m_.waiting_serve;

  if (m_.over) {
    show(Screen::GameOver);
  } else if (m_.active) {
    show(Screen::Playing);
  }
}

void Game::receive() {
  char buf[128];
  Peer from;
  int n;
  while (role_ != Role::None && (n = net_.receive(from, buf, sizeof(buf))) >= 0) {
    const size_t len = static_cast<size_t>(n);
    if (len == 0) continue;
    const bool known = from_peer(from);
    switch (static_cast<proto::Type>(buf[0])) {
      case proto::Type::Join:
      case proto::Type::JoinAck:
        if (len >= sizeof(proto::Name)) {
          on_join(from, buf, static_cast<proto::Type>(buf[0]) == proto::Type::JoinAck);
        }
        break;
      case proto::Type::Start:
        if (len >= sizeof(proto::Start) && role_ == Role::Client && (known || screen_ == Screen::Searching)) {
          peer_ = from;
          last_heard_ = now_;
          frame_id_ = 0;
          m_ = {};
          m_.active = m_.waiting_serve = true;
          show(Screen::Playing);
        }
        break;
      case proto::Type::State:
        if (len >= sizeof(proto::State) && role_ == Role::Client && (known || screen_ == Screen::Searching)) {
          on_state(from, buf);
        }
        break;
      case proto::Type::Paddle:
        if (len >= sizeof(proto::Paddle) && role_ == Role::Host && known) {
          proto::Paddle p;
          std::memcpy(&p, buf, sizeof(p));
          if (std::isfinite(p.y)) m_.client_y = clamp_paddle(p.y);
          last_heard_ = now_;
        }
        break;
      case proto::Type::Leave:
        if (known) return fail("Game Ended", opponent_ + " left the game.");
        break;
    }
  }
}

// --- Match -------------------------------------------------------------------

void Game::prepare_serve(int direction) {
  m_.serve_dir = direction;
  m_.waiting_serve = m_.active = true;
  m_.ball_x = kW / 2;
  m_.ball_y = kH / 2;
  m_.ball_vx = m_.ball_vy = 0;
  serve_at_ = now_ + kServeDelayMs;
}

void Game::host_start() {
  const proto::Start p{static_cast<uint8_t>(proto::Type::Start), static_cast<uint32_t>(rng_())};
  net_.send(peer_, &p, sizeof(p));
  m_ = {};
  frame_id_ = 0;
  last_heard_ = now_;
  prepare_serve(1);
  show(Screen::Playing);
  send_state();
}

void Game::end_match() {
  m_.over = true;
  m_.active = m_.waiting_serve = false;
  m_.ball_x = kW / 2;
  m_.ball_y = kH / 2;
  m_.ball_vx = m_.ball_vy = 0;
  show(Screen::GameOver);
  send_state();
}

void Game::move_paddle(float& y, float dt) const { y = clamp_paddle(y + static_cast<float>(paddle_) * kPaddleSpeed * dt); }

void Game::step_ball(float dt) {
  m_.ball_x += m_.ball_vx * dt;
  m_.ball_y += m_.ball_vy * dt;
  if (m_.ball_y <= kBallR) {
    m_.ball_y = kBallR;
    m_.ball_vy = std::fabs(m_.ball_vy);
  } else if (m_.ball_y >= kH - kBallR) {
    m_.ball_y = kH - kBallR;
    m_.ball_vy = -std::fabs(m_.ball_vy);
  }
}

void Game::step_host(float dt) {
  move_paddle(m_.host_y, dt);
  if (m_.waiting_serve) {
    if (static_cast<int32_t>(now_ - serve_at_) < 0) return;
    m_.waiting_serve = false;
    m_.ball_vx = kBallSpeed * static_cast<float>(m_.serve_dir);
    m_.ball_vy = kBallSpeed * 0.6f * random(-0.6f, 0.6f);
  }
  step_ball(dt);

  const auto hits = [&](float edge, float left, float paddle_y) {
    return edge >= left && edge <= left + kPaddleW && std::fabs(m_.ball_y - paddle_y) <= kPaddleHalf;
  };
  if (m_.ball_vx < 0 && hits(m_.ball_x - kBallR, kHostX, m_.host_y)) {
    m_.ball_x = kHostX + kPaddleW + kBallR;
    m_.ball_vx = -m_.ball_vx * kBallGrowth;
    m_.ball_vy += (m_.ball_y - m_.host_y) / kPaddleHalf * 45.0f;
  } else if (m_.ball_vx > 0 && hits(m_.ball_x + kBallR, kClientX, m_.client_y)) {
    m_.ball_x = kClientX - kBallR;
    m_.ball_vx = -m_.ball_vx * kBallGrowth;
    m_.ball_vy += (m_.ball_y - m_.client_y) / kPaddleHalf * 45.0f;
  }

  if (m_.ball_x + kBallR < 0) {
    if (++m_.client_score >= kMaxScore) return end_match();
    prepare_serve(1);
  } else if (m_.ball_x - kBallR > kW) {
    if (++m_.host_score >= kMaxScore) return end_match();
    prepare_serve(-1);
  }
}

// The host decides everything; between its packets the client keeps the ball moving, so it looks
// smooth. The next packet corrects it.
void Game::step_client(float dt) {
  const float before = m_.client_y;
  move_paddle(m_.client_y, dt);
  if (!m_.waiting_serve && now_ - last_heard_ < kMaxGlideMs) step_ball(dt);
  if ((m_.client_y != before && now_ - last_sent_ >= 16) || now_ - last_sent_ >= kPaddleEveryMs) send_paddle();
}

void Game::update(uint32_t now_ms) {
  if (!started_) now_ = now_ms;
  started_ = true;
  // After a stall (the process was suspended) continue from here instead of jumping.
  float dt = static_cast<float>(std::min<uint32_t>(now_ms - now_, 100)) / 1000.0f;
  now_ = now_ms;
  receive();

  switch (screen_) {
    case Screen::Menu:
      step_stars(dt);
      break;
    case Screen::Searching:
      if (now_ - last_join_ >= kJoinEveryMs) {
        send_name(static_cast<uint8_t>(proto::Type::Join), true);
        last_join_ = now_;
      }
      break;
    case Screen::Playing:
      if (!m_.paused) {
        if (now_ - last_heard_ > kTimeoutMs) {
          fail("Connection Error", role_ == Role::Host ? "Lost connection to opponent." : "Lost connection to host.");
          break;
        }
        if (role_ == Role::Client) {
          step_client(dt);
        } else {
          for (; dt > 0 && screen_ == Screen::Playing; dt -= kMaxStep) step_host(std::min(dt, kMaxStep));
        }
      }
      break;
    case Screen::GameOver:
      step_confetti(dt);
      break;
    default:
      break;
  }

  // The original firmware drops a client that hears nothing for 4 s on the result screen, so the
  // host keeps sending there as well.
  if (role_ == Role::Host && peer_.ip != 0) {
    const bool live = screen_ == Screen::Playing && !m_.paused;
    if (now_ - last_sent_ >= (live ? kStateEveryMs : kIdleStateEveryMs)) send_state();
  }
}

// --- Drawing -----------------------------------------------------------------

void Game::step_stars(float dt) {
  for (Particle& p : stars_) {
    p.y += p.vy * dt;
    if (p.y >= kScreenH) p = {random(0, kScreenW), random(0, 12), 0, random(50, 140), kNet};
  }
}

void Game::step_confetti(float dt) {
  for (Particle& p : confetti_) {
    p.x += p.vx * dt;
    p.y += p.vy * dt;
    p.vy += 25.0f * dt;
    if (p.x < 0) p.x += kScreenW;
    if (p.x >= kScreenW) p.x -= kScreenW;
    if (p.y >= kScreenH) p = {random(0, kScreenW), random(-60, -10), random(-24, 24), random(45, 100), p.color};
  }
}

void Game::draw_match(Canvas& c) const {
  const std::string& left = role_ == Role::Host ? name_ : opponent_;
  const std::string& right = role_ == Role::Host ? opponent_ : name_;
  for (int y = 0; y < kScreenH; y += 15) c.rect(kScreenW / 2 - 1, y, 2, 8, kNet);

  c.text(36, 6, left);  // beside the paddles, not under them
  c.text(kScreenW - 36 - static_cast<int>(right.size()) * 6, 6, right);
  c.text(kScreenW / 2 - 30, 6, std::to_string(m_.host_score), 3);
  c.text(kScreenW / 2 + 16, 6, std::to_string(m_.client_score), 3);
  if (m_.waiting_serve) {
    c.rect(kScreenW / 2 - 46, 36, 92, 12, kBlack);
    c.centered(38, "Serve ready...");
  }

  for (const auto& [x, y] : {std::pair{kHostX, m_.host_y}, std::pair{kClientX, m_.client_y}}) {
    const int top = sy(y - kPaddleHalf);
    c.rect(sx(x), top, sx(x + kPaddleW) - sx(x), sy(kPaddleH), kWhite);
  }
  c.circle(sx(m_.ball_x), sy(m_.ball_y), 6, kWhite);

  if (m_.paused) {
    c.round_rect(60, 56, 200, 58, 6, kBlack, kWhite);
    c.centered(66, "Paused", 2);
    c.centered(94, role_ == Role::Host ? "Esc resume    Q menu" : "The host paused.  Q menu");
  }
}

void Game::draw(Canvas& c) const {
  c.clear(kBlack);
  constexpr int kX = 16;
  const bool host = role_ == Role::Host;
  const std::string move = "Move: F up   X down   (or arrows)";
  switch (screen_) {
    case Screen::NameEntry:
      c.centered(18, "Player Name", 2);
      c.text(kX, 58, "The name your opponent sees:");
      c.text(kX, 78, edit_ + "_", 2);
      c.text(kX, 152, "Enter = continue   Backspace = erase");
      break;
    case Screen::Menu: {
      for (const Particle& p : stars_) {
        const int x = static_cast<int>(p.x), y = static_cast<int>(p.y);
        c.pixel(x, y, kNet);
        c.pixel(x, y + 1, kWhite);
      }
      c.centered(16, "CardPing_Multi", 3);
      c.text(kX, 54, "Player: " + name_);
      if (status_.connected) {
        c.text(kX, 70, "Network: " + status_.link.substr(0, 32));
        c.text(kX, 86, "IP: " + status_.ip);
      } else {
        c.text(kX, 70, "Network: not connected", 1, kRed);
        c.text(kX, 86, "Join your Wi-Fi in the device settings.");
      }
      c.text(kX, 112, "[H] Host match     [J] Join match");
      c.text(kX, 130, move);
      c.text(kX, 152, "N = change name    Esc = exit");
      break;
    }
    case Screen::HostWaiting:
      c.centered(18, "Hosting Lobby", 2);
      c.text(kX, 58, "Player: " + name_);
      c.text(kX, 76, "IP: " + (status_.connected ? status_.ip : "not connected"));
      c.text(kX, 100, "Waiting for opponent...");
      c.text(kX, 152, "Q = back");
      break;
    case Screen::Searching:
      c.centered(18, "Searching...", 2);
      c.text(kX, 58, "Looking on: " + (status_.connected ? status_.link.substr(0, 30) : "not connected"));
      c.text(kX, 76, "The host must be waiting on the same");
      c.text(kX, 88, "network.");
      c.text(kX, 152, "Q = back");
      break;
    case Screen::Lobby:
      c.centered(18, "Opponent Linked", 2);
      c.text(kX, 58, "You: " + name_);
      c.text(kX, 74, "Opponent: " + opponent_);
      c.text(kX, 104, host ? "Space to serve the first ball." : "Waiting for host to serve...");
      c.text(kX, 122, move);
      c.text(kX, 152, host ? "In the game: Esc = pause   Q = leave" : "Q = leave lobby");
      break;
    case Screen::Playing:
      draw_match(c);
      break;
    case Screen::GameOver: {
      for (const Particle& p : confetti_) c.rect(static_cast<int>(p.x), static_cast<int>(p.y), 2, 2, p.color);
      const std::string& left = host ? name_ : opponent_;
      const std::string& right = host ? opponent_ : name_;
      c.centered(20, (m_.host_score > m_.client_score ? left : right) + " wins!", 2);
      c.centered(56, std::to_string(m_.host_score) + " - " + std::to_string(m_.client_score), 4);
      c.text(kX, 104, "Left:  " + left);
      c.text(kX, 120, "Right: " + right);
      c.text(kX, 152, host ? "Space = rematch    Q = main menu" : "Waiting for host.  Q = main menu");
      break;
    }
    case Screen::Error:
      c.centered(24, error_title_, 2, kRed);
      c.centered(74, error_);
      c.text(kX, 152, "Q = main menu");
      break;
  }
}

}  // namespace cardping
