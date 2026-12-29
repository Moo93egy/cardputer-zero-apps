// Even movement on the screen. The match advances in steps of 1/60 s, but the pictures come when the monitor and the
// graphics chip are ready: at 55 a second every eleventh would show two steps at once, which looks like a stumble.
// So the pictures show the match between two steps, and their times are cleared of small delays.
#pragma once

#include <algorithm>
#include <cmath>

#include "sim.h"

namespace ze {

// The match between two steps that follow each other: k = 0 is `a`, 1 is `b`. Only what is drawn on the pitch is mixed.
inline Match between(const Match& a, const Match& b, float k) {
  constexpr float kPi = 3.14159265f, kJump = 1.5f;  // metres; who moves further in one step was put there by the rules
  k = std::clamp(k, 0.f, 1.f);
  const auto mix = [k](float x, float y) { return x + (y - x) * k; };
  Match out = b;
  for (int i = 0; i < kPlayers; ++i) {
    const Player &p = a.pl[i], &q = b.pl[i];
    Player& o = out.pl[i];
    if (len(q.p - p.p) > kJump) continue;
    o.p = {mix(p.p.x, q.p.x), mix(p.p.y, q.p.y)};
    o.v = {mix(p.v.x, q.v.x), mix(p.v.y, q.v.y)};
    o.face = p.face + std::remainder(q.face - p.face, 2 * kPi) * k;
    o.turn = mix(p.turn, q.turn), o.wind = mix(p.wind, q.wind);
    if (std::fabs(q.stride - p.stride) < 1) o.stride = mix(p.stride, q.stride);
    if (q.act == p.act && q.t >= p.t) o.t = mix(p.t, q.t);
  }
  const Ball &p = a.ball, &q = b.ball;
  if (std::hypot(q.x - p.x, q.y - p.y) < kJump) out.ball.x = mix(p.x, q.x), out.ball.y = mix(p.y, q.y), out.ball.z = mix(p.z, q.z);
  return out;
}

// When the picture that is drawn next will be seen, on a monitor that shows one every `period` seconds.
class Pace {
 public:
  double next(double now, double period) {
    if (std::fabs(now - at_) > .1) return at_ = now;  // the first one, or after a stall
    const double guess = at_ + std::max(1., std::round((now - at_) / period)) * period;
    return at_ = guess + (now - guess) * .25;  // follows the real clock slowly
  }
  void reset(double now) { at_ = now; }

 private:
  double at_ = 0;
};

}  // namespace ze
