#include "view.h"

#include <algorithm>
#include <cmath>

namespace cardping {
namespace {

constexpr float kScaleX = kScreenW / field::kW;
constexpr float kScaleY = kScreenH / field::kH;
constexpr float kPaddleW = field::kPaddleW * kScaleX;
constexpr float kPaddleH = field::kPaddleH * kScaleY;
constexpr float kBallR = 6.3f;

constexpr Color kLeft = 0x22D3EE;   // host
constexpr Color kRight = 0xFF7A45;  // client
constexpr Color kSolo = 0xA78BFA;
constexpr Color kWhite = 0xFFFFFF;
constexpr Color kText = 0xE6ECF8;
constexpr Color kDim = 0x8FA0C0;
constexpr Color kNight = 0x0B1024;
constexpr Color kGood = 0x4ADE80;
constexpr Color kBad = 0xFF5D6C;

constexpr float kMid = kScreenW / 2.0f;

const std::string& left_name(const Game& g) { return g.role() == Role::Host ? g.name() : g.opponent(); }
const std::string& right_name(const Game& g) { return g.role() == Role::Host ? g.opponent() : g.name(); }

// A key cap followed by what the key does. Returns where the next one can start.
float key_hint(Canvas& c, float x, float y, const std::string& key, const std::string& what) {
  const float w = std::max(text_width(key, kSmall) + 9, 16.0f);
  c.round_rect(x, y - 4, w, 17, 4, 0x2A3556);
  c.round_frame(x, y - 4, w, 17, 4, 1, 0x4A5A86);
  c.text(x + w / 2, y, key, kSmall, kWhite, Align::Center);
  return x + w + 5 + c.text(x + w + 5, y, what, kSmall, kDim) + 11;
}

using Hint = std::pair<const char*, const char*>;

void hints(Canvas& c, std::initializer_list<Hint> list) {
  float width = -11;
  for (const Hint& h : list) width += std::max(text_width(h.first, kSmall) + 9, 16.0f) + 16 + text_width(h.second, kSmall);
  float x = std::max((kScreenW - width) / 2, 4.0f);
  for (const Hint& h : list) x = key_hint(c, x, 151, h.first, h.second);
}

void draw_paddle(Canvas& c, float x, float y, Color color, float flash) {
  const float top = y - kPaddleH / 2;
  c.glow(x, top, kPaddleW, kPaddleH, 5, 12 + 10 * flash, color, 0.35f + 0.5f * flash);
  c.round_rect(x, top, kPaddleW, kPaddleH, 5, mix(color, kWhite, 0.8f * flash));
  c.round_rect(x + 2.5f, top + 4, 2, kPaddleH - 8, 1, kWhite, 0.45f);
}

void draw_ball(Canvas& c, float x, float y, Color tint) {
  c.glow(x, y, 0, 0, 0, 24, tint, 0.55f);
  c.circle(x, y, kBallR, kWhite);
  c.circle(x + 1.4f, y + 1.6f, kBallR - 2.2f, mix(kWhite, tint, 0.18f));
}

void name_tag(Canvas& c, float x, float y, float w, const std::string& name, Color color, const char* role) {
  c.round_rect(x, y, w, 46, 8, mix(kNight, color, 0.16f), 0.92f);
  c.round_frame(x, y, w, 46, 8, 1.4f, color);
  c.text(x + w / 2, y + 9, role, kSmall, color, Align::Center);
  const Font& font = text_width(name, kMedium) < w - 10 ? kMedium : kSmall;
  c.text(x + w / 2, y + 26, name, font, kWhite, Align::Center);
}

}  // namespace

View::View(uint32_t seed) : rng_(seed) {
  sparks_.reserve(128);
  for (int y = 0; y < kScreenH; ++y) {
    for (int x = 0; x < kScreenW; ++x) {
      const float dx = (static_cast<float>(x) - kMid) / kMid, dy = (static_cast<float>(y) - 85.0f) / 85.0f;
      const float edge = std::min((dx * dx + dy * dy) * 0.6f, 1.0f);
      plain_.blend(x, y, mix(0x1B2550, 0x080B1A, edge), 1);
      // The table takes a hint of each player's colour towards their side.
      const Color side = mix(0x17306A, dx < 0 ? 0x0E5A78 : 0x5A2C52, std::fabs(dx) * 0.7f);
      table_.blend(x, y, mix(side, 0x070B1E, edge * 0.75f), 1);
    }
  }
  table_.round_frame(3, 3, kScreenW - 6, kScreenH - 6, 8, 1.5f, kWhite, 0.16f);
  table_.ring(kMid, 85, 34, 1.5f, kWhite, 0.10f);
  for (int y = 7; y < kScreenH - 6; y += 12) table_.round_rect(kMid - 1, static_cast<float>(y), 2, 7, 1, kWhite, 0.32f);
}

float View::random(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng_); }

