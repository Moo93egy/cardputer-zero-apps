// A simple stand-in for a person at the keyboard: runs at the goal, passes when pressed, shoots when close,
// runs at the ball without it. It sees what a person sees and reacts four times per second.
#pragma once
#include <algorithm>

#include "sim.h"

struct Bot {
  zk::Input held;
  int wait = 0, shooting = 0, passing = 0;
  zk::Input play(const zk::Match& m, int s) {
    using namespace zk;
    if (shooting > 0) {
      if (--shooting == 0) held.shoot = false;
      return held;
    }
    if (passing > 0) {
      if (--passing == 0) held.pass = false;
      return held;
    }
    if (--wait > 0) return held;
    wait = 12;
    const Player& p = m.pl[m.sel[s]];
    const bool mine = m.ball.owner == m.sel[s];
    float press = 99;
    for (int i = (1 - s) * kTeam; i < (1 - s) * kTeam + kTeam; ++i) press = std::min(press, len(m.pl[i].p - p.p));
    auto stick = [&](V2 d) {
      d = unit(d, {0, 0});
      held.mx = static_cast<int8_t>(d.x > .38f ? zk::kStick : d.x < -.38f ? -zk::kStick : 0);
      held.my = static_cast<int8_t>(d.y > .38f ? zk::kStick : d.y < -.38f ? -zk::kStick : 0);
    };
    held.sprint = false;
    if (m.phase == Phase::Shootout || (m.phase == Phase::Restart && m.kind == Kind::Penalty)) {
      held.my = static_cast<int8_t>(((m.kicks[0] + m.kicks[1]) % 3 - 1) * kStick);
      if (m.side == s) held.shoot = true, shooting = 20;
      return held;
    }
    const V2 goal{m.dir[s] * kHalfX, 0};
    if (mine) {
      const V2 to = goal - p.p;
      // Around whoever stands in the way
      V2 way = unit(to);
      for (int i = (1 - s) * kTeam + 1; i < (1 - s) * kTeam + kTeam; ++i) {
        const V2 o = m.pl[i].p - p.p;
        if (len(o) < 4 && dot(unit(o), way) > .6f) way = unit(way + V2{-way.y, way.x} * (o.x * way.y - o.y * way.x > 0 ? 1.f : -1.f));
      }
      stick(way);
      if (len(to) < 10.5f) {
        held.my = static_cast<int8_t>(m.pl[(1 - s) * kTeam].p.y > 0 ? -kStick : kStick);
        held.shoot = true;
        shooting = 18;
      } else if (press < 1.7f || m.phase == Phase::Restart) {
        int best = -1;
        float most = 1.5f;
        for (int i = s * kTeam + 1; i < s * kTeam + kTeam; ++i) {
          const V2 q = m.pl[i].p;
          if (i == m.sel[s] || len(q - p.p) < 3) continue;
          float open = std::min(2.5f, lane(m, p.p, q, 1 - s)) + (q.x - p.p.x) * m.dir[s] * .08f;
          if (open > most) most = open, best = i;
        }
        if (best >= 0) {
          const V2 way = m.pl[best].p - p.p;
          stick(way), held.pass = true;
          passing = 5 + static_cast<int>(std::clamp((len(way) - 7) / 15, 0.f, 1.f) * 24);  // longer for the ones far away
        }
      }
    } else {
      V2 to = ball2(m) + V2{m.ball.vx, m.ball.vy} * .3f;
      if (m.ball.owner >= 0) to = to + unit(V2{-goal.x, 0} - to) * (len(to - p.p) > 2.5f ? 1.5f : .4f);
      stick(to - p.p);
      held.sprint = len(ball2(m) - p.p) > 4;
    }
    return held;
  }
};
