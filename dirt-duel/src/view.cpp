#include "view.h"

#include <algorithm>
#include <cmath>

namespace dirtduel {
namespace {

constexpr float kPi = 3.14159265f;
constexpr Color kInk = 0x101222, kPanel = 0x181B32, kLine = 0x3A3F68, kText = 0xEEF0FA, kDim = 0x9EA4C4, kGold = 0xFFD65C;
constexpr Color kPlayer[2] = {0xFF8A3D, 0x40C4FF};
constexpr Color kDirt = 0xB07048, kGrassy = 0x8ED65C;

struct Theme {
  Color top, middle, bottom, sun, far_hill, near_hill, grass, grass_dark, soil[5];
  float sun_x, sun_y, sun_r;
  bool stars;
};
constexpr Theme kThemes[] = {
    // Dusk
    {0x261E58, 0x964280, 0xFFAA6E, 0xFFDE96, 0x703676, 0x542A66, 0x8ED65C, 0x4A984A,
     {0x965C3A, 0x7C4832, 0x62372C, 0x4A2926, 0x38201F}, 206, 62, 12, true},
    // Desert morning
    {0x2C7FB8, 0x86C5DA, 0xFFE9BF, 0xFFF7DC, 0xD9A06B, 0xBF7E51, 0xF2C46D, 0xC98F45,
     {0xC47F47, 0xA8653B, 0x8A4E33, 0x6B3B2C, 0x502B24}, 96, 48, 11, false},
    // Winter night
    {0x0A1230, 0x1C3666, 0x5F8FB0, 0xF3F6FF, 0x31517C, 0x223A60, 0xF2F8FF, 0xA9C6E0,
     {0x6A7596, 0x55607F, 0x424B68, 0x313852, 0x23283D}, 236, 48, 9, true},
    // Green afternoon
    {0x3B6FD4, 0x8FC0F0, 0xDDF3E4, 0xFFFBE2, 0x6FA98C, 0x4C8570, 0x7CCB4B, 0x4A8F3C,
     {0x8A5B3B, 0x714732, 0x5A3629, 0x452822, 0x331D1B}, 262, 44, 10, false},
};

float wave(float x, float phase) { return std::sin(x + phase); }

void panel(Canvas& c, float x, float y, float w, float h, float r, Color fill, Color edge, float alpha = 1) {
  c.round_rect(x, y, w, h, r, fill, alpha);
  c.round_frame(x, y, w, h, r, 1, edge);
}

void button(Canvas& c, float x, float y, float w, const std::string& text, bool on, Color color = kPlayer[0]) {
  c.round_rect(x, y, w, 17, 5, on ? color : 0x2C3156);
  c.text(x + w / 2, y + 4, text, kSmall, on ? kInk : kText, Align::Center);
}

void shadow_text(Canvas& c, float x, float y, const std::string& s, const Font& f, Color color, Align a, float alpha = 1) {
  c.text(x + 1, y + 1, s, f, 0x0A0B16, a, alpha * 0.8f);
  c.text(x, y, s, f, color, a, alpha);
}

}  // namespace

// --- Weapon pictures, 16 x 14 pixels around x, y --------------------------------------

void draw_weapon(Canvas& c, Weapon w, float x, float y, float a) {
  const auto dot = [&](float dx, float dy, float r, Color k = kText) { c.circle(x + dx, y + dy, r, k, a); };
  const auto line = [&](float x0, float y0, float x1, float y1, float width = 1.3f, Color k = kText) {
    c.line(x + x0, y + y0, x + x1, y + y1, width, k, a);
  };
  switch (w) {
    case Weapon::Popper: dot(0, 0, 3.6f); break;
    case Weapon::Thumper: dot(0, 0, 6, kGold), dot(0, 0, 3.4f, kPlayer[0]); break;
    case Weapon::Triplet: dot(-5, 2, 2.2f), dot(0, -3, 2.2f), dot(5, 2, 2.2f); break;
    case Weapon::Hail:
      line(-6, -5, 0, -6), line(0, -6, 6, -5);
      dot(-6, 1, 1.4f), dot(-2, 4, 1.4f), dot(2, 1, 1.4f), dot(6, 4, 1.4f);
      break;
    case Weapon::Skipper:
      line(-7, 4, -4, -3), line(-4, -3, -1, 4), line(-1, 4, 2, -1), line(2, -1, 4, 4);
      dot(6, 2, 1.8f);
      break;
    case Weapon::Roller: line(-7, -3, 7, 5, 1.5f, kGrassy), dot(-1, -3.2f, 2.6f); break;
    case Weapon::Mole:
      line(-7, -1, 7, -1, 1.5f, kGrassy), line(0, -6, 0, 5), line(-3, 2, 0, 5.5f), line(0, 5.5f, 3, 2);
      break;
    case Weapon::Mudpie: {
      const Canvas::Point p[] = {{x - 7, y + 5}, {x, y - 5}, {x + 7, y + 5}};
      c.convex(p, 3, kDirt, a);
      break;
    }
    case Weapon::Scoop:
      line(-7, -2, -4, -2, 2, kDirt), line(-4, -2, -3, 3, 2, kDirt), line(-3, 3, 3, 3, 2, kDirt);
      line(3, 3, 4, -2, 2, kDirt), line(4, -2, 7, -2, 2, kDirt);
      break;
    case Weapon::Magnet:
      line(-4, -4, -4, 1, 2.6f, 0xF0606E), line(-4, 1, 0, 4.5f, 2.6f, 0xF0606E);
      line(0, 4.5f, 4, 1, 2.6f, 0xF0606E), line(4, 1, 4, -4, 2.6f, 0xF0606E);
      line(-4, -5, -4, -4, 2.6f), line(4, -5, 4, -4, 2.6f);
      break;
    case Weapon::Ruler: line(-7, 4, 7, -4, 2, 0x78FFDC); break;
    case Weapon::Shove: line(-6, 0, 5, 0, 2), line(1, -4, 5.5f, 0, 2), line(5.5f, 0, 1, 4, 2); break;
    case Weapon::Fizz:
      dot(-5, 3, 2, kPlayer[0]), dot(0, 3, 3, kPlayer[0]), dot(5, 3, 2, kPlayer[0]), dot(0, -2, 2, kGold);
      break;
    case Weapon::Stilts: line(0, -2, 0, 6, 4, kDirt), line(-6, -3, 6, -3, 2); break;
    case Weapon::Popcorn:
      for (const auto& p : {std::pair{-5, 3}, {-2, -3}, {2, 3}, {5, -2}}) {
        dot(static_cast<float>(p.first), static_cast<float>(p.second), 1.9f, 0xFFF4CD);
      }
      break;
    case Weapon::Echo: c.ring(x, y, 6, 1.2f, kText, a), c.ring(x, y, 3, 1.3f, kGold, a); break;
    case Weapon::Zipper:
      for (int i = -6; i <= 6; i += 4) dot(static_cast<float>(i), 1, 1.8f, kGold);
      break;
    case Weapon::Flatten:
      line(-7, 4, 7, 4, 2, kGrassy), line(0, -6, 0, 1), line(-3, -2, 0, 1), line(0, 1, 3, -2);
      break;
    case Weapon::Swap: line(-6, -4, 6, 4, 1.3f, kPlayer[0]), line(-6, 4, 6, -4, 1.3f, kPlayer[1]), dot(0, 0, 2, kGold); break;
    case Weapon::Jackpot: c.ring(x, y, 6, 1.4f, kGold, a), dot(0, 0, 1.9f, kGold); break;
  }
}

// --- Landscape -------------------------------------------------------------------------

void View::paint_sky(uint32_t which) {
  const Theme& t = kThemes[which % std::size(kThemes)];
  std::mt19937 r(which * 77 + 5);
  const auto any = [&r](float a, float b) { return std::uniform_real_distribution<float>(a, b)(r); };
  grass_ = t.grass, grass_dark_ = t.grass_dark, soil_ = t.soil[0];
  for (int y = 0; y < kScreenH; ++y) {
    const float f = static_cast<float>(y) / 135.0f;
    sky_.rect(0, y, kScreenW, 1, f < 0.55f ? mix(t.top, t.middle, f / 0.55f) : mix(t.middle, t.bottom, (f - 0.55f) / 0.4f));
  }
  if (t.stars) {
    for (int i = 0; i < 46; ++i) sky_.circle(any(0, kScreenW), any(0, 78), any(0.3f, 0.75f), 0xFFFFFF, any(0.35f, 0.9f));
  }
  sky_.glow(t.sun_x, t.sun_y, 0, 0, t.sun_r, 34, t.sun, 0.35f);
  sky_.circle(t.sun_x, t.sun_y, t.sun_r, t.sun);
  for (int layer = 0; layer < 2; ++layer) {
    const float base = layer ? 104 : 90, amp = layer ? 9 : 11, k = layer ? 31 : 47, phase = any(0, 6);
    for (int x = 0; x < kScreenW; ++x) {
      const float fx = static_cast<float>(x);
      const float top = base + amp * wave(fx / k, phase) + 3 * wave(fx / 9, phase * 2) * (layer ? 0.4f : 1);
      const int iy = static_cast<int>(top);
      const Color color = layer ? t.near_hill : t.far_hill;
      sky_.blend(x, iy, color, 1 - (top - static_cast<float>(iy)));
      sky_.rect(x, iy + 1, 1, kScreenH - iy, color);
    }
  }
  // The inside of the ground: wavy layers with small stones.
  Canvas earth;
  for (int x = 0; x < kScreenW; ++x) {
    const float fx = static_cast<float>(x);
    for (int y = 0; y < kScreenH; ++y) {
      const float depth = static_cast<float>(y) + 2.6f * wave(fx / 17, 1) + 1.6f * wave(fx / 41, 4);
      const float at = std::clamp((depth - 78) / 21, 0.0f, 3.999f);
      const int i = static_cast<int>(at);
      const float edge = std::clamp((at - static_cast<float>(i)) * 21 - 20, 0.0f, 1.0f);
      earth.blend(x, y, mix(t.soil[i], t.soil[i + 1], edge), 1);
    }
  }
  for (int i = 0; i < 190; ++i) {
    const float x = any(0, kScreenW), y = any(50, kScreenH), s = any(0.4f, 1.5f);
    earth.circle(x, y, s, i & 1 ? 0xFFFFFF : 0x000000, i & 1 ? 0.13f : 0.2f);
  }
  earth_.assign(earth.data(), earth.data() + static_cast<size_t>(kScreenW) * kScreenH);
}

float View::ground(float x) const {
  x = std::clamp(x, 0.0f, kWorldW - 1.001f);
  const size_t i = static_cast<size_t>(x);
  const float f = x - static_cast<float>(i);
  return shown_[i] * (1 - f) + shown_[i + 1] * f;
}

void View::landscape(Canvas& c) const {
  Color* px = c.pixels();
  for (int x = 0; x < kScreenW; ++x) {
    const float top = shown_[static_cast<size_t>(x)];
    const int iy = std::clamp(static_cast<int>(top), 0, kScreenH - 1);
    c.blend(x, iy, grass_, 1 - (top - static_cast<float>(iy)));
    for (int y = iy + 1; y < kScreenH; ++y) {
      const float depth = static_cast<float>(y) - top;
      const size_t at = static_cast<size_t>(y) * kScreenW + static_cast<size_t>(x);
      if (depth >= 6) {
        px[at] = earth_[at];
      } else if (depth >= 4.5f) {
        px[at] = mix(grass_dark_, earth_[at], (depth - 4.5f) / 1.5f);
      } else {
        px[at] = depth < 2.2f ? grass_ : mix(grass_, grass_dark_, std::min(depth - 2.2f, 1.0f));
      }
    }
  }
}

void View::tank(Canvas& c, int p, float alpha) const {
  const Body& b = body_[p];
  const float s = std::sin(b.tilt), k = std::cos(b.tilt), y0 = b.y + 1;
  const auto at = [&](float x, float y) { return Canvas::Point{b.x + x * k - y * s, y0 + x * s + y * k}; };
  const Color body = kPlayer[p], dark = mix(body, kInk, 0.45f), light = mix(body, 0xFFFFFF, 0.55f);
  const float a = b.angle * kPi / 180, reach = 14 - b.kick * 5;
  const Canvas::Point o = at(0, -9);
  const float ex = o.x + reach * std::cos(a), ey = o.y - reach * std::sin(a);
  c.line(o.x, o.y, ex, ey, 4.4f, kInk, alpha);
  c.line(o.x, o.y, ex, ey, 2.4f, light, alpha);
  const Canvas::Point track[] = {at(-10, -6), at(10, -6), at(11, -2), at(8, 1), at(-8, 1), at(-11, -2)};
  c.convex(track, 6, kInk, alpha);
  for (float x : {-6.6f, -2.2f, 2.2f, 6.6f}) {
    const Canvas::Point w = at(x, -2.2f);
    c.circle(w.x, w.y, 1.9f, 0x787E96, alpha);
  }
  const Canvas::Point dome = at(0, -9), shine = at(-1.4f, -10.6f);
  c.circle(dome.x, dome.y, 5.2f, kInk, alpha);
  const Canvas::Point hull[] = {at(-7, -9.4f), at(7, -9.4f), at(10, -5), at(-10, -5)};
  c.convex(hull, 4, body, alpha);
  const Canvas::Point skirt[] = {at(-10, -5.4f), at(10, -5.4f), at(9.6f, -4.2f), at(-9.6f, -4.2f)};
  c.convex(skirt, 4, dark, alpha);
  c.circle(dome.x, dome.y, 4.2f, body, alpha);
  c.circle(shine.x, shine.y, 1.2f, light, alpha);
}

// --- Movement ----------------------------------------------------------------------------

void View::new_match(const Game& game) {
  match_ = game.match_id();
  paint_sky(game.world().hash() >> 16);
  shown_.resize(kWorldW);
  for (int x = 0; x < kWorldW; ++x) shown_[static_cast<size_t>(x)] = static_cast<float>(game.world().ground_at(x)) / 256.0f;
  for (int p = 0; p < 2; ++p) {
    const Tank& t = game.world().tank(p);
    body_[p] = {};
    body_[p].x = static_cast<float>(t.x) / 256.0f;
    body_[p].y = static_cast<float>(t.y) / 256.0f;
    body_[p].angle = static_cast<float>(game.aim(p).angle);
    score_[p] = 0;
  }
  particles_.clear(), booms_.clear(), popups_.clear(), beams_.clear();
  shake_ = bar_ = flash_ = over_ = 0;
}

void View::burst(float x, float y, float r, bool dirt) {
  booms_.push_back({x, y, r, 0, dirt});
  const int count = std::min(static_cast<int>(r * (dirt ? 1.6f : 1.3f)), 46);
  for (int i = 0; i < count; ++i) {
    const float a = random(-kPi, 0), v = random(0.35f, 1.0f) * (40 + r * 5);
    const bool light = !dirt && i % 3 == 0;
    particles_.push_back({x + std::cos(a) * r * 0.4f, y + std::sin(a) * r * 0.4f, std::cos(a) * v, std::sin(a) * v,
                          light ? random(0.5f, 1.1f) : random(0.7f, 1.9f), random(0.45f, 1.1f), 0, light ? 130.0f : 230.0f,
                          light ? (i & 1 ? 0xFFE79A : 0xFF9A40) : mix(soil_, 0x000000, random(0, 0.35f)), light});
  }
  shake_ = std::min(shake_ + r * (dirt ? 0.05f : 0.11f), 4.0f);
}

void View::event(const Event& e) {
  const float x = static_cast<float>(e.x), y = static_cast<float>(e.y);
  switch (e.kind) {
    case Event::Kind::Fire:
      body_[e.player].kick = 1;
      booms_.push_back({x, y, 6, 0, false});
      for (int i = 0; i < 7; ++i) {
        particles_.push_back({x, y, random(-22, 22), random(-26, 6), random(1, 2.2f), random(0.3f, 0.7f), 0, -14, 0xD8D8E6, false});
      }
      break;
    case Event::Kind::Blast: burst(x, y, static_cast<float>(e.r), false); break;
    case Event::Kind::Dirt: burst(x, y, static_cast<float>(e.r) * 0.8f, true); break;
    case Event::Kind::Bounce:
      for (int i = 0; i < 8; ++i) {
        particles_.push_back({x, y, random(-45, 45), random(-60, -15), random(0.6f, 1.3f), random(0.25f, 0.5f), 0, 220, soil_, false});
      }
      break;
    case Event::Kind::Split:
      for (int i = 0; i < 12; ++i) {
        const float a = static_cast<float>(i) * kPi / 6;
        particles_.push_back({x, y, std::cos(a) * 40, std::sin(a) * 40, 0.9f, 0.35f, 0, 0, kGold, true});
      }
      break;
    case Event::Kind::Burn:
      particles_.push_back({x, y, random(-6, 6), random(-34, -16), random(1, 2), random(0.3f, 0.6f), 0, -20, 0xFF9A40, true});
      break;
    case Event::Kind::Beam:
      beams_.push_back({x, y, static_cast<float>(e.x2), static_cast<float>(e.y2), 0});
      flash_ = 0.5f;
      break;
    case Event::Kind::Points: {
      float py = y;
      for (const Popup& p : popups_) {  // stack the numbers of one volley
        if (std::fabs(p.x - x) < 26 && p.age < 0.7f) py = std::min(py, p.y - 13);
      }
      if (py < 34) py = 34;
      // Many small hits in a row become one growing number.
      if (!popups_.empty() && popups_.back().player == e.player && popups_.back().age < 0.5f &&
          std::fabs(popups_.back().x - x) < 26) {
        popups_.back().value += e.value;
        popups_.back().age = std::min(popups_.back().age, 0.1f);
      } else {
        popups_.push_back({x, py, 0, e.player, e.value});
      }
      break;
    }
    case Event::Kind::Swap:
      for (Body& b : body_) {
        booms_.push_back({b.x, b.y - 6, 13, 0, false});
        b.x = -1000;  // jump to the new place
      }
      flash_ = 0.7f;
      break;
    default: break;
  }
}

void View::update(Game& game, float dt) {
  const World& w = game.world();
  if (match_ != game.match_id()) new_match(game);
  time_ += dt;
  for (const Event& e : game.take_events()) event(e);
  if (game.paused() && !game.connected()) return;

  const float fall = 1 - std::pow(0.0004f, dt);  // dirt settles within about a third of a second
  for (int x = 0; x < kWorldW; ++x) {
    float& s = shown_[static_cast<size_t>(x)];
    s += (static_cast<float>(w.ground_at(x)) / 256.0f - s) * fall;
  }
  for (int p = 0; p < 2; ++p) {
    Body& b = body_[p];
    const float x = static_cast<float>(w.tank(p).x) / 256.0f, y = static_cast<float>(w.tank(p).y) / 256.0f;
    if (b.x < -500) b.x = x, b.y = y;
    const float step = 46 * dt;
    const bool moving = std::fabs(x - b.x) > 0.3f;
    b.x += std::clamp(x - b.x, -step, step);
    const float here = moving ? ground(b.x) : y;
    b.y += (here - b.y) * std::min(1 - std::pow(0.0001f, dt), 1.0f);
    const float tilt = std::atan2(ground(b.x + 7) - ground(b.x - 7), 14.0f);
    b.tilt += (std::clamp(tilt, -0.7f, 0.7f) - b.tilt) * std::min(dt * 12, 1.0f);
    b.angle += (static_cast<float>(game.aim(p).angle) - b.angle) * std::min(dt * 30, 1.0f);
    b.kick = std::max(b.kick - dt * 5, 0.0f);
    if (moving && random(0, 1) < 0.4f) {
      particles_.push_back({b.x + random(-8, 8), b.y, random(-10, 10), random(-22, -6), random(0.5f, 1.2f), 0.35f, 0, 120, soil_, false});
    }
    score_[p] += (static_cast<float>(w.score(p)) - score_[p]) * std::min(dt * 9, 1.0f);
  }
  for (const Shot& s : w.flying()) {
    if (!s.alive) continue;
    const float x = static_cast<float>(s.x) / 65536.0f, y = static_cast<float>(s.y) / 65536.0f;
    if (s.shape == Shape::Foam) {
      if (random(0, 1) < 0.3f) particles_.push_back({x, y, random(-5, 5), random(-26, -10), random(0.7f, 1.7f), 0.4f, 0, -12, random(0, 1) < 0.5f ? 0xFF9A40u : 0xFFD65Cu, true});
    } else {
      const bool small = s.shape == Shape::Small || s.shape == Shape::Kernel;
      particles_.push_back({x, y, 0, 0, small ? 0.7f : 1.2f, small ? 0.35f : 0.6f, 0, 0, s.shape == Shape::Drill ? soil_ : 0xFFECC4, true});
    }
  }
  for (Particle& p : particles_) {
    p.age += dt;
    p.vy += p.weight * dt;
    p.x += p.vx * dt, p.y += p.vy * dt;
    if (p.weight > 200 && p.vy > 0 && p.x >= 0 && p.x < kWorldW - 1 && p.y > ground(p.x)) p.age = p.life;
  }
  const auto old = [](auto& list, auto dead) { list.erase(std::remove_if(list.begin(), list.end(), dead), list.end()); };
  old(particles_, [](const Particle& p) { return p.age >= p.life; });
  if (particles_.size() > 500) particles_.erase(particles_.begin(), particles_.end() - 500);
  for (Boom& b : booms_) b.age += dt;
  old(booms_, [](const Boom& b) { return b.age > 0.55f; });
  for (Popup& p : popups_) p.age += dt;
  old(popups_, [](const Popup& p) { return p.age > 1.5f; });
  for (Beam& b : beams_) b.age += dt;
  old(beams_, [](const Beam& b) { return b.age > 0.45f; });
  shake_ = std::max(shake_ - dt * 9, 0.0f);
  flash_ = std::max(flash_ - dt * 2.5f, 0.0f);
  over_ = game.result() ? std::min(over_ + dt, 3.0f) : 0;
  const float want = w.phase() == Phase::Aim ? 1.0f : 0.0f;
  bar_ += (want - bar_) * std::min(dt * 10, 1.0f);
}

// --- The battle ----------------------------------------------------------------------------

void View::battle(const Game& game, Canvas& c) {
  const World& w = game.world();
  c.copy(sky_);
  for (int p = 0; p < 2; ++p) tank(c, p, 1);
  landscape(c);
  for (int p = 0; p < 2; ++p) {
    if (body_[p].y > ground(body_[p].x) + 2.5f) tank(c, p, 0.35f);  // buried: shines through the dirt
  }
  for (const Particle& p : particles_) {
    const float f = 1 - p.age / p.life;
    c.circle(p.x, p.y, p.size * (0.5f + 0.5f * f), p.color, p.light ? f : std::min(f * 2, 1.0f));
  }
  for (const Shot& s : w.flying()) {
    if (!s.alive) continue;
    const float x = static_cast<float>(s.x) / 65536.0f, y = static_cast<float>(s.y) / 65536.0f;
    const float r = s.shape == Shape::Big ? 3.4f : s.shape == Shape::Small ? 1.7f : s.shape == Shape::Kernel ? 1.5f : s.shape == Shape::Foam ? 2.1f : s.shape == Shape::Roll ? 3.2f : 2.4f;
    if (y < -3) {  // above the screen: an arrow and how high
      const float ax = std::clamp(x, 6.0f, kScreenW - 6.0f);
      const Canvas::Point arrow[] = {{ax, 27}, {ax + 4, 33}, {ax - 4, 33}};
      c.convex(arrow, 3, 0xFFFFFF, std::clamp(1.2f + y / 260, 0.35f, 1.0f));
      continue;
    }
    if (s.shape == Shape::Foam) {
      c.circle(x, y, r, 0xFF9A40), c.circle(x, y - 0.5f, r * 0.5f, 0xFFF0B0);
      continue;
    }
    c.glow(x, y, 0, 0, r, 6, 0xFFB060, 0.45f);
    c.circle(x, y, r + 1, kInk);
    c.circle(x, y, r, s.weapon == Weapon::Mudpie ? kDirt : s.weapon == Weapon::Magnet ? 0xF0606E : s.weapon == Weapon::Popcorn ? 0xFFF4CD : 0xF4F4FF);
  }
  for (const Beam& b : beams_) {
    const float f = 1 - b.age / 0.45f;
    c.line(b.x0, b.y0, b.x1, b.y1, 6 * f + 1, 0x2FE0B4, f * 0.6f);
    c.line(b.x0, b.y0, b.x1, b.y1, 2.6f * f + 0.6f, 0xEFFFFA, f);
  }
  for (const Boom& b : booms_) {
    const float t = b.age / 0.55f, grow = 1 - (1 - std::min(t * 2.6f, 1.0f)) * (1 - std::min(t * 2.6f, 1.0f)), fade = std::clamp(1.35f - t * 1.35f, 0.0f, 1.0f);
    const float r = b.r * grow;
    if (b.dirt) {
      c.circle(b.x, b.y, r, soil_, fade * 0.5f);
      continue;
    }
    c.glow(b.x, b.y, 0, 0, r * 0.7f, b.r * 1.3f + 5, 0xFF8030, fade * 0.55f);
    c.circle(b.x, b.y, r, mix(0xC43C32, 0x4A3038, t), fade * 0.85f);
    c.circle(b.x, b.y, r * (0.8f - t * 0.25f), mix(0xFF8030, 0x8A4038, t), fade);
    c.circle(b.x, b.y, r * std::max(0.56f - t * 0.6f, 0.0f), 0xFFD65C, fade);
    c.circle(b.x, b.y, r * std::max(0.32f - t * 0.6f, 0.0f), 0xFFFCE6, fade);
    c.ring(b.x, b.y, r * (1 + t * 0.6f), 1.2f, 0xFFF0C0, fade * (1 - t) * 0.7f);
  }
  if (flash_ > 0) c.rect(0, 0, kScreenW, kScreenH, 0xFFFFFF, flash_ * 0.35f);

  if (w.phase() == Phase::Aim) {
    // The first moment of the shot's path, as a hint for direction and power.
    const int p = w.turn();
    const Body& b = body_[p];
    const Aim& aim = game.aim(p);
    int32_t mx, my;
    World::muzzle(w.tank(p), aim.angle, mx, my);
    const float a = static_cast<float>(aim.angle) * kPi / 180, v = 4.35f * static_cast<float>(aim.power) / 100;
    if (std::fabs(b.x - static_cast<float>(w.tank(p).x) / 256.0f) < 1) {
      for (int i = 1; i <= 6; ++i) {
        const float t = static_cast<float>(i) * 3.4f;
        c.circle(static_cast<float>(mx) / 256 + v * std::cos(a) * t, static_cast<float>(my) / 256 - v * std::sin(a) * t + 0.0198f * t * t,
                 1.35f - 0.12f * static_cast<float>(i), 0xFFFFFF, 0.9f - 0.1f * static_cast<float>(i));
      }
    }
    const float bob = 1.5f * std::sin(time_ * 5), ty = b.y - 31 + bob;
    const Canvas::Point mark[] = {{b.x - 4, ty}, {b.x + 4, ty}, {b.x, ty + 5}};
    c.convex(mark, 3, kPlayer[p]);
    if (game.driving()) {
      const Canvas::Point left[] = {{b.x - 20, b.y - 5}, {b.x - 14, b.y - 9}, {b.x - 14, b.y - 1}};
      const Canvas::Point right[] = {{b.x + 14, b.y - 9}, {b.x + 20, b.y - 5}, {b.x + 14, b.y - 1}};
      c.convex(left, 3, kGold), c.convex(right, 3, kGold);
    }
  }
  if (shake_ > 0.3f) c.shift(static_cast<int>(std::lround(random(-shake_, shake_))), static_cast<int>(std::lround(random(-shake_, shake_))));
  for (const Popup& p : popups_) {
    const float a = std::clamp((1.5f - p.age) * 2.5f, 0.0f, 1.0f);
    shadow_text(c, std::clamp(p.x, 20.0f, 300.0f), p.y - std::min(p.age, 0.4f) * 22, "+" + std::to_string(p.value), kMedium, mix(kPlayer[p.player], 0xFFFFFF, 0.6f), Align::Center, a);
  }
}

void View::hud(const Game& game, Canvas& c) const {
  const World& w = game.world();
  for (int p = 0; p < 2; ++p) {
    const float x = p ? 208 : 4;
    const bool turn = w.phase() != Phase::Over && w.turn() == p;
    panel(c, x, 4, 108, 18, 5, kPanel, turn ? kPlayer[p] : kLine, 0.92f);
    c.circle(p ? 307 : 13, 13, 3.5f, kPlayer[p]);
    const bool wide = text_width(game.name(p), kSmall) > 58;
    c.text(p ? 299 : 21, 9, game.name(p), wide ? kTiny : kSmall, kText, p ? Align::Right : Align::Left);
    const std::string score = std::to_string(static_cast<int>(std::lround(score_[p])));
    c.text(p ? 214 : 106, 9, score, kSmall, kGold, p ? Align::Left : Align::Right);
  }
  const int seconds = game.seconds_left();
  const int shot = std::min(std::min(w.shots(0), w.shots(1)) + 1, kShots);
  if (seconds >= 0) {
    const std::string s = "0:" + std::string(seconds < 10 ? "0" : "") + std::to_string(seconds);
    shadow_text(c, 160, 5, s, kMedium, seconds <= 5 && std::fmod(time_, 1.0f) < 0.5f ? 0xFF7A6B : kText, Align::Center);
    shadow_text(c, 160, 21, "Shot " + std::to_string(shot) + " of 10", kTiny, 0xEBDCF0, Align::Center);
  } else {
    shadow_text(c, 160, 8, "Shot " + std::to_string(shot) + " of 10", kSmall, kText, Align::Center);
  }
  if (game.silent()) shadow_text(c, 160, 36, "Waiting for " + game.name(game.mine(0) ? 1 : 0) + "...", kSmall, kGold, Align::Center);
}

void View::bar(const Game& game, Canvas& c) const {
  if (bar_ < 0.02f) return;
  const World& w = game.world();
  const int p = w.turn();
  const Aim& a = game.aim(p);
  const float y = 146 + 26 * (1 - bar_);
  panel(c, 4, y, 312, 21, 5, kPanel, game.mine(p) ? kLine : kPlayer[p], 0.95f);
  if (game.driving()) {
    c.text(160, y + 6, "Drive: left or right      Moves left: " + std::to_string(w.moves(p)) + "      M: back", kSmall, kText, Align::Center);
    return;
  }
  draw_weapon(c, a.weapon, 15, y + 10.5f);
  const float end = 26 + c.text(26, y + 6, info(a.weapon).name, kSmall, kText);
  c.text(std::max(end + 5, 72.0f), y + 7, std::to_string(kShots - w.shots(p)) + " left", kTiny, kDim);
  c.text(108, y + 7, "Angle", kTiny, kDim);
  const float deg = c.text(138, y + 6, std::to_string(a.angle), kSmall, kText);
  c.ring(138 + deg + 3, y + 7.5f, 1.9f, 1, kText);
  c.text(170, y + 7, "Power", kTiny, kDim);
  c.round_rect(203, y + 7, 42, 7, 3, kInk);
  c.round_rect(203, y + 7, std::max(42 * static_cast<float>(a.power) / 100, 6.0f), 7, 3, kPlayer[p]);
  c.text(249, y + 6, std::to_string(a.power), kSmall, kText);
  c.text(267, y + 7, "Moves", kTiny, kDim);
  for (int i = 0; i < kMoves; ++i) {
    c.circle(303.5f + static_cast<float>(i % 2) * 5.5f, y + 8 + static_cast<float>(i / 2) * 5.5f, 1.9f, i < w.moves(p) ? kGold : kLine);
  }
}

void View::draft(const Game& game, Canvas& c) const {
  const World& w = game.world();
  const int turn = w.turn();
  c.clear(kInk);
  c.text(8, 7, "Pick a weapon", kMedium, kText);
  const int seconds = game.seconds_left();
  c.text(312, 10, std::to_string(w.picked()) + " of 20 taken" + (seconds >= 0 ? "    " + std::to_string(seconds) + " s" : ""), kTiny, kDim, Align::Right);
  for (int i = 0; i < kWeapons; ++i) {
    const Weapon weapon = static_cast<Weapon>(i);
    const float x = 6 + static_cast<float>(i % 5) * 62, y = 26 + static_cast<float>(i / 5) * 28;
    const int owner = w.owner(weapon);
    const bool on = i == game.cursor() && game.mine(turn) && !game.picks_itself();
    const Color fill = owner >= 0 ? mix(kPlayer[owner], kInk, 0.72f) : on ? 0x343C70 : kPanel;
    panel(c, x, y, 60, 26, 4, fill, on ? kGold : owner >= 0 ? mix(kPlayer[owner], kInk, 0.25f) : kLine);
    const float alpha = owner >= 0 ? 0.6f : 1;
    const bool wide = text_width(info(weapon).name, kTiny) > 38;
    draw_weapon(c, weapon, x + (wide ? 9 : 11), y + 13, alpha);
    c.text(x + (wide ? 16.5f : 20), y + 9, info(weapon).name, kTiny, kText, Align::Left, alpha);
  }
  if (game.picks_itself()) {
    c.text(8, 143, "The game picks your weapons.", kSmall, kGold);
    c.circle(11, 161, 3, kPlayer[turn]);
    c.text(18, 157, game.name(turn), kTiny, kText);
    return;
  }
  const WeaponInfo& at = info(static_cast<Weapon>(game.cursor() % kWeapons));
  const float end = c.text(8, 143, at.name, kSmall, kGold);
  c.text(14 + end, 143, at.text, kSmall, kText);
  c.circle(11, 161, 3, kPlayer[turn]);
  c.text(18, 157, game.name(turn) + (game.mine(turn) ? ": your pick" : " picks..."), kTiny, kText);
  c.text(312, 157, "Enter takes    A picks the rest", kTiny, kDim, Align::Right);
}

void View::result(const Game& game, Canvas& c) const {
  const float in = std::clamp((over_ - 0.6f) * 3, 0.0f, 1.0f);
  if (in <= 0) return;
  const World& w = game.world();
  c.rect(0, 0, kScreenW, kScreenH, kInk, 0.5f * in);
  const float y = 12 + 30 * (1 - in) * (1 - in);
  panel(c, 42, y, 236, 146, 8, kPanel, kLine, 0.97f);
  const int win = game.winner();
  c.text(160, y + 9, win < 0 ? "A draw" : game.name(win) + " wins", kMedium, win < 0 ? kText : kPlayer[win], Align::Center);
  for (int p = 0; p < 2; ++p) c.text(p ? 210 : 110, y + 31, std::to_string(w.score(p)), kLarge, kText, Align::Center);
  c.text(160, y + 38, "to", kSmall, kDim, Align::Center);
  int most = 30;
  for (int p = 0; p < 2; ++p) {
    for (int n = 0; n < kShots; ++n) most = std::max(most, std::abs(w.shot_points(p, n)));
  }
  const float base = y + 107;
  for (int n = 0; n < kShots; ++n) {
    for (int p = 0; p < 2; ++p) {
      const float x = 66 + static_cast<float>(n) * 19 + static_cast<float>(p) * 8;
      const float h = std::max(44 * static_cast<float>(w.shot_points(p, n)) / static_cast<float>(most), 0.0f) * std::clamp(over_ * 2 - 1.6f, 0.0f, 1.0f);
      if (h > 0.5f) c.round_rect(x, base - h, 7, h, 1, kPlayer[p]);
    }
  }
  c.rect(62, static_cast<int>(base), 196, 1, kLine);
  c.text(160, base + 5, "Points per shot", kTiny, kDim, Align::Center);
  const bool waits = game.mode() == Mode::Client || game.gone();
  const std::string again = game.gone() ? game.name(game.mine(0) ? 1 : 0) + " left" : waits ? "Host decides" : "Rematch";
  button(c, 60, y + 124, 96, again, game.cursor() == 0 && !waits);
  button(c, 164, y + 124, 96, "Menu", game.cursor() == 1 || waits);
}

void View::pause(const Game& game, Canvas& c) const {
  c.rect(0, 0, kScreenW, kScreenH, kInk, 0.55f);
  panel(c, 95, 32, 130, 106, 8, kPanel, kLine, 0.97f);
  c.text(160, 42, game.connected() ? "Menu" : "Paused", kMedium, kText, Align::Center);
  const std::string items[] = {"Go on", game.settings().sound ? "Sound: on" : "Sound: off", "Leave the match"};
  for (int i = 0; i < 3; ++i) button(c, 105, 63 + static_cast<float>(i) * 22, 110, items[i], i == game.pause_item());
  if (game.connected()) c.text(160, 143, "The clock keeps running", kTiny, kText, Align::Center);
}

// --- Menus -----------------------------------------------------------------------------------

void View::menu(const Game& game, Canvas& c) const {
  const bool level = game.screen() == Screen::Level;
  shadow_text(c, 16, 12, "Dirt", kLarge, kPlayer[0], Align::Left);
  shadow_text(c, 16 + text_width("Dirt ", kLarge), 12, "Duel", kLarge, kPlayer[1], Align::Left);
  const int items = level ? 3 : Game::kMenuItems;
  const float h = level ? 17 : 15, top = level ? 76 : 41;
  panel(c, 10, top, 186, static_cast<float>(items) * h + 6, 7, kPanel, kLine, 0.9f);
  static const char* const kLevels[] = {"Easy", "Normal", "Hard"};
  if (level) shadow_text(c, 16, 58, "How good is the computer?", kSmall, kText, Align::Left);
  for (int i = 0; i < items; ++i) {
    const float y = top + 3 + static_cast<float>(i) * h;
    const bool on = i == game.cursor();
    if (on) c.round_rect(13, y, 180, h, 5, kPlayer[0]);
    c.text(20, y + (level ? 4 : 3), level ? kLevels[i] : game.menu_item(i), kSmall, on ? kInk : kText);
  }
  if (!game.message().empty()) {
    const float width = text_width(game.message(), kSmall) + 20;
    panel(c, 160 - width / 2, 146, width, 19, 6, 0x4A2030, 0xFF7A6B, 0.97f);
    c.text(160, 151, game.message(), kSmall, kText, Align::Center);
  }
}

void View::lobby(const Game& game, Canvas& c) const {
  const bool host = game.mode() == Mode::Host;
  const NetStatus& n = game.net_status();
  panel(c, 24, 22, 272, 126, 8, kPanel, kLine, 0.95f);
  c.text(160, 33, host ? "Host a match" : "Join a match", kMedium, kText, Align::Center);
  c.text(160, 55, n.connected ? "Network: " + n.link : "No network. Connect to Wi-Fi in the settings first.", kTiny, n.connected ? kDim : 0xFF9A8B, Align::Center);
  if (game.connected()) {
    for (int p = 0; p < 2; ++p) {
      const float x = p ? 172 : 38;
      panel(c, x, 74, 110, 24, 6, mix(kPlayer[p], kInk, 0.72f), kPlayer[p]);
      c.text(x + 55, 82, game.name(p), kSmall, kText, Align::Center);
    }
    if (host) button(c, 105, 108, 110, "Start", true);
    else c.text(160, 112, "Waiting for " + game.name(0) + " to start", kSmall, kText, Align::Center);
  } else {
    const std::string who = host ? "Waiting for the other player" : "Looking for a host";
    c.text(160, 78, who, kSmall, kText, Align::Center);
    for (int i = 0; i < 3; ++i) {
      const float f = 0.5f + 0.5f * std::sin(time_ * 5 - static_cast<float>(i) * 0.9f);
      c.circle(148 + static_cast<float>(i) * 12, 99, 2 + 1.4f * f, mix(kLine, kGold, f));
    }
    c.text(160, 114, host ? "On the other Zero, choose \"Join over Wi-Fi\"" : "On the other Zero, choose \"Host over Wi-Fi\"", kTiny, kDim, Align::Center);
  }
  c.text(160, 133, game.message().empty() ? "Both must be on the same network.    Esc: back" : game.message(), kTiny, game.message().empty() ? kDim : kGold, Align::Center);
}

void View::help(Canvas& c) const {
  panel(c, 8, 6, 304, 158, 8, kPanel, kLine, 0.96f);
  c.text(18, 15, "How to play", kMedium, kText);
  const char* const lines[] = {"Take turns to pick 10 weapons, or press A for a quick pick.",
                               "Hits score more the closer they land. Tanks never break.",
                               "Hit yourself, and the other player gets the points."};
  for (int i = 0; i < 3; ++i) c.text(18, 36 + static_cast<float>(i) * 13, lines[i], kTiny, kText);
  const char* const keys[][2] = {{"Left / Right", "turn the barrel"}, {"Up / Down", "power"}, {"Tab, or Q / E", "change the weapon"},
                                 {"M", "drive, 4 times per match"}, {"Enter", "fire"}, {"Esc", "pause"}};
  for (int i = 0; i < 6; ++i) {
    const float y = 78 + static_cast<float>(i) * 13;
    c.text(18, y, keys[i][0], kTiny, kGold);
    c.text(100, y, keys[i][1], kTiny, kText);
  }
  c.text(302, 78, "arrows without fn:", kTiny, kDim, Align::Right);
  c.text(302, 91, "F X Z C", kTiny, kDim, Align::Right);
}

void View::draw(const Game& game, Canvas& c) {
  if (game.screen() == Screen::Match) {
    if (game.world().phase() == Phase::Draft) {
      draft(game, c);
    } else {
      battle(game, c);
      if (!game.result() || over_ < 0.6f) hud(game, c);
      bar(game, c);
      if (game.result()) result(game, c);
    }
    if (game.paused()) pause(game, c);
    return;
  }
  battle(game, c);
  switch (game.screen()) {
    case Screen::Help: help(c); break;
    case Screen::Lobby: lobby(game, c); break;
    case Screen::Name:
      panel(c, 60, 44, 200, 80, 8, kPanel, kLine, 0.96f);
      c.text(160, 55, "Your name", kMedium, kText, Align::Center);
      c.round_rect(80, 76, 160, 20, 5, kInk);
      c.text(160, 82, game.typed() + (std::fmod(time_, 1.0f) < 0.5f ? "_" : " "), kSmall, kGold, Align::Center);
      c.text(160, 106, "Enter: save    Esc: back", kTiny, kDim, Align::Center);
      break;
    default: menu(game, c); break;
  }
}

}  // namespace dirtduel