void View::burst(float x, float y, float dir, int count, float speed, Color color) {
  for (int i = 0; i < count && sparks_.size() < 128; ++i) {
    const float angle = random(-1.2f, 1.2f), v = random(0.3f, 1.0f) * speed, span = random(0.2f, 0.55f);
    sparks_.push_back({x, y, dir * std::cos(angle) * v, std::sin(angle) * v, span, span, random(1.0f, 2.2f),
                       mix(color, kWhite, random(0, 0.6f))});
  }
}

void View::drop_confetti() {
  static constexpr Color kColors[] = {kLeft, kRight, 0xFFD84D, 0x4ADE80, 0xF472B6, 0xA78BFA};
  for (Confetti& p : confetti_) {
    p = {random(0, kScreenW), random(-kScreenH, 0), random(-14, 14), random(35, 80), random(0, 6.3f), kColors[rng_() % 6]};
  }
}

void View::update_match(const Match& m, Point ball, float dt) {
  since_hit_ += dt;
  if (tracking_) {
    if (last_.ball_vx * m.ball_vx < 0 && since_hit_ > 0.15f) {  // the ball turned round at a paddle
      const bool left = m.ball_vx > 0;
      since_hit_ = 0;
      flash_[left ? 0 : 1] = 1;
      const float x = (left ? field::kHostX + field::kPaddleW : field::kClientX) * kScaleX;
      burst(x, ball.y, left ? 1.0f : -1.0f, 14, 170, left ? kLeft : kRight);
    }
    for (int side = 0; side < 2; ++side) {
      const int now = side ? m.client_score : m.host_score, before = side ? last_.client_score : last_.host_score;
      if (now != before + 1) continue;
      goal_[side] = 1;
      burst(side ? 0 : kScreenW, trail_len_ ? trail_[0].y : 85, side ? 1.0f : -1.0f, 45, 260, side ? kRight : kLeft);
      trail_len_ = 0;
    }
  }
  last_ = m;
  tracking_ = true;

  serve_ = m.waiting_serve ? serve_ + dt : 0;
  if (m.waiting_serve) trail_len_ = 0;
  trail_clock_ = m.waiting_serve ? 0 : trail_clock_ + dt;
  const int steps = static_cast<int>(trail_clock_ * 60);
  trail_clock_ -= static_cast<float>(steps) / 60;
  const Point from = trail_len_ ? trail_[0] : ball;
  for (int i = 1; i <= steps; ++i) {  // fill in between when frames come slower than 60 per second
    const float t = static_cast<float>(i) / static_cast<float>(steps);
    std::move_backward(trail_.begin(), trail_.end() - 1, trail_.end());
    trail_[0] = {from.x + (ball.x - from.x) * t, from.y + (ball.y - from.y) * t};
    trail_len_ = std::min(trail_len_ + 1, static_cast<int>(trail_.size()));
  }
  for (float& f : flash_) f = std::max(f - dt * 5, 0.0f);
  for (float& f : goal_) f = std::max(f - dt * 1.4f, 0.0f);
  for (Spark& s : sparks_) {
    s.x += s.vx * dt;
    s.y += s.vy * dt;
    s.vx *= 1 - 3 * dt;
    s.vy *= 1 - 3 * dt;
    s.life -= dt;
  }
  sparks_.erase(std::remove_if(sparks_.begin(), sparks_.end(), [](const Spark& s) { return s.life <= 0; }), sparks_.end());
}

