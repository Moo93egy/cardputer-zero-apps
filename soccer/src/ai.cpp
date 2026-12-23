// The computer: team-mates of a person, whole teams, goalkeepers.
#include <algorithm>

#include "angles.h"
#include "sim.h"

namespace zk {
namespace {

float reading(Level l) { return l == Level::Easy ? .7f : l == Level::Normal ? .4f : .2f; }

struct Mind {
  float think;     // seconds between decisions with the ball
  float error;     // of passes and shots
  float eager;     // 0..1: how often it presses and shoots
  float keeper;    // 0..1
  float react;     // goalkeeper, seconds
};
Mind mind(const Match& m, int s) {
  if (!m.cpu[s]) return {.3f, .8f, .8f, .68f, .19f};  // a person's team-mates
  switch (m.level[s]) {
    case Level::Easy: return {.9f, 2.1f, .1f, .4f, .27f};
    case Level::Normal: return {.72f, 1.6f, .3f, .58f, .22f};
    default: return {.45f, 1.f, .75f, .8f, .17f};
  }
}

// Places in the formation, seen from the own goal (-22) to the other (22): two defenders, a middle, two forwards.
constexpr V2 kPlaces[kTeam] = {{-21, 0}, {-11.5f, 4.6f}, {-11.5f, -4.6f}, {-2.5f, 0}, {6.5f, 6}, {6.5f, -6}};

bool attacking(const Match& m, int s) {
  const int who = m.ball.owner >= 0 ? m.ball.owner : m.ball.last;
  return who >= 0 && side_of(who) == s;
}

float b_held(const Match& m) { return m.ball.held; }

float closest_opponent(const Match& m, V2 at, int s) {
  float d = 99;
  for (int i = (1 - s) * kTeam; i < (1 - s) * kTeam + kTeam; ++i) d = std::min(d, len(m.pl[i].p - at));
  return d;
}

// The team-mate (never the goalkeeper) who gets to the ball first.
int chaser(const Match& m, int s, int skip) {
  const V2 b = ball2(m) + V2{m.ball.vx, m.ball.vy} * .35f;
  int best = -1;
  float cost = 1e9f;
  for (int i = s * kTeam + 1; i < s * kTeam + kTeam; ++i) {
    if (i == skip || m.pl[i].act == Act::Fall) continue;
    const float behind = (m.pl[i].p.x - b.x) * static_cast<float>(m.dir[s]);
    const float c = len(m.pl[i].p - b) + (behind > 0 && !attacking(m, s) ? 1.5f : 0);
    if (c < cost) cost = c, best = i;
  }
  return best;
}

}  // namespace

// Where a moving free ball can be met.
V2 meet(const Match& m, const Player& p) {
  V2 at = ball2(m), v{m.ball.vx, m.ball.vy};
  float z = m.ball.z, vz = m.ball.vz;
  for (float t = 0; t < 1.8f; t += .06f) {
    if (z < 2.2f && len(at - p.p) < 6.4f * t + .5f) break;
    at = at + v * .06f;
    v = v * (z > kBallR + .05f ? .993f : .965f);  // it only slows down on the grass
    z = std::max(kBallR, z + vz * .06f);
    vz -= kGravity * .06f;
  }
  at.x = std::clamp(at.x, -kHalfX, kHalfX);
  at.y = std::clamp(at.y, -kHalfY, kHalfY);
  return at;
}

float keeper_skill(const Match& m, int s) { return std::clamp(mind(m, s).keeper * m.stats[s].defence, 0.f, 1.f); }

V2 home(const Match& m, int i) {
  const int s = side_of(i), role = i % kTeam;
  const float d = m.dir[s];
  V2 p = kPlaces[role];
  const float bx = m.ball.x * d;
  if (m.phase == Phase::Restart) {
    const float sx = m.spot.x * d;
    const bool ours = m.side == s;
    if (m.kind == Kind::Kickoff) {
      p.x = std::min(p.x - 6, -1.2f);
      if (role == 0) p.x = -21;
      if (role == 4 && ours) p = {-1.2f, 3.5f};
    } else if (m.kind == Kind::Penalty) {
      if (role == 0) return {ours ? -21 * d : m.dir[1 - s] * (kHalfX - .3f), 0};
      p = {ours ? kHalfX - kBoxX - 1.5f : -kHalfX + kBoxX + 1.5f, (role - 3) * 2.6f + (ours ? .6f : -.6f)};
    } else if (role != 0) {
      p.x = std::clamp(p.x + sx * .55f + (ours ? 2.5f : -2.5f), -19.f, 19.5f);
      p.y = p.y * .85f + m.spot.y * .3f;
      if (m.kind == Kind::Corner) {
        if (ours && role >= 3) p = {kHalfX - 3.f - 1.7f * (role - 3), (role - 4) * 2.4f};
        if (!ours && role <= 4) p = {-kHalfX + 2.2f + .9f * role, (role - 2.5f) * 2.f};
      }
      if (m.kind == Kind::GoalKick && !ours) p.x = std::min(p.x, kHalfX - kBoxX - 3);
    }
    V2 w{p.x * d, p.y};
    if (!ours && m.kind != Kind::Kickoff && role != 0) {  // keep a distance
      const V2 off = w - m.spot;
      if (len(off) < 4) w = m.spot + unit(off, {-m.spot.x, .1f}) * 4;
    }
    w.y = std::clamp(w.y, -kHalfY + .8f, kHalfY - .8f);
    return w;
  }
  const bool attack = attacking(m, s);
  p.x += bx * .5f + (attack ? 4.f : -2.f);
  p.y = p.y * (attack ? 1.f : .72f) + m.ball.y * .32f;
  p.x = std::clamp(p.x, -19.f, 18.5f);
  p.y = std::clamp(p.y, -kHalfY + 1.2f, kHalfY - 1.2f);
  return {p.x * d, p.y};
}

V2 ai_move(Match& m, int i, bool& sprint) {
  const int s = side_of(i);
  Player& p = m.pl[i];
  const Ball& b = m.ball;
  const float d = m.dir[s];
  const int person = m.cpu[s] ? -1 : m.sel[s];
  V2 to = home(m, i);

  const Offer& offer = m.offer[s];
  if (offer.who == i && offer.t > 0 && !(b.owner < 0 && i == m.sel[s])) {
    const V2 off = offer.to - p.p;
    sprint = p.stamina > .15f && len(off) > 2;
    return unit(off) * std::min(1.f, len(off));
  }
  if (b.owner < 0) {
    const bool receiver = b.last >= 0 && side_of(b.last) == s && i == m.sel[s] && !b.shot;
    const int first = chaser(m, s, person);
    // With a person near the ball the others leave it to him.
    const bool his = person >= 0 && !m.before[s].high && (len(m.pl[person].p - ball2(m)) < 5 || pass_coming(m, s));
    // The computer needs a moment to read a pass of a person.
    const bool late = m.cpu[s] && !m.cpu[1 - s] && b.last >= 0 && side_of(b.last) != s && !b.shot && b.loose < reading(m.level[s]);
    if (receiver || (i == first && !his && !late)) {
      to = meet(m, p);
      // Under a high ball of a person the weaker levels stay on the side of their goal instead of stepping in front.
      if (m.cpu[s] && !m.cpu[1 - s] && b.last >= 0 && side_of(b.last) != s && !b.shot && b.z > 1)
        to = to + unit(V2{-d * kHalfX, 0} - to) * (m.level[s] == Level::Easy ? 1.6f : m.level[s] == Level::Normal ? .55f : .2f);
      sprint = p.stamina > .25f;
      return unit(to - p.p) * std::min(1.f, len(to - p.p) * 2 + .3f);
    }
  } else if (side_of(b.owner) != s && !is_keeper(b.owner)) {
    const Player& q = m.pl[b.owner];
    const V2 goal{-d * kHalfX, 0};
    const int first = chaser(m, s, person);
    if (i == first) {
      const float gap = len(q.p - p.p), danger = len(q.p - goal);
      // Unless the person calls for help, then both go for the ball.
      const bool helped = person >= 0 && !m.before[s].high && len(m.pl[person].p - q.p) < 4.5f;
      if (helped || (m.cpu[s] && m.level[s] == Level::Easy && danger > 14)) {
        // Hold him up: stay between him and the goal, attack only near the box.
        const float room = helped && danger > 10 ? 2.4f : m.cpu[s] ? 1.6f : .8f;
        to = q.p + unit(goal - q.p) * room;
      } else {
        to = ball2(m) + q.v * std::min(.35f, gap * .06f);
        if (gap > 3) to = to + unit(goal - q.p) * 1.2f;
      }
      sprint = gap > 2.5f && p.stamina > .2f && (!m.cpu[s] || m.level[s] != Level::Easy);
      // A slide when the ball is about to get away.
      if (m.cpu[s] && gap < 1.9f && gap > .9f && p.cool <= 0 && len(q.v) > 5 && danger < 16 &&
          rnd(m) < (m.level[s] == Level::Hard ? .5f : .3f) * kDt && dot(unit(q.v), unit(q.p - p.p)) < .75f) {
        p.face = angle_of(b.y + q.v.y * .2f - p.p.y, b.x + q.v.x * .2f - p.p.x);
        set_act(p, Act::Slide);
        p.side = 0;
        return {};
      }
      return unit(to - p.p) * std::min(1.f, len(to - p.p) * 2.5f);
    }
    // The next one covers the way to the goal.
    int cover = -1;
    float least = 1e9f;
    const V2 post = q.p + unit(goal - q.p) * std::min(4.2f, len(goal - q.p) * .5f);
    for (int j = s * kTeam + 1; j < s * kTeam + kTeam; ++j) {
      if (j == first || j == person) continue;
      if (const float c = len(m.pl[j].p - post); c < least) least = c, cover = j;
    }
    if (i == cover) {
      sprint = least > 3 && p.stamina > .3f;
      const V2 off = post - p.p;
      return unit(off) * std::min(1.f, len(off) * 1.5f);
    }
    // The others mark whoever is in their zone, goal side.
    int mark = -1;
    float close = 7;
    for (int j = (1 - s) * kTeam + 1; j < (1 - s) * kTeam + kTeam; ++j) {
      if (j == b.owner) continue;
      if (const float c = len(m.pl[j].p - to); c < close) close = c, mark = j;
    }
    if (mark >= 0) {
      const V2 guard = m.pl[mark].p + unit(goal - m.pl[mark].p) * 1.6f;
      to = to * .5f + guard * .5f;
    }
    // The two defenders keep one line, just behind the forwards, so that nobody waits alone at the goal.
    if (i % kTeam <= 2 && (!m.cpu[s] || m.level[s] != Level::Easy)) {
      float line = std::clamp(b.x * d - 6, -17.5f, -6.f);
      for (int j = (1 - s) * kTeam + 1; j < (1 - s) * kTeam + kTeam; ++j)
        if (j != b.owner) line = std::min(line, m.pl[j].p.x * d - .8f);
      to.x = d * std::max(-18.f, line);
      sprint = (p.p.x - to.x) * d > 2.5f && p.stamina > .3f;
    }
  } else if (side_of(b.owner) == s) {
    // Make space: away from opponents and out of the shadow behind them.
    const int role = i % kTeam;
    if (role >= 3) {
      const float wave = sine(m.clock * .9f + static_cast<float>(i) * 2.1f);
      to.x += d * wave * 2.2f;
      to.y += 1.8f * sine(m.clock * .7f + static_cast<float>(i) * 1.3f);
      if (role >= 4 && b.x * d > 4) to.x = d * std::min(18.f, std::max(to.x * d, b.x * d + 2.5f)), to.y *= .7f;
    }
    for (int j = (1 - s) * kTeam + 1; j < (1 - s) * kTeam + kTeam; ++j) {
      const V2 off = p.p - m.pl[j].p;
      const float l = len(off);
      if (l < 3.2f) to = to + unit(off) * ((3.2f - l) * .9f);
    }
    const V2 near = p.p - ball2(m);
    if (len(near) < 4) to = to + unit(near) * (4 - len(near));
    to.x = std::clamp(to.x, -19.f, 19.f);
    to.y = std::clamp(to.y, -kHalfY + 1, kHalfY - 1);
    sprint = role >= 4 && (to.x - p.p.x) * d > 4 && p.stamina > .5f;
  }
  const V2 off = to - p.p;
  const float l = len(off);
  return l < .35f ? V2{} : unit(off) * std::min(1.f, .25f + l * .3f);
}

void ai_with_ball(Match& m, int i, V2& want, bool& sprint) {
  const int s = side_of(i);
  Player& p = m.pl[i];
  const Mind mi = mind(m, s);
  const float d = m.dir[s];
  const V2 goal{d * kHalfX, 0};
  const V2 here = ball2(m);

  if (is_keeper(i)) {
    int best = -1;
    float score = 2.2f;
    for (int j = s * kTeam + 1; j < s * kTeam + kTeam; ++j) {
      const float free = std::min(5.f, closest_opponent(m, m.pl[j].p, s)), away = len(m.pl[j].p - here);
      const float v = free * .8f + std::min(3.f, lane(m, here, m.pl[j].p, 1 - s)) * .6f - std::fabs(away - 10) * .12f;
      if (v > score) score = v, best = j;
    }
    if (best >= 0) kick_pass(m, i, best, mi.error);
    else kick_clear(m, i, {d, rnd2(m) * .8f});
    return;
  }

  p.think -= kDt;
  if (p.think <= 0) {
    p.think = mi.think * (.7f + .6f * rnd(m));
    const float dist = len(goal - here), press = closest_opponent(m, p.p, s);
    // Shoot?
    const float open = lane(m, here, {goal.x, std::clamp(here.y, -2.f, 2.f)}, 1 - s);
    const float angle = std::fabs(goal.x - here.x) / std::max(dist, .1f);
    float shoot = (12.5f - dist) * .15f + (angle - .7f) * 1.2f + (std::min(open, 1.4f) - .7f) * .9f + rnd2(m) * .3f;
    if (dist < 5.5f) shoot += .5f;
    if (dist < 13 && shoot > 1.72f - .3f * mi.eager) {
      const Player& k = m.pl[(1 - s) * kTeam];
      const float far = k.p.y > .25f ? -1.f : k.p.y < -.25f ? 1.f : rnd(m) < .5f ? -1.f : 1.f;
      const float power = std::clamp(.3f + dist * .025f + rnd2(m) * .18f, .2f, .95f);
      const float side = rnd(m) < .8f ? far * (.65f + .35f * rnd(m)) : 0;
      kick_shot(m, i, power, side, mi.error);
      return;
    }
    // From the wing to a team-mate in front of the goal
    const float deep = (goal.x - here.x) * d;
    if (m.cpu[s] && m.level[s] != Level::Easy && std::fabs(here.y) > 5 && deep < 8 && rnd(m) < .6f) {
      for (int j = s * kTeam + 1; j < s * kTeam + kTeam; ++j) {
        const V2 q = m.pl[j].p;
        if (j == i || std::fabs(q.y) > 4.5f || (goal.x - q.x) * d > 8 || closest_opponent(m, q, s) < 1.2f) continue;
        kick_high(m, i, j, mi.error);
        return;
      }
    }
    // Pass?
    int best = -1;
    float score = 2.7f + (press > 2.5f ? 1.6f : press > 1.5f ? .8f : -.2f) - std::min(1.5f, b_held(m) * .45f);
    for (int j = s * kTeam + 1; j < s * kTeam + kTeam; ++j) {
      if (j == i || m.pl[j].act == Act::Fall) continue;
      const V2 q = m.pl[j].p;
      const float away = len(q - here);
      if (away < 3 || away > 19) continue;
      const float forward = (q.x - here.x) * d;
      const float v = forward * .11f + std::min(3.5f, closest_opponent(m, q, s)) * .42f + std::min(2.2f, lane(m, here, q, 1 - s)) * .95f -
                      std::fabs(away - 8) * .06f + (len(goal - q) < 10 ? .7f : 0) + rnd2(m) * .5f * mi.error;
      if (v > score + .75f) score = v - .75f, best = j;
    }
    if (best >= 0) {
      const V2 q = m.pl[best].p;
      const bool ahead = (q.x - here.x) * d > 3 && deep > 9 && closest_opponent(m, q + V2{d * 5, 0}, s) > 3.2f;
      if (m.cpu[s] && m.level[s] != Level::Easy && ahead && rnd(m) < .5f) kick_through(m, i, best, mi.error);
      else kick_pass(m, i, best, mi.error);
      return;
    }
    // Run: towards the goal, around opponents.
    V2 dir = unit(goal - p.p);
    if (dist > 12) dir = unit(V2{d, -p.p.y * .02f});
    float top = -1e9f;
    for (int k = -4; k <= 4; ++k) {
      const float a = k * .36f;
      const V2 w{dir.x * cosine(a) - dir.y * sine(a), dir.x * sine(a) + dir.y * cosine(a)};
      const V2 at = p.p + w * 3.f;
      float v = -std::fabs(static_cast<float>(k)) * .16f + std::min(3.f, closest_opponent(m, at, s)) * .55f +
                std::min(1.6f, lane(m, p.p, at, 1 - s)) * .6f;
      if (std::fabs(at.y) > kHalfY - 1) v -= 2;
      if (std::fabs(at.x) > kHalfX - 1) v -= 2;
      if (v > top) top = v, p.plan = w;
    }
  }
  want = p.plan;
  if (len(want) < .1f) want = {d, 0};
  sprint = p.stamina > .3f && closest_opponent(m, p.p + want * 2.5f, s) > 2.4f;
}

V2 ai_keeper(Match& m, int i) {
  const int s = side_of(i);
  Player& p = m.pl[i];
  const Ball& b = m.ball;
  const Mind mi = mind(m, s);
  const float d = m.dir[s], gx = -d * kHalfX;
  // A shot on its way
  if (b.owner < 0 && b.vx * d < -4 && b.loose > mi.react) {
    const float line = p.p.x + d * .2f, t = (line - b.x) / b.vx;
    const float at_goal = (gx - b.x) / b.vx;
    const float y = b.y + b.vy * t, goal_y = b.y + b.vy * at_goal;
    if (t > 0 && t < 1.3f && std::fabs(goal_y) < kGoalY + .9f) {
      const float dy = y - p.p.y;
      if (b.shot && b.z + b.vz * t - 7.5f * t * t > 2.5f && std::fabs(gx - p.p.x) > .35f)  // over him: back to the line
        return unit(V2{gx + d * .2f - p.p.x, goal_y - p.p.y}) * (1.8f + 1.8f * mi.keeper);
      if (t < .4f && std::fabs(dy) > .62f && std::fabs(dy) < 3.4f && b.shot) {
        set_act(p, Act::Dive);
        p.side = dy > 0 ? 1.f : -1.f;
        const float most = 4.6f + 2.6f * mi.keeper;
        const float need = (std::fabs(dy) - .9f) / std::max(.12f, t);
        p.v = {0, p.side * std::clamp(need, .8f, most)};
        p.face = d > 0 ? 0 : 3.14159265f;
        return {};
      }
      return {0, std::clamp(dy * 9, -(3.4f + 2 * mi.keeper), 3.4f + 2 * mi.keeper)};
    }
  }
  // A loose ball in the box
  const V2 at = ball2(m);
  const bool box = std::fabs(at.x - gx) < kBoxX && std::fabs(at.y) < kBoxY;
  if (b.owner < 0 && box && !b.shot && b.z < 2.5f) {
    const float mine = len(at - p.p);
    if (mine < closest_opponent(m, at, s) + .5f) return unit(at - p.p) * std::min(6.2f, mine * 8);
  }
  // Otherwise on the line between the ball and the middle of the goal, further out when an attacker comes alone.
  const V2 mid{gx, 0};
  const float away = len(at - mid);
  float out = std::clamp(.7f + (14 - away) * .16f, .6f, 1.9f);
  if (b.owner >= 0 && side_of(b.owner) != s && away < 10) {
    bool alone = true;
    for (int j = s * kTeam + 1; j < s * kTeam + kTeam; ++j) alone = alone && len(m.pl[j].p - mid) > away - .5f;
    if (alone) out = std::min(away - 1.6f, 4.f);
  }
  const V2 to = mid + unit(at - mid) * out;
  const V2 off{to.x - p.p.x, std::clamp(to.y, -kGoalY + .4f, kGoalY - .4f) - p.p.y};
  return unit(off) * std::min(4.6f, len(off) * 5);
}

}  // namespace zk