void View::update(const Game& g, float dt) {
  time_ = std::fmod(time_ + dt, 3600.0f);
  screen_time_ += dt;
  if (g.screen() != screen_) {
    screen_ = g.screen();
    screen_time_ = 0;
    tracking_ = false;
    trail_len_ = 0;
    sparks_.clear();
    flash_[0] = flash_[1] = goal_[0] = goal_[1] = 0;
    if (screen_ == Screen::GameOver) drop_confetti();
  }
  if (screen_ == Screen::Playing && !g.match().paused) {
    update_match(g.match(), {g.ball_x() * kScaleX, g.ball_y() * kScaleY}, dt);
  } else if (screen_ == Screen::Menu) {
    demo_.x += demo_v_.x * dt;
    demo_.y += demo_v_.y * dt;
    if (demo_.x < 14 || demo_.x > kScreenW - 14) demo_v_.x = std::copysign(demo_v_.x, demo_.x < 14 ? 1.0f : -1.0f);
    if (demo_.y < 10 || demo_.y > kScreenH - 10) demo_v_.y = std::copysign(demo_v_.y, demo_.y < 10 ? 1.0f : -1.0f);
  } else if (screen_ == Screen::Settings) {
    // The real speed: the strip is as wide as the way between the paddles.
    constexpr float kWay = field::kClientX - field::kHostX - field::kPaddleW - 2 * field::kBallR;
    sample_ = std::fmod(sample_ + field::kBallSpeed * static_cast<float>(g.ball_speed()) / 100.0f / kWay * dt, 2.0f);
  } else if (screen_ == Screen::GameOver) {
    for (Confetti& p : confetti_) {
      p.phase += 7 * dt;
      p.x += (p.vx + 12 * std::sin(p.phase * 0.5f)) * dt;
      p.y += p.vy * dt;
      if (p.y > kScreenH + 5) p.y = random(-30, -5), p.x = random(0, kScreenW);
    }
  }
}

// --- Screens -----------------------------------------------------------------

void View::draw_match(const Game& g, Canvas& c) const {
  const Match& m = g.match();
  c.copy(table_);
  for (int side = 0; side < 2; ++side) {
    if (goal_[side] > 0) {  // light up the end where the ball went out
      const Color color = side ? kRight : kLeft;
      for (int i = 0; i < 70; ++i) {
        const float a = goal_[side] * 0.6f * static_cast<float>(70 - i) / 70.0f;
        c.rect(side ? i : kScreenW - 1 - i, 0, 1, kScreenH, color, a);
      }
    }
    // Large scores on the table, below everything that moves.
    c.text(kMid + (side ? 58.0f : -58.0f), 59, std::to_string(side ? m.client_score : m.host_score), kScore,
           mix(side ? kRight : kLeft, kWhite, goal_[side]), Align::Center, 0.20f + 0.8f * goal_[side]);
    const float edge = side ? kScreenW - 42.0f : 42.0f;  // beside the paddles, not under them
    c.text(edge, 10, side ? right_name(g) : left_name(g), kSmall, side ? kRight : kLeft, side ? Align::Right : Align::Left);
  }

  for (int i = trail_len_ - 1; i > 0; --i) {
    const float t = 1 - static_cast<float>(i) / static_cast<float>(trail_.size());
    c.circle(trail_[i].x, trail_[i].y, kBallR * (0.35f + 0.6f * t), m.ball_vx > 0 ? kLeft : kRight, 0.30f * t * t);
  }
  draw_paddle(c, field::kHostX * kScaleX, m.host_y * kScaleY, kLeft, flash_[0]);
  draw_paddle(c, field::kClientX * kScaleX, m.client_y * kScaleY, kRight, flash_[1]);
  for (const Spark& s : sparks_) c.circle(s.x, s.y, s.size, s.color, s.life / s.span);

  const float bx = g.ball_x() * kScaleX, by = g.ball_y() * kScaleY;
  if (m.waiting_serve) {
    const float t = std::fmod(serve_, 0.65f) / 0.65f;
    c.ring(kMid, 85, 34 - 24 * t, 2, kWhite, 0.7f * t);
  }
  draw_ball(c, bx, by, m.waiting_serve ? kWhite : m.ball_vx > 0 ? kLeft : kRight);

  if (m.paused) {
    c.rect(0, 0, kScreenW, kScreenH, kNight, 0.6f);
    c.round_rect(80, 45, 160, 56, 10, 0x1A2342);
    c.round_frame(80, 45, 160, 56, 10, 1.4f, 0x4A5A86);
    c.text(kMid, 57, "Paused", kMedium, kWhite, Align::Center);
    c.text(kMid, 81, g.role() == Role::Host ? "Take a breath" : left_name(g) + " paused", kSmall, kDim, Align::Center);
    if (g.role() == Role::Host) {
      hints(c, {{"Esc", "resume"}, {"Q", "leave"}});
    } else {
      hints(c, {{"Q", "leave"}});
    }
  }
}

void View::draw_menu(const Game& g, Canvas& c) const {
  c.glow(demo_.x, demo_.y, 0, 0, 0, 34, kLeft, 0.35f);
  c.circle(demo_.x, demo_.y, 5, kWhite, 0.35f);

  const float wide = text_width("CardPing", kLarge) + 6 + text_width("Multi", kMedium);
  const float x = (kScreenW - wide) / 2;
  const float end = x + c.text(x, 15, "CardPing", kLarge, kWhite) + 6;
  c.text(end, 25, "Multi", kMedium, kRight);

  const NetStatus& s = g.net();
  const std::string net = s.connected ? s.link.substr(0, 20) + "   " + s.ip : "No network: you can still play solo";
  const float half = text_width(net, kSmall) / 2;
  c.circle(kMid - half - 5, 58.5f, 3, s.connected ? kGood : kBad);
  c.text(kMid + 5, 54, net, kSmall, s.connected ? kDim : kBad, Align::Center);

  struct Card {
    const char *key, *label;
    Color color;
  };
  static constexpr Card kCards[] = {{"H", "Host", kLeft}, {"J", "Join", kRight}, {"S", "Solo", kSolo}};
  for (int i = 0; i < 3; ++i) {
    const Card& card = kCards[i];
    const float left = 12.0f + 101.0f * static_cast<float>(i);
    c.round_rect(left, 76, 94, 40, 9, mix(kNight, card.color, 0.20f), 0.92f);
    c.round_frame(left, 76, 94, 40, 9, 1.4f, card.color);
    c.round_rect(left + 8, 85, 22, 22, 5, card.color);
    c.text(left + 19, 89.5f, card.key, kMedium, kNight, Align::Center);
    c.text(left + 38, 89.5f, card.label, kMedium, kWhite);
  }
  c.text(kMid, 129, "Playing as " + g.name(), kSmall, kText, Align::Center);
  hints(c, {{"F X", "move"}, {"N", "name"}, {"T", "settings"}, {"Esc", "exit"}});
}

void View::draw_settings(const Game& g, Canvas& c) const {
  c.text(kMid, 14, "Settings", kMedium, kWhite, Align::Center);
  c.text(30, 43, "Ball speed", kSmall, kText);
  const std::string value = std::to_string(g.ball_speed()) + "%";
  c.text(290, 40, g.ball_speed() == kSpeedDefault ? value + "  original" : value, kMedium, kSolo, Align::Right);

  const float at = static_cast<float>(g.ball_speed() - kSpeedMin) / static_cast<float>(kSpeedMax - kSpeedMin);
  c.round_rect(30, 66, 260, 6, 3, 0x2A3556);
  c.round_rect(30, 66, std::max(260 * at, 6.0f), 6, 3, kSolo);
  c.glow(30 + 260 * at, 69, 0, 0, 0, 16, kSolo, 0.5f);
  c.circle(30 + 260 * at, 69, 7, kWhite);

  // A ball at that speed.
  constexpr float kFirst = (field::kHostX + field::kPaddleW + field::kBallR) * kScaleX;
  constexpr float kLast = (field::kClientX - field::kBallR) * kScaleX;
  const bool back = sample_ > 1;
  const float x = kFirst + (kLast - kFirst) * (back ? 2 - sample_ : sample_);
  c.round_rect(field::kHostX * kScaleX, 84, kPaddleW, 26, 5, kLeft);
  c.round_rect(field::kClientX * kScaleX, 84, kPaddleW, 26, 5, kRight);
  draw_ball(c, x, 97, back ? kRight : kLeft);

  c.text(kMid, 124, "With two players, the host's speed counts", kSmall, kDim, Align::Center);
  hints(c, {{"Z", "slower"}, {"C", "faster"}, {"R", "reset"}, {"Q", "back"}});
}

void View::draw_solo(const Game& g, Canvas& c) const {
  c.text(kMid, 22, "Play the computer", kMedium, kWhite, Align::Center);
  static constexpr const char* kNames[] = {"Easy", "Normal", "Hard"};
  static constexpr const char* kAbout[] = {"Slow, and often misses", "A fair match", "As fast as you, rarely misses"};
  static constexpr Color kColors[] = {kGood, 0xFFD84D, kBad};
  const int chosen = static_cast<int>(g.level());
  for (int i = 0; i < 3; ++i) {
    const float left = 12.0f + 101.0f * static_cast<float>(i);
    const bool on = i == chosen;
    if (on) c.glow(left, 54, 94, 50, 9, 14, kColors[i], 0.35f);
    c.round_rect(left, 54, 94, 50, 9, mix(kNight, kColors[i], on ? 0.35f : 0.10f), 0.95f);
    c.round_frame(left, 54, 94, 50, 9, on ? 2.0f : 1.2f, kColors[i], on ? 1.0f : 0.5f);
    c.text(left + 47, 63, std::to_string(i + 1), kSmall, kColors[i], Align::Center);
    c.text(left + 47, 80, kNames[i], kMedium, on ? kWhite : kDim, Align::Center);
  }
  c.text(kMid, 118, kAbout[chosen], kSmall, kText, Align::Center);
  hints(c, {{"Z", "left"}, {"C", "right"}, {"Enter", "play"}, {"Q", "back"}});
}

void View::draw_name(const Game& g, Canvas& c) const {
  c.text(kMid, 22, "Your name", kMedium, kWhite, Align::Center);
  c.text(kMid, 46, "This is what your opponent sees", kSmall, kDim, Align::Center);
  c.round_rect(50, 70, 220, 38, 9, kNight, 0.9f);
  c.round_frame(50, 70, 220, 38, 9, 1.5f, kLeft);
  const float w = c.text(kMid, 82, g.edit(), kMedium, kWhite, Align::Center);
  if (std::fmod(time_, 1.0f) < 0.6f) c.rect(static_cast<int>(kMid + w / 2) + 2, 80, 2, 18, kLeft);
  hints(c, {{"Enter", "save"}, {"Backspace", "erase"}});
}

void View::draw_waiting(const Game& g, Canvas& c) const {
  const bool host = g.role() == Role::Host;
  const Color color = host ? kLeft : kRight;
  for (int i = 0; i < 3; ++i) {  // radar
    const float t = std::fmod(time_ * 0.45f + static_cast<float>(i) / 3, 1.0f);
    c.ring(kMid, 52, 9 + 38 * t, 2, color, (1 - t) * 0.8f);
  }
  draw_ball(c, kMid, 52, color);
  c.text(kMid, 101, host ? "Waiting for an opponent" : "Looking for a host", kMedium, kWhite, Align::Center);
  const NetStatus& s = g.net();
  c.text(kMid, 126, !s.connected ? "No network. Join Wi-Fi in the device settings." : "They need to be on " + s.link.substr(0, 24) + " too",
         kSmall, s.connected ? kDim : kBad, Align::Center);
  hints(c, {{"Q", "back"}});
}

void View::draw_lobby(const Game& g, Canvas& c) const {
  const float slide = std::max(0.0f, 1 - screen_time_ * 3);
  const float off = 160 * slide * slide;
  name_tag(c, 10 - off, 46, 128, left_name(g), kLeft, "HOST");
  name_tag(c, 182 + off, 46, 128, right_name(g), kRight, "GUEST");
  c.text(kMid, 60, "VS", kMedium, kWhite, Align::Center);
  c.text(kMid, 18, "Opponent found", kMedium, kWhite, Align::Center);
  const bool host = g.role() == Role::Host;
  c.text(kMid, 115, host ? "First to 7 wins. Ball speed " + std::to_string(g.ball_speed()) + "%." : "Waiting for the host to serve...", kSmall, kText,
         Align::Center);
  if (host) {
    hints(c, {{"Space", "serve"}, {"Esc", "pause"}, {"Q", "leave"}});
  } else {
    hints(c, {{"F", "up"}, {"X", "down"}, {"Q", "leave"}});
  }
}

void View::draw_result(const Game& g, Canvas& c) const {
  const Match& m = g.match();
  for (const Confetti& p : confetti_) {
    const float h = 1 + 4 * std::fabs(std::cos(p.phase));
    c.round_rect(p.x, p.y, 4, h, 0.8f, p.color, 0.85f);
  }
  const bool left = m.host_score > m.client_score;
  const Color color = left ? kLeft : kRight;
  const std::string line = (left ? left_name(g) : right_name(g)) + " wins!";
  c.glow(kMid - 60, 34, 120, 0, 0, 34, color, 0.3f);
  c.text(kMid, 24, line, text_width(line, kLarge) < 300 ? kLarge : kMedium, kWhite, Align::Center);

  c.round_rect(8, 66, 304, 48, 10, kNight, 0.85f);
  c.round_frame(8, 66, 304, 48, 10, 1.4f, color);
  c.text(kMid - 26, 79, std::to_string(m.host_score), kLarge, kLeft, Align::Center);
  c.text(kMid + 26, 79, std::to_string(m.client_score), kLarge, kRight, Align::Center);
  c.round_rect(kMid - 5, 89, 10, 3, 1.5f, kDim);
  c.text(66, 86, left_name(g), kSmall, kLeft, Align::Center);
  c.text(254, 86, right_name(g), kSmall, kRight, Align::Center);
  if (g.role() == Role::Host) {
    hints(c, {{"Space", "rematch"}, {"Q", "main menu"}});
  } else {
    c.text(kMid, 126, "The host can start a rematch", kSmall, kDim, Align::Center);
    hints(c, {{"Q", "main menu"}});
  }
}

void View::draw_error(const Game& g, Canvas& c) const {
  c.circle(kMid, 42, 17, kBad, 0.22f);
  c.ring(kMid, 42, 17, 1.8f, kBad);
  c.round_rect(kMid - 1.5f, 33, 3, 11, 1.5f, kBad);
  c.circle(kMid, 49, 1.8f, kBad);
  c.text(kMid, 76, g.error_title(), kMedium, kWhite, Align::Center);
  c.text(kMid, 103, g.error(), kSmall, kDim, Align::Center);
  hints(c, {{"Q", "main menu"}});
}

void View::draw(const Game& g, Canvas& c) const {
  if (g.screen() == Screen::Playing) return draw_match(g, c);
  c.copy(plain_);
  switch (g.screen()) {
    case Screen::NameEntry: return draw_name(g, c);
    case Screen::Menu: return draw_menu(g, c);
    case Screen::Settings: return draw_settings(g, c);
    case Screen::SoloSetup: return draw_solo(g, c);
    case Screen::Lobby: return draw_lobby(g, c);
    case Screen::GameOver: return draw_result(g, c);
    case Screen::Error: return draw_error(g, c);
    default: return draw_waiting(g, c);
  }
}

}  // namespace cardping
