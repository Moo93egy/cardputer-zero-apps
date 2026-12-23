#include "sim.h"

#include <algorithm>

#include "angles.h"

namespace zk {
namespace {

constexpr float kRun = 6.1f, kSprint = 7.8f;
constexpr float kPi = 3.14159265f;

// What was pressed just now
struct Edge {
  bool pass = false, shoot = false, high = false, through = false, change = false, aim = false;
};

bool busy(const Player& p) { return p.act == Act::Slide || p.act == Act::Fall || p.act == Act::Dive; }

void face_to(Player& p, V2 d) {
  if (len(d) > 1e-3f) p.face = angle_of(d.y, d.x);
}

void release(Match& m, int player) {
  m.ball.owner = -1;
  m.ball.last = static_cast<int8_t>(player);
  m.ball.held = m.ball.loose = 0;
  m.ball.tried = false;
  Player& p = m.pl[player];
  p.cool = .32f;
  const bool hands = p.act == Act::Hold;
  set_act(p, p.act == Act::Throw ? Act::Toss : hands || m.ball.z < .75f ? Act::Kick : m.ball.z < 1.55f ? Act::Volley : Act::Header);
  m.winding[side_of(player)] = false;
  m.events |= kEvKick;
  if (m.phase == Phase::Restart) m.phase = Phase::Play, m.timer = 0;
}

void take(Match& m, int player) {
  Ball& b = m.ball;
  if (b.owner == player) return;
  const int s = side_of(player);
  const bool chest = b.z > 1, hard = b.z > .7f || len(V2{b.vx, b.vy} - m.pl[player].v) > 5;
  if (b.last >= 0 && side_of(b.last) == s && b.last != player) ++m.received[s];
  b.owner = b.last = static_cast<int8_t>(player);
  b.held = 0;
  b.vx = b.vy = b.vz = 0;
  b.shot = false;
  m.sel[s] = static_cast<int8_t>(player);
  m.charging[s] = false;
  m.power[s] = 0;
  m.pl[player].think = .35f;
  if (is_keeper(player)) set_act(m.pl[player], Act::Hold);
  else if (hard && m.phase == Phase::Play) set_act(m.pl[player], Act::Touch), m.pl[player].side = chest ? 1 : 0;
}

void move(Player& p, V2 want, float dt, float grip = 40) {
  const V2 d = want - p.v;
  const float l = len(d), most = grip * dt;
  p.v = l <= most ? want : p.v + d * (most / l);
  p.p = p.p + p.v * dt;
  const float speed = len(p.v);
  p.stride += speed * dt * 1.75f;
  float turned = 0;
  if (speed > .5f) {
    float turn = angle_of(p.v.y, p.v.x) - p.face;
    while (turn > kPi) turn -= 2 * kPi;
    while (turn < -kPi) turn += 2 * kPi;
    turned = std::clamp(turn, -14 * dt, 14 * dt);
    p.face += turned;
  }
  p.turn += (turned / dt - p.turn) * .2f;
}

// A restart: the ball goes to `spot` and one player of `side` takes it.
void restart(Match& m, Kind kind, int side, V2 spot) {
  m.phase = Phase::Restart;
  m.kind = kind;
  m.side = static_cast<int8_t>(side);
  m.spot = spot;
  m.timer = 0;
  m.ball.owner = -1;
  m.ball.shot = false;
  m.ball.vx = m.ball.vy = m.ball.vz = 0;
  int best = side * kTeam;
  if (kind != Kind::GoalKick) {
    float close = 1e9f;
    for (int i = side * kTeam + 1; i < side * kTeam + kTeam; ++i) {
      const float d = len(m.pl[i].p - spot);
      if (d < close) close = d, best = i;
    }
    if (kind == Kind::Penalty || kind == Kind::Kickoff) best = side * kTeam + 5;
  }
  m.taker = static_cast<int8_t>(best);
  m.sel[side] = m.taker;
  for (int s = 0; s < 2; ++s) m.charging[s] = m.winding[s] = false, m.power[s] = m.buffered[s] = m.asked[s] = 0, m.offer[s] = {};
  m.aim = 9;
}

void goal(Match& m, int side) {
  ++m.score[side];
  m.events |= kEvGoal | kEvNet | kEvWhistle;
  m.phase = Phase::Goal;
  m.timer = 0;
  m.side = static_cast<int8_t>(side);
  m.scorer = m.ball.last;
  if (m.scorer < 0 || side_of(m.scorer) != side) {  // own goal or a deflection: the closest attacker celebrates
    float close = 1e9f;
    for (int i = side * kTeam + 1; i < side * kTeam + kTeam; ++i)
      if (const float d = len(m.pl[i].p - ball2(m)); d < close) close = d, m.scorer = static_cast<int8_t>(i);
  }
  for (int i = 0; i < kPlayers; ++i)
    if (!busy(m.pl[i])) set_act(m.pl[i], side_of(i) == side ? Act::Cheer : Act::Sad);
}

void kickoff(Match& m, int side) {
  restart(m, Kind::Kickoff, side, {0, 0});
}

bool shootout_over(const Match& m) {
  const int a = m.pens[0], b = m.pens[1], ka = m.kicks[0], kb = m.kicks[1];
  if (ka <= 5 && kb <= 5) return a > b + (5 - kb) || b > a + (5 - ka) || (ka == 5 && kb == 5 && a != b);
  return ka == kb && a != b;
}

void next_penalty(Match& m) {
  m.phase = Phase::Shootout;
  m.kind = Kind::Penalty;
  m.timer = 0;
  m.taken = false;
  m.side = static_cast<int8_t>(m.kicks[0] <= m.kicks[1] ? 0 : 1);
  m.dir[m.side] = 1;  // everything happens at the right goal
  m.dir[1 - m.side] = -1;
  m.taker = static_cast<int8_t>(m.side * kTeam + 5 - m.kicks[m.side] % 5);
  m.sel[m.side] = m.taker;
  m.sel[1 - m.side] = static_cast<int8_t>((1 - m.side) * kTeam);
  m.spot = {kHalfX - kSpot, 0};
  m.ball = Ball{};
  m.ball.x = m.spot.x;
  m.ball.last = m.taker;
  m.aim = 9;
  for (int s = 0; s < 2; ++s) m.charging[s] = m.winding[s] = false, m.power[s] = m.buffered[s] = m.asked[s] = 0, m.offer[s] = {};
  for (int i = 0; i < kPlayers; ++i) {
    Player& p = m.pl[i];
    const V2 old = p.p;
    p = Player{};
    p.stride = static_cast<float>(i);
    p.p = {7.5f, (i % kTeam - 3) * 1.3f + (side_of(i) ? 5.5f : -5.5f)};
    if (is_keeper(i) && side_of(i) == m.side) p.p = {15.f, 11.f};
    (void)old;
  }
  m.pl[m.taker].p = m.spot - V2{2.2f, .5f};
  m.pl[(1 - m.side) * kTeam].p = {kHalfX - .3f, 0};
  m.pl[(1 - m.side) * kTeam].face = kPi;
}

void end_of_half(Match& m) {
  m.events |= kEvWhistle;
  m.timer = 0;
  m.ball.owner = -1;
  m.ball.shot = false;
  if (m.half == 0) {
    m.phase = Phase::HalfTime;
  } else if (m.score[0] != m.score[1] || m.draws) {
    m.phase = Phase::FullTime;
    m.events |= kEvEnd;
    if (m.score[0] == m.score[1]) return;
    for (int i = 0; i < kPlayers; ++i) set_act(m.pl[i], m.score[side_of(i)] > m.score[1 - side_of(i)] ? Act::Cheer : Act::Sad);
  } else if (m.half == 1) {
    m.phase = Phase::HalfTime;  // then the golden goal
  } else {
    next_penalty(m);
  }
}

// The free ball: flight, bounce, goal frame, net.
void fly(Match& m) {
  Ball& b = m.ball;
  b.loose += kDt;
  const float x0 = b.x, y0 = b.y, z0 = b.z;
  b.x += b.vx * kDt;
  b.y += b.vy * kDt;
  b.z += b.vz * kDt;
  if (b.z > kBallR + .01f || b.vz > 0) {
    b.vz -= kGravity * kDt;
    b.vx *= 1 - .12f * kDt;
    b.vy *= 1 - .12f * kDt;
  } else {
    const float s = len(V2{b.vx, b.vy}), k = s > 0 ? std::max(0.f, s - (1.3f + .5f * s) * kDt) / s : 0;
    b.vx *= k;
    b.vy *= k;
  }
  if (b.z < kBallR) {
    b.z = kBallR;
    if (b.vz < -2.2f) {
      if (b.vz < -4) m.events |= kEvBounce;
      b.vz *= -.55f;
      b.vx *= .86f;
      b.vy *= .86f;
    } else {
      b.vz = 0;
    }
  }
  for (int e = -1; e <= 1; e += 2) {
    const float g = e * kHalfX;
    // Posts and bar, as the ball crosses their plane.
    if ((x0 - g) * (b.x - g) <= 0 && x0 != b.x) {
      const float k = (g - x0) / (b.x - x0), y = y0 + (b.y - y0) * k, z = z0 + (b.z - z0) * k;
      const float r = kBallR + .06f;
      const bool post = std::fabs(std::fabs(y) - kGoalY) < r && z < kGoalZ + r;
      const bool bar = std::fabs(z - kGoalZ) < r && std::fabs(y) < kGoalY + r;
      if ((post || bar) && b.vx * e > 0) {
        b.x = g - e * .05f;
        b.vx *= -.55f;
        if (post) b.vy = (y - (y > 0 ? kGoalY : -kGoalY)) * 14 + b.vy * .5f;
        if (bar) b.vz = (z - kGoalZ) * 14;
        m.events |= kEvPost;
        b.shot = false;
      }
    }
    // Behind the line and between the posts: the net holds it.
    const float in = (b.x - g) * e;
    if (in > 0 && in < kGoalDeep + 1 && std::fabs(b.y) < kGoalY + .3f && b.z < kGoalZ + .3f && (x0 - g) * e < kGoalDeep) {
      const float deep = kGoalDeep - .9f * std::min(1.f, b.z / kGoalZ) - .15f;
      if (in > deep) b.x = g + e * deep, b.vx *= -.08f, b.vy *= .3f;
      if (std::fabs(b.y) > kGoalY - .2f) b.y = std::copysign(kGoalY - .2f, b.y), b.vy *= -.1f;
      if (b.z > kGoalZ - .2f) b.z = kGoalZ - .2f, b.vz = std::min(b.vz, 0.f);
    }
  }
}

bool in_goal(const Ball& b, int e) {
  return (b.x - e * kHalfX) * e > kBallR && std::fabs(b.y) < kGoalY && b.z < kGoalZ;
}

// Out of play or in the goal.
void check_lines(Match& m) {
  const Ball& b = m.ball;
  const int last = b.last < 0 ? 0 : side_of(b.last);
  for (int e = -1; e <= 1; e += 2) {
    if ((b.x - e * kHalfX) * e <= kBallR) continue;
    const int attacker = m.dir[0] == e ? 0 : 1;
    if (in_goal(b, e)) {
      goal(m, attacker);
    } else if (last == attacker) {
      if (b.shot) m.events |= kEvMiss;
      restart(m, Kind::GoalKick, 1 - attacker, {e * (kHalfX - 3.2f), b.y > 0 ? 2.f : -2.f});
      m.events |= kEvWhistle;
    } else {
      restart(m, Kind::Corner, attacker, {e * (kHalfX - .3f), std::copysign(kHalfY - .3f, b.y)});
      m.events |= kEvWhistle;
    }
    return;
  }
  if (std::fabs(b.y) > kHalfY + kBallR && b.y * b.vy >= 0) {
    restart(m, Kind::Throw, 1 - last, {std::clamp(b.x, -kHalfX + 1, kHalfX - 1), std::copysign(kHalfY + .15f, b.y)});
    m.events |= kEvWhistle;
  }
}

void foul(Match& m, int by, int on) {
  const int s = side_of(on);
  ++m.fouls[1 - s];
  (void)by;
  const V2 at = m.pl[on].p;
  m.events |= kEvFoul | kEvWhistle;
  const float gx = m.dir[s] * kHalfX;
  if (std::fabs(gx - at.x) < kBoxX && std::fabs(at.y) < kBoxY) {
    restart(m, Kind::Penalty, s, {gx - m.dir[s] * kSpot, 0});
  } else {
    restart(m, Kind::FreeKick, s, {std::clamp(at.x, -kHalfX + 1, kHalfX - 1), std::clamp(at.y, -kHalfY + 1, kHalfY - 1)});
  }
}

// Who gets a free ball, who wins it from its owner.
void contests(Match& m) {
  Ball& b = m.ball;
  if (b.owner < 0) {
    int best = -1;
    float close = 9;
    for (int i = 0; i < kPlayers; ++i) {
      const Player& p = m.pl[i];
      if (busy(p) || p.cool > 0) continue;
      if (is_keeper(i)) continue;  // goalkeepers: keeper_touch()
      const float d = len(p.p + V2{cosine(p.face), sine(p.face)} * .25f - ball2(m));
      float reach = b.z < 1.3f ? .72f : b.z < 2.35f ? .5f : 0;
      // The computer does not cut out every pass of a person.
      const int s = side_of(i);
      if (b.last >= 0 && side_of(b.last) != s && !m.cpu[1 - s] && !b.shot && b.loose < .1f) continue;  // past the one who presses the kicker
      if (m.cpu[s] && !m.cpu[1 - s] && !b.shot && b.last >= 0 && side_of(b.last) != s && b.loose < 2) reach *= m.level[s] == Level::Easy ? .45f : m.level[s] == Level::Normal ? .75f : .85f;
      if (d < reach && d < close) close = d, best = i;
    }
    if (best < 0) return;
    const float fast = len(V2{b.vx, b.vy});
    const bool opponent = b.last >= 0 && side_of(b.last) != side_of(best);
    if (b.shot && fast > 13 && opponent) {  // a block
      b.vx *= -.25f + .3f * rnd2(m);
      b.vy = b.vy * .3f + rnd2(m) * 6;
      b.vz = 1 + 3 * rnd(m);
      b.last = static_cast<int8_t>(best);
      b.shot = false;
      m.pl[best].cool = .25f;
      m.events |= kEvKick;
      return;
    }
    if (b.shot && !opponent && fast > 13) return;  // team-mates let a shot pass
    const int s = side_of(best);
    if (m.buffered[s] > 0 && !m.cpu[s]) {  // first-time shot or header
      const float power = std::max(.35f, m.power[s]);
      m.sel[s] = static_cast<int8_t>(best);
      kick_shot(m, best, power, aim_of(m.before[s]), 1.2f);
      return;
    }
    if (opponent) ++m.steals[s];
    take(m, best);
    return;
  }

  const int o = b.owner, os = side_of(o);
  if (is_keeper(o) || m.phase != Phase::Play) return;
  // While the key of a pass is down the ball is as good as gone: waiting for the release must not cost it.
  const bool kicking = m.winding[os] && m.hold[os] < .3f;
  for (int i = (1 - os) * kTeam + 1; i < (1 - os) * kTeam + kTeam; ++i) {
    const Player& p = m.pl[i];
    if (busy(p) || p.cool > 0 || b.held < (m.cpu[os] ? .25f : .5f) || kicking) continue;  // time to bring it under control
    const bool active = i == m.sel[1 - os];
    const bool stands = active && !m.cpu[1 - os] && m.before[1 - os].close;  // facing him instead of running past
    if (len(p.p - ball2(m)) > (stands ? .8f : .68f)) continue;
    const Player& q = m.pl[o];
    const bool covers = o == m.sel[os] && !m.cpu[os] && (m.before[os].close || m.winding[os]);
    const float sprinting = len(q.v) > kRun * 1.05f ? 1.6f : 1;
    const float skill = m.cpu[1 - os] ? (m.level[1 - os] == Level::Easy ? .35f : m.level[1 - os] == Level::Normal ? .5f : .8f) : m.cpu[os] ? 1.7f : 1.f;
    const float rate = 1.15f * sprinting * skill * m.stats[1 - os].defence * (active ? 1.f : .45f) * (stands ? 1.5f : 1.f) * (covers ? .45f : 1.f);
    if (rnd(m) < rate * kDt) {
      m.pl[o].cool = .55f;
      ++m.steals[1 - os];
      m.events |= kEvSteal;
      take(m, i);
      return;
    }
  }
}

void slides(Match& m) {
  for (int i = 0; i < kPlayers; ++i) {
    Player& p = m.pl[i];
    if (p.act != Act::Slide || p.t > .5f || m.phase != Phase::Play) continue;
    Ball& b = m.ball;
    const V2 f{cosine(p.face), sine(p.face)}, foot = p.p + f * .7f;
    const int s = side_of(i);
    const bool theirs = b.owner >= 0 && side_of(b.owner) != s && !is_keeper(b.owner);
    if (b.z < .8f && len(foot - ball2(m)) < .85f && (theirs || (b.owner < 0 && b.last != i))) {
      if (theirs) {
        Player& q = m.pl[b.owner];
        q.cool = .6f;
        if (len(q.p - foot) < .9f) set_act(q, Act::Fall);
        ++m.steals[s];
      }
      b.owner = -1;
      b.last = static_cast<int8_t>(i);
      b.shot = false;
      b.loose = 0;
      b.vx = f.x * 8 + rnd2(m) * 2;
      b.vy = f.y * 8 + rnd2(m) * 2;
      b.vz = 1;
      m.events |= kEvTackle;
      p.side = 1;  // the ball first: contact afterwards is fair
      continue;
    }
    if (p.side != 0) continue;
    for (int j = (1 - s) * kTeam; j < (1 - s) * kTeam + kTeam; ++j) {
      if (busy(m.pl[j]) || len(m.pl[j].p - foot) > .55f) continue;
      set_act(m.pl[j], Act::Fall);
      p.side = 1;
      if (b.owner == j || len(ball2(m) - m.pl[j].p) < 3) {
        foul(m, i, j);
        return;
      }
    }
  }
}

void keeper_touch(Match& m, int k) {
  Ball& b = m.ball;
  Player& p = m.pl[k];
  if (b.owner >= 0 || p.cool > 0 || p.act == Act::Fall) return;
  const int s = side_of(k);
  const bool dive = p.act == Act::Dive && p.t < .75f;
  const float out = std::fabs(p.p.x + m.dir[s] * kHalfX);  // distance from the own goal line
  if (out > kBoxX + .5f) return;
  const float dx = std::fabs(b.x - p.p.x), dy = b.y - p.p.y;
  const bool body = dx < .62f && std::fabs(dy) < .62f && b.z < 2.6f;
  const float along = dy * p.side;
  const bool arms = dive && dx < .75f && along > -.4f && along < .45f + 1.3f * std::min(1.f, p.t / .28f) && b.z < 2.5f;
  if (!body && !arms) return;
  const bool own = b.last >= 0 && side_of(b.last) == s && !b.shot;
  const float fast = std::sqrt(b.vx * b.vx + b.vy * b.vy + b.vz * b.vz);
  const float skill = keeper_skill(m, s);
  if (!own && b.shot && !b.tried) {
    b.tried = true;
    if (rnd(m) > .62f + .36f * skill - (arms && !body ? .1f : 0)) p.cool = .5f;  // through the hands
    if (p.cool > 0) return;
  }
  if (b.shot) ++m.saves[s], m.events |= kEvSave;
  if (fast < 15.5f + 5 * skill || !b.shot) {
    if (m.phase == Phase::Shootout) {
      b.vx = b.vy = b.vz = 0;
      b.shot = false;
      b.last = static_cast<int8_t>(k);
    } else {
      take(m, k);
    }
  } else {
    b.vx *= -.3f;
    b.vy = b.vy * .3f + (dy >= 0 ? 1.f : -1.f) * (4 + 4 * rnd(m));
    b.vz = 2 + 3 * rnd(m);
    b.last = static_cast<int8_t>(k);
    b.shot = false;
    p.cool = .3f;
  }
}

// The player under control follows the ball. Asked for: the next best one, or the one in a direction.
void choose(Match& m, int s, bool asked, V2 way = {}) {
  if (m.ball.owner >= 0 && side_of(m.ball.owner) == s) return;
  const V2 b = ball2(m), ahead = b + V2{m.ball.vx, m.ball.vy} * .3f;
  const float goal = -m.dir[s] * kHalfX;
  int best = -1;
  float cost = 1e9f;
  for (int i = s * kTeam + 1; i < s * kTeam + kTeam; ++i) {
    if (asked && i == m.sel[s]) continue;
    float c = len(m.pl[i].p - ahead);
    if (std::fabs(m.pl[i].p.x - goal) > std::fabs(b.x - goal) + .5f) c += 2;  // behind the play
    if (busy(m.pl[i])) c += 3;
    if (len(way) > 0) {
      const V2 to = m.pl[i].p - m.pl[m.sel[s]].p;
      c = len(to) * .15f + (1 - dot(unit(to), way)) * 9;
    }
    if (c < cost) cost = c, best = i;
  }
  if (best < 0) return;
  if (asked) {
    m.sel[s] = static_cast<int8_t>(best);
    return;
  }
  const int now = m.sel[s];
  // Switch by itself only when another player is clearly closer. After a pass the receiver stays selected.
  const V2 way_there = m.pl[now].p - b;
  if (pass_coming(m, s) && !is_keeper(now) && !busy(m.pl[now]) && dot({m.ball.vx, m.ball.vy}, way_there) > 0) return;
  const float have = is_keeper(now) ? 1e9f : len(m.pl[now].p - ahead);
  if (have > cost + 3.2f) m.sel[s] = static_cast<int8_t>(best), m.settle[s] = .3f;
}

float top_speed(const Match& m, int i, bool sprint) {
  const int s = side_of(i);
  float v = (sprint ? kSprint : kRun) * m.stats[s].speed;
  if (m.ball.owner == i) v *= .89f;
  if (m.cpu[s]) v *= m.level[s] == Level::Easy ? .82f : m.level[s] == Level::Normal ? .88f : .95f;
  return v;
}

void kick(Match& m, int player, V2 way, Pass kind, float hold = kTap) {
  const int to = pick_receiver(m, player, way, kind, hold);
  if (to < 0) kick_clear(m, player, way);
  else if (kind == Pass::High) kick_high(m, player, to, .3f);
  else if (kind == Pass::Through) kick_through(m, player, to, .3f, 5 + 5 * strength(hold));
  else kick_pass(m, player, to, .25f);
  // One-two: after a short pass he runs on and can have it back.
  const int s = side_of(player);
  const V2 p = m.pl[player].p;
  if (to >= 0 && kind != Pass::High && !is_keeper(player) && m.phase == Phase::Play && p.x * m.dir[s] > -10)
    m.offer[s] = {static_cast<int8_t>(player), 1.7f, 2.4f, {m.dir[s] * std::min(18.f, p.x * m.dir[s] + 9), p.y * .85f}};
}

bool pass_key(const Input& in, Pass kind) { return kind == Pass::High ? in.high : kind == Pass::Through ? in.through : in.pass; }

// Kicks of a person: the longer the key is held, the harder the shot and the further the pass; it goes on release.
void human_ball(Match& m, int s, const Input& in, const Edge& e) {
  const int o = m.ball.owner;
  Player& p = m.pl[o];
  const V2 stick = stick_of(in);
  const V2 d = len(stick) > 0 ? unit(stick) : V2{cosine(p.face), sine(p.face)};
  const bool throwing = m.phase == Phase::Restart && m.kind == Kind::Throw;
  if (e.shoot && !throwing) m.charging[s] = true, m.winding[s] = false, m.power[s] = m.asked[s] = 0;
  if (m.charging[s]) {
    m.power[s] = std::min(1.f, m.power[s] + kDt / .7f);
    if (!in.shoot) {
      m.charging[s] = false;
      const float gx = m.dir[s] * kHalfX - p.p.x;
      if (is_keeper(o) || std::fabs(gx) > 24) {
        kick_clear(m, o, len(stick) > 0 ? d : V2{static_cast<float>(m.dir[s]), 0});
      } else if (in.change || in.close) {
        kick_chip(m, o, aim_of(in), 1);
      } else {
        kick_shot(m, o, m.power[s], aim_of(in), 1);
      }
      m.power[s] = 0;
      return;
    }
  }
  if (e.aim) kick(m, o, unit(V2{static_cast<float>(in.ax), static_cast<float>(in.ay)}), Pass::Short);
  else if (throwing && e.shoot) kick(m, o, d, Pass::Short);
  if (m.ball.owner != o) return;
  if (e.pass || e.high || e.through) {
    m.winding[s] = true, m.charging[s] = false;
    m.hold[s] = m.power[s] = m.asked[s] = 0;
    m.asked_kind[s] = e.high ? Pass::High : e.through ? Pass::Through : Pass::Short;
    m.asked_way[s] = {};
  } else if (m.asked[s] > 0 && m.phase == Phase::Play) {  // asked for on its way; the key may still be down
    m.winding[s] = true, m.asked[s] = 0;
  }
  if (!m.winding[s]) return;
  const bool down = pass_key(in, m.asked_kind[s]);
  if (down) m.hold[s] += kDt;
  if (down && m.hold[s] < kWind) return;
  kick(m, o, len(m.asked_way[s]) > 0 ? m.asked_way[s] : d, throwing ? Pass::Short : m.asked_kind[s], m.hold[s]);
}

void carry(Match& m) {
  Ball& b = m.ball;
  const Player& p = m.pl[b.owner];
  b.held += kDt;
  const V2 f{cosine(p.face), sine(p.face)};
  float ahead = .62f, z = kBallR;
  const int s = side_of(b.owner);
  const bool close = b.owner == m.sel[s] && !m.cpu[s] && m.before[s].close;
  if (p.act == Act::Hold) ahead = .48f, z = 1.25f;
  else if (p.act == Act::Throw) ahead = .1f, z = 2.75f;
  else if (close) ahead = .5f;
  else if (len(p.v) > .5f) ahead = .62f + (len(p.v) > kRun * 1.05f ? .34f : .16f) * (.5f + .5f * sine(p.stride * 1.1f));
  if (p.act != Act::Throw) ahead -= .22f * std::min(1.f, std::fabs(p.turn) / 10);  // drawn close in a turn
  const V2 at = p.p + f * ahead;
  const float k = b.held < .15f ? .35f : .7f;
  b.vx = p.v.x;  // for shadows, spin and prediction
  b.vy = p.v.y;
  b.x += (at.x - b.x) * k;
  b.y += (at.y - b.y) * k;
  b.z += (z - b.z) * (p.act == Act::Touch ? .16f : .4f);  // it drops from the chest or the thigh
}

// Who offers himself for a pass while his side has the ball.
void offers(Match& m) {
  const Ball& b = m.ball;
  for (int s = 0; s < 2; ++s) {
    Offer& f = m.offer[s];
    const int with = b.owner >= 0 ? b.owner : b.last;
    if (with < 0 || side_of(with) != s || b.owner == f.who || (f.who >= 0 && busy(m.pl[f.who]))) f.t = 0;
    f.t = std::max(0.f, f.t - kDt);
    f.rest = std::max(0.f, f.rest - kDt);
    if (f.t > 0 || f.rest > 0 || b.owner < 0 || side_of(b.owner) != s || is_keeper(b.owner) || b.held < .3f) continue;
    if (m.cpu[s] && m.level[s] != Level::Hard) continue;
    // Behind the last defender, where the way from the ball is free
    const float d = m.dir[s];
    float line = -99;
    for (int j = (1 - s) * kTeam + 1; j < (1 - s) * kTeam + kTeam; ++j) line = std::max(line, m.pl[j].p.x * d);
    if (line > 15 || b.x * d < line - 17) continue;
    float best = 1.2f;
    for (int i = s * kTeam + 3; i < s * kTeam + kTeam; ++i) {
      const V2 p = m.pl[i].p;
      if (i == b.owner || (!m.cpu[s] && i == m.sel[s]) || busy(m.pl[i]) || p.x * d < line - 6 || p.x * d < b.x * d - 1) continue;
      for (int k = -1; k <= 1; ++k) {
        const V2 to{d * std::min(18.f, std::max(line, p.x * d) + 5), std::clamp(p.y * .8f + 3.f * static_cast<float>(k), -kHalfY + 2, kHalfY - 2)};
        const float free = std::min(2.5f, lane(m, ball2(m), to, 1 - s)) - .1f * std::fabs(to.y - p.y);
        if (free > best) best = free, f.who = static_cast<int8_t>(i), f.t = 1.6f, f.to = to;
      }
    }
    f.rest = f.t > 0 ? 2.8f : .4f;
  }
}

void apart(Match& m) {
  for (int i = 0; i < kPlayers; ++i)
    for (int j = i + 1; j < kPlayers; ++j) {
      Player &a = m.pl[i], &b = m.pl[j];
      if (busy(a) || busy(b)) continue;
      const V2 d = b.p - a.p;
      const float l = len(d);
      if (l >= .72f) continue;
      const V2 push = unit(d, {0, 1}) * ((.72f - l) * .5f);
      a.p = a.p - push;
      b.p = b.p + push;
    }
}

void penalty_kick(Match& m, int keeper, float guess) {
  Player& k = m.pl[keeper];
  if (guess != 0) {
    set_act(k, Act::Dive);
    k.side = guess > 0 ? 1.f : -1.f;
    k.v = {0, k.side * 5.2f};
  }
}

// Aiming at a penalty: up or down picks the corner, hold and release shoot. The other side holds up or down to dive.
bool penalty_input(Match& m, const Input in[2], const Edge e[2]) {
  const int s = m.side, k = (1 - s) * kTeam;
  float power = -1, aim = 0;
  if (m.cpu[s]) {
    if (m.aim > 2) m.aim = static_cast<float>(static_cast<int>(rnd(m) * 3) - 1), m.pl[m.taker].think = .5f + rnd(m);
    if (m.timer > 1.3f + m.pl[m.taker].think) power = .35f + .35f * rnd(m), aim = m.aim;
  } else {
    if (e[s].shoot) m.charging[s] = true, m.power[s] = 0;
    if (m.charging[s]) {
      m.power[s] = std::min(1.f, m.power[s] + kDt / .7f);
      if (!in[s].shoot) power = m.power[s], aim = aim_of(in[s]);
    }
    if (m.timer > 9) power = .5f, aim = 0;
  }
  if (power < 0) return false;
  m.charging[s] = false;
  m.power[s] = 0;
  float guess = 0;
  if (m.cpu[1 - s]) {
    const float r = rnd(m), right = m.level[1 - s] == Level::Easy ? .2f : m.level[1 - s] == Level::Normal ? .35f : .5f;
    guess = r < right ? aim : static_cast<float>(static_cast<int>(rnd(m) * 3) - 1);
  } else {
    guess = aim_of(in[1 - s]);
  }
  m.pl[m.taker].p = m.spot - V2{m.dir[s] * .7f, 0};
  kick_shot(m, m.taker, power, aim, .6f);
  penalty_kick(m, k, guess);
  return true;
}

void step_shootout(Match& m, const Input in[2], const Edge e[2]) {
  const int s = m.side, k = (1 - s) * kTeam;
  Player& p = m.pl[m.taker];
  Player& g = m.pl[k];
  if (!m.taken) {
    const V2 to = m.spot - V2{1.6f, .4f};
    move(p, len(to - p.p) > .1f ? unit(to - p.p) * 2.5f : V2{}, kDt);
    p.face = 0;
    g.p.y = .35f * sine(m.timer * 3);
    if (m.timer > .8f && penalty_input(m, in, e)) m.taken = true, m.timer = 0;
    return;
  }
  fly(m);
  move(p, {}, kDt);
  if (g.act == Act::Dive) {
    g.p.y += g.v.y * kDt;
    g.v.y *= g.t < .3f ? 1.f : .88f;
  }
  if (m.scorer == -2) keeper_touch(m, k);
  bool done = false, scored = false;
  if (m.scorer == -2) {
    if (in_goal(m.ball, 1)) scored = done = true;
    else if (m.timer > 1.6f || !m.ball.shot || m.ball.x > kHalfX + kBallR) done = true;
    if (done) {
      m.scorer = scored ? -3 : -4;
      m.timer = 0;
      if (scored) ++m.pens[s], m.pen_log[s] = static_cast<uint8_t>(m.pen_log[s] | 1u << (m.kicks[s] % 8)), m.events |= kEvGoal | kEvNet;
      else m.events |= kEvMiss;
      if (m.kicks[s] < 255) ++m.kicks[s];
      set_act(p, scored ? Act::Cheer : Act::Sad);
    }
    return;
  }
  if (m.scorer == -3 || m.scorer == -4) {
    if (m.timer < 2) return;
    if (shootout_over(m)) {
      m.phase = Phase::FullTime;
      m.timer = 0;
      m.events |= kEvEnd | kEvWhistle;
      for (int i = 0; i < kPlayers; ++i) set_act(m.pl[i], m.pens[side_of(i)] > m.pens[1 - side_of(i)] ? Act::Cheer : Act::Sad);
    } else {
      next_penalty(m);
    }
  }
}

void step_restart(Match& m, const Input in[2], const Edge e[2]) {
  constexpr float kSetup = 1.25f;
  Ball& b = m.ball;
  const int s = m.side;
  Player& t = m.pl[m.taker];
  const V2 to_goal = unit(V2{m.dir[s] * kHalfX, 0} - m.spot);
  V2 inward = m.kind == Kind::Throw ? V2{0, m.spot.y > 0 ? -1.f : 1.f} : to_goal;
  if (m.kind == Kind::Corner) inward = unit(V2{m.dir[s] * (kHalfX - 4), 0} - m.spot);
  if (m.kind == Kind::Kickoff) inward = {static_cast<float>(-m.dir[s]), .4f};
  const V2 stand = m.spot - inward * (m.kind == Kind::Penalty ? 1.6f : m.kind == Kind::Throw ? .1f : .62f);

  const float early = m.kind == Kind::Kickoff ? 1.6f : kSetup;
  if (m.timer < early) {
    // Everybody walks into place; the ball is carried over.
    const float k = std::min(1.f, m.timer / early);
    if (m.timer > .35f) {
      b.x += (m.spot.x - b.x) * (.06f + .3f * k);
      b.y += (m.spot.y - b.y) * (.06f + .3f * k);
      b.z += (kBallR - b.z) * .2f;
    }
    for (int i = 0; i < kPlayers; ++i) {
      Player& p = m.pl[i];
      if (p.act == Act::Fall && p.t < .7f) continue;
      if (p.act != Act::Run) set_act(p, Act::Run);
      const V2 to = i == m.taker ? stand : home(m, i);
      const V2 d = to - p.p;
      const float l = len(d), left = std::max(.12f, early - m.timer);
      move(p, l > .15f ? unit(d) * std::min(i == m.taker ? 60.f : 16.f, l / left * 1.4f) : V2{}, kDt, 90);
    }
    if (m.timer + kDt >= early) {
      t.p = stand;
      t.v = {};
      face_to(t, inward);
      if (m.kind != Kind::Penalty) {
        take(m, m.taker);
        set_act(t, m.kind == Kind::Throw ? Act::Throw : Act::Run);
        t.think = m.cpu[s] ? .5f + .5f * rnd(m) : 6;
      }
      b.x = m.spot.x;
      b.y = m.spot.y;
      if (m.kind == Kind::Kickoff || m.kind == Kind::FreeKick || m.kind == Kind::Penalty) m.events |= kEvWhistle;
    }
    return;
  }

  if (m.kind == Kind::Penalty) {
    if (penalty_input(m, in, e)) m.phase = Phase::Play, m.timer = 0;
    return;
  }

  // The taker stands still and may turn; the others look for space.
  const Input& c = in[s];
  if (!m.cpu[s]) {
    const V2 stick = stick_of(c);
    if (len(stick) > 0 && (m.kind != Kind::Throw || dot(stick, inward) >= 0)) {
      face_to(t, stick);
    }
  }
  t.v = {};
  if (m.kind != Kind::Throw) t.p = m.spot - V2{cosine(t.face), sine(t.face)} * .62f;
  carry(m);
  if (t.act == Act::Run) b.x = m.spot.x, b.y = m.spot.y, b.z = kBallR;
  t.think -= kDt;
  if (!m.cpu[s]) human_ball(m, s, c, e[s]);
  if (b.owner >= 0 && t.think <= 0) {
    if (m.cpu[s] && m.kind == Kind::FreeKick && std::fabs(m.dir[s] * kHalfX - m.spot.x) < 13 && rnd(m) < .6f) {
      const float power = .55f + .25f * rnd(m);  // not in the call: compilers differ in the order of arguments
      kick_shot(m, m.taker, power, rnd(m) < .5f ? -1.f : 1.f, 1);
    } else {
      int best = -1;
      float score = -1e9f;
      for (int i = s * kTeam + 1; i < s * kTeam + kTeam; ++i) {
        if (i == m.taker) continue;
        const float d = len(m.pl[i].p - m.spot);
        const float v = std::min(3.f, lane(m, m.spot, m.pl[i].p, 1 - s)) - std::fabs(d - 8) * .2f + m.dir[s] * m.pl[i].p.x * .08f + rnd(m);
        if (v > score) score = v, best = i;
      }
      kick_pass(m, m.taker, best, 1);
    }
  }
}

}  // namespace

float rnd(Match& m) {
  uint32_t x = m.rng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  m.rng = x;
  return static_cast<float>(x >> 8) / 16777216.f;
}
float rnd2(Match& m) { return rnd(m) + rnd(m) - 1; }

float lane(const Match& m, V2 a, V2 b, int against) {
  const V2 d = b - a;
  const float l = len(d);
  float best = 99;
  for (int i = against * kTeam; i < against * kTeam + kTeam; ++i) {
    const V2 q = m.pl[i].p - a;
    const float along = std::clamp(dot(q, d) / std::max(l, .01f), 0.f, l);
    const float off = len(q - unit(d) * along);
    best = std::min(best, off + (along < .8f ? .5f : 0));
  }
  return best;
}

void kick_shot(Match& m, int player, float power, float aim, float error) {
  const int s = side_of(player);
  Player& p = m.pl[player];
  Ball& b = m.ball;
  const V2 from{b.x, b.y};
  const float gx = m.dir[s] * kHalfX;
  const float dist = std::max(1.f, len(V2{gx, 0} - from));
  float ty = aim * 2.35f;
  if (aim == 0) {  // no direction pressed: a person's shot goes past the goalkeeper by itself
    const float keeper = m.pl[(1 - s) * kTeam].p.y;
    ty = m.cpu[s] || m.phase != Phase::Play ? std::clamp(from.y * .25f, -1.2f, 1.2f) : keeper > .1f || (keeper > -.1f && from.y > 0) ? -1.7f : 1.7f;
  }
  float pressure = 0;
  for (int i = (1 - s) * kTeam + 1; i < (1 - s) * kTeam + kTeam; ++i)
    if (len(m.pl[i].p - p.p) < 1.6f) pressure = 1;
  const float wild = error * (.25f + .055f * dist + .5f * pressure + (len(p.v) > kRun * 1.05f ? .45f : 0)) / m.stats[s].shot;
  ty += rnd2(m) * wild;
  const float speed = (16.5f + 11 * power) * m.stats[s].shot;
  const float tz = .35f + 2.1f * power * power + std::max(0.f, power - .88f) * 9 + rnd2(m) * wild * .35f * (.4f + power);
  const V2 d = unit(V2{gx, ty} - from);
  const float time = len(V2{gx, ty} - from) / speed;
  release(m, player);
  b.vx = d.x * speed;
  b.vy = d.y * speed;
  b.vz = (tz - b.z) / time + .5f * kGravity * time;
  b.vz = std::min(b.vz, 9.5f);
  b.shot = true;
  face_to(p, d);
  ++m.shots[s];
  m.buffered[s] = 0;
  m.events |= kEvShot;
  if (m.phase == Phase::Shootout) m.scorer = -2;
}

void kick_pass(Match& m, int player, int to, float error) {
  const int s = side_of(player);
  Ball& b = m.ball;
  const V2 from = ball2(m);
  V2 target = m.pl[to].p;
  float d = len(target - from);
  target = target + m.pl[to].v * std::min(.8f, d / 13);
  target.x = std::clamp(target.x, -kHalfX + .5f, kHalfX - .5f);
  target.y = std::clamp(target.y, -kHalfY + .5f, kHalfY - .5f);
  d = len(target - from);
  const V2 off{rnd2(m) * error * d * .07f, rnd2(m) * error * d * .07f};
  const V2 way = unit(target + off - from);
  const bool high = b.z > 1 || (d > 8 && lane(m, from, target, 1 - s) < 1.1f);
  release(m, player);
  float speed = std::min(20.f, 6.5f + d * .8f), vz = 0;
  if (high) {
    const float time = .35f + d / 17;
    speed = d / time * .93f;
    vz = .5f * kGravity * time - std::max(0.f, b.z - 1) / time;
  }
  b.vx = way.x * speed;
  b.vy = way.y * speed;
  b.vz = vz;
  b.shot = false;
  face_to(m.pl[player], way);
  m.sel[s] = static_cast<int8_t>(to);
  m.charging[s] = false;
  m.power[s] = m.asked[s] = 0;
  ++m.passes[s];
}

// Over everybody, a little ahead of the receiver. From the wing it becomes a cross.
void kick_high(Match& m, int player, int to, float error) {
  const int s = side_of(player);
  Ball& b = m.ball;
  const Player& r = m.pl[to];
  const V2 from = ball2(m);
  float time = .75f + len(r.p - from) / 24;
  const float room = m.dir[s] * (kHalfX - 3.5f) - r.p.x;  // run on towards the goal, but not into the goalkeeper
  V2 target = r.p + r.v * (time * .7f) + V2{std::clamp(room * .3f, -2.f, 2.f), 0};
  target.x = std::clamp(target.x, -kHalfX + 1.5f, kHalfX - 1.5f);
  target.y = std::clamp(target.y, -kHalfY + 1, kHalfY - 1);
  const float d = len(target - from);
  const V2 off{rnd2(m) * error * d * .07f, rnd2(m) * error * d * .07f};
  const V2 way = unit(target + off - from);
  time = .75f + d / 24;
  release(m, player);
  const float speed = d / time * .95f;
  b.vx = way.x * speed;
  b.vy = way.y * speed;
  b.vz = .5f * kGravity * time;
  b.shot = false;
  face_to(m.pl[player], way);
  m.sel[s] = static_cast<int8_t>(to);
  m.charging[s] = false;
  m.power[s] = m.asked[s] = 0;
  ++m.passes[s];
}

// Into the space in front of the receiver, so that he and the ball meet there.
void kick_through(Match& m, int player, int to, float error, float lead) {
  const int s = side_of(player);
  Ball& b = m.ball;
  const Player& r = m.pl[to];
  const V2 from = ball2(m), goal{m.dir[s] * (kHalfX - 3), r.p.y * .45f};
  lead = std::min(lead, len(goal - r.p));
  V2 target = r.p + unit(goal - r.p, {static_cast<float>(m.dir[s]), 0}) * lead + r.v * .2f;
  target.x = std::clamp(target.x, -kHalfX + 1.5f, kHalfX - 1.5f);
  target.y = std::clamp(target.y, -kHalfY + 1, kHalfY - 1);
  const float d = len(target - from);
  const V2 off{rnd2(m) * error * d * .06f, rnd2(m) * error * d * .06f};
  const V2 way = unit(target + off - from);
  const bool high = d > 6 && lane(m, from, target, 1 - s) < 1.1f;
  float time = std::clamp(lead / 7 + .3f, d / 18, 1.6f), vz = 0;
  if (high) time = std::max(time, .55f + d / 22), vz = .5f * kGravity * time;
  release(m, player);
  const float speed = high ? d / time * .95f : std::min(21.f, d / time / (1 - .28f * time));  // it rolls out
  b.vx = way.x * speed;
  b.vy = way.y * speed;
  b.vz = vz;
  b.shot = false;
  face_to(m.pl[player], way);
  m.sel[s] = static_cast<int8_t>(to);
  m.charging[s] = false;
  m.power[s] = m.asked[s] = 0;
  m.run[s] = time + .5f;
  ++m.passes[s];
}

// Slow and high, down again just under the bar: right when the goalkeeper has come out.
void kick_chip(Match& m, int player, float aim, float error) {
  const int s = side_of(player);
  Ball& b = m.ball;
  const V2 from = ball2(m);
  const float dist = len(V2{m.dir[s] * kHalfX, 0} - from);
  const float wild = error * (.2f + .05f * dist) / m.stats[s].shot;
  const float up = rnd2(m) * wild * .5f, aside = rnd2(m) * wild;
  const V2 to{m.dir[s] * kHalfX, (aim == 0 ? from.y * .15f : aim * 1.9f) + aside};
  const float time = .62f + dist * .03f;
  const V2 way = to - from;
  release(m, player);
  b.vx = way.x / time;
  b.vy = way.y / time;
  b.vz = (kGoalZ - .6f + up - b.z) / time + .5f * kGravity * time;
  b.shot = true;
  face_to(m.pl[player], way);
  ++m.shots[s];
  m.buffered[s] = 0;
  m.events |= kEvShot;
}

void kick_clear(Match& m, int player, V2 direction) {
  Ball& b = m.ball;
  const V2 d = unit(direction);
  const float hard = 11 + 7 * m.power[side_of(player)];
  release(m, player);
  b.vx = d.x * hard;
  b.vy = d.y * hard;
  b.vz = 8;
  b.shot = false;
  face_to(m.pl[player], d);
}

int pick_receiver(const Match& m, int player, V2 direction, Pass kind, float hold) {
  const int s = side_of(player);
  const bool high = kind == Pass::High;
  const float k = strength(hold), wish = high ? 12 + 14 * k : 7 + 15 * k, strict = .35f + .4f * k;
  int best = -1;
  float cost = 1e9f;
  for (int i = s * kTeam + 1; i < s * kTeam + kTeam; ++i) {
    if (i == player || m.pl[i].act == Act::Fall) continue;
    const V2 to = m.pl[i].p + m.pl[i].v * .3f - m.pl[player].p;
    const float d = len(to), angle = std::fabs(angle_of(to.x * direction.y - to.y * direction.x, dot(to, direction)));
    if (angle > 1.15f || d < 1.5f) continue;
    // A little help: of two in the same direction, the one with a free way.
    float c = angle * 9 + std::fabs(d - wish) * strict;
    if (!high) c += 2.5f * std::max(0.f, 1.3f - lane(m, m.pl[player].p, m.pl[i].p, 1 - s));
    if (m.offer[s].who == i && m.offer[s].t > 0) c -= .8f;  // he is asking for it
    if (c < cost) cost = c, best = i;
  }
  return best;
}

void start_match(Match& m, uint32_t seed) {
  Match fresh;
  for (int s = 0; s < 2; ++s) fresh.cpu[s] = m.cpu[s], fresh.level[s] = m.level[s], fresh.stats[s] = m.stats[s];
  fresh.goal_time = m.goal_time, fresh.draws = m.draws;
  m = fresh;
  m.rng = seed ? seed : 1;
  for (int i = 0; i < 4; ++i) rnd(m);
  kickoff(m, 0);
  for (int i = 0; i < kPlayers; ++i) {
    m.pl[i].p = home(m, i);
    m.pl[i].stride = static_cast<float>(i);
    m.pl[i].face = m.dir[side_of(i)] > 0 ? 0 : kPi;
  }
}

bool pass_coming(const Match& m, int s) {
  const Ball& b = m.ball;
  return b.owner < 0 && b.last >= 0 && b.last != m.sel[s] && side_of(b.last) == s && !b.shot && b.loose < 2.2f;
}

int winner(const Match& m) {
  if (m.score[0] != m.score[1]) return m.score[0] > m.score[1] ? 0 : 1;
  if (m.pens[0] != m.pens[1]) return m.pens[0] > m.pens[1] ? 0 : 1;
  return -1;
}

void step(Match& m, const Input in[2]) {
  Edge e[2];
  for (int s = 0; s < 2; ++s) {
    const Input &now = in[s], &old = m.before[s];
    e[s] = {now.pass && !old.pass, now.shoot && !old.shoot, now.high && !old.high, now.through && !old.through, now.change && !old.change,
            (now.ax || now.ay) && !old.ax && !old.ay};
    m.before[s] = in[s];
  }
  m.timer += kDt;
  for (Player& p : m.pl) {
    p.t += kDt;
    p.cool = std::max(0.f, p.cool - kDt);
    if (p.act != Act::Kick) p.wind += -p.wind * .25f;
    if ((p.act == Act::Kick && p.t > .28f) || (p.act == Act::Volley && p.t > .34f) || (p.act == Act::Header && p.t > .42f) ||
        (p.act == Act::Toss && p.t > .3f) || (p.act == Act::Touch && p.t > .24f) || (p.act == Act::Slide && p.t > .95f) || (p.act == Act::Fall && p.t > 1.1f) ||
        (p.act == Act::Dive && p.t > 1.25f))
      set_act(p, Act::Run), p.side = 0;
  }

  switch (m.phase) {
    case Phase::Goal: {
      fly(m);
      for (int i = 0; i < kPlayers; ++i) {
        Player& p = m.pl[i];
        const bool won = side_of(i) == m.side;
        if (p.act == Act::Run) set_act(p, won ? Act::Cheer : Act::Sad);
        if (p.act == Act::Dive || p.act == Act::Fall || p.act == Act::Slide) {
          move(p, {}, kDt, 14);
          continue;
        }
        const V2 corner{m.dir[m.side] * (kHalfX - 4.5f), m.pl[m.scorer].p.y >= 0 ? kHalfY - 3.f : -kHalfY + 4.f};
        const V2 to = i == m.scorer ? corner : m.pl[m.scorer].p;
        const V2 d = to - p.p;
        const bool go = won && !is_keeper(i) && len(d) > (i == m.scorer ? .4f : 1.6f + .2f * (i % kTeam));
        move(p, go ? unit(d) * (i == m.scorer ? 5.2f : 6.f) : V2{}, kDt, 25);
      }
      apart(m);
      if (m.timer > m.goal_time) {
        if (m.half == 2) {
          m.phase = Phase::FullTime;
          m.timer = 0;
          m.events |= kEvEnd | kEvWhistle;
        } else {
          kickoff(m, 1 - m.side);
        }
      }
      return;
    }
    case Phase::HalfTime:
      for (int i = 0; i < kPlayers; ++i) {
        Player& p = m.pl[i];
        if (busy(p)) continue;
        move(p, unit(V2{0, -kHalfY} - p.p) * 2.2f, kDt);
      }
      fly(m);
      if (m.timer > 3.5f) {
        ++m.half;
        m.clock = 0;
        for (int s = 0; s < 2; ++s) m.dir[s] = static_cast<int8_t>(-m.dir[s]);
        for (int i = 0; i < kPlayers; ++i) m.pl[i].p.x = -m.pl[i].p.x, m.pl[i].stamina = 1;
        kickoff(m, m.half == 1 ? 1 : 0);
        m.ball.x = m.ball.y = 0;
      }
      return;
    case Phase::FullTime:
      for (Player& p : m.pl) move(p, {}, kDt);
      return;
    case Phase::Shootout:
      step_shootout(m, in, e);
      return;
    case Phase::Restart:
      if (m.timer >= 1.6f || (m.kind != Kind::Kickoff && m.timer >= 1.25f)) {
        for (int i = 0; i < kPlayers; ++i) {
          if (i == m.taker) continue;
          Player& p = m.pl[i];
          if (busy(p)) continue;
          bool sprint = false;
          V2 to = home(m, i);
          (void)sprint;
          const V2 d = to - p.p;
          move(p, len(d) > .3f ? unit(d) * std::min(4.5f, len(d) * 3) : V2{}, kDt);
        }
      }
      step_restart(m, in, e);
      return;
    case Phase::Play:
      break;
  }

  m.clock += kDt;
  Ball& b = m.ball;
  for (int s = 0; s < 2; ++s) {
    m.buffered[s] = std::max(0.f, m.buffered[s] - kDt);
    if (m.cpu[s]) {
      choose(m, s, false);
      continue;
    }
    const bool have = b.owner >= 0 && side_of(b.owner) == s;
    // A pass is on its way to the player under control: the key means what he does with it, not another player.
    const bool coming = pass_coming(m, s);
    m.asked[s] = have || b.owner < 0 ? std::max(0.f, m.asked[s] - kDt) : 0;
    if (!have) m.winding[s] = false;
    if (!have && m.asked[s] > 0 && pass_key(in[s], m.asked_kind[s])) m.asked[s] = .7f, m.hold[s] = std::min(kWind, m.hold[s] + kDt);
    m.run[s] = b.owner < 0 ? std::max(0.f, m.run[s] - kDt) : 0;
    m.settle[s] = std::max(0.f, m.settle[s] - kDt);
    m.pressing[s] = in[s].pass && !have ? m.pressing[s] + kDt : 0;
    const V2 way = e[s].aim ? unit(V2{static_cast<float>(in[s].ax), static_cast<float>(in[s].ay)}) : V2{};
    if (coming && (e[s].pass || e[s].high || e[s].through || e[s].aim)) {
      m.asked[s] = .7f;
      m.hold[s] = 0;
      m.asked_kind[s] = e[s].high ? Pass::High : e[s].through ? Pass::Through : Pass::Short;
      m.asked_way[s] = way;
    }
    // A tap changes the player; held on, the closest one goes for the ball.
    if (m.pressing[s] > .18f && m.pressing[s] <= .18f + kDt && b.owner >= 0) {
      int best = m.sel[s];
      for (int i = s * kTeam + 1; i < s * kTeam + kTeam; ++i)
        if (!busy(m.pl[i]) && len(m.pl[i].p - ball2(m)) < len(m.pl[best].p - ball2(m)) - (best == m.sel[s] ? 1.5f : 0)) best = i;
      m.sel[s] = static_cast<int8_t>(best);
    }
    choose(m, s, !have && (e[s].change || (!coming && (e[s].pass || e[s].aim))), way);
  }

  offers(m);

  // Moves
  for (int i = 0; i < kPlayers; ++i) {
    Player& p = m.pl[i];
    const int s = side_of(i);
    if (p.act == Act::Slide) {
      move(p, V2{cosine(p.face), sine(p.face)} * (p.t < .45f ? 9.f : 0.f), kDt, p.t < .45f ? 120.f : 26.f);
      continue;
    }
    if (p.act == Act::Fall) {
      move(p, {}, kDt, 16);
      continue;
    }
    if (p.act == Act::Dive) {
      p.p = p.p + p.v * kDt;
      if (p.t > .3f) p.v = p.v * .88f;
      continue;
    }
    V2 want;
    bool sprint = false;
    if (is_keeper(i)) {
      if (b.owner == i) {
        p.v = {};
        p.stride = 0;
        face_to(p, {static_cast<float>(m.dir[s]), 0});
        p.think -= kDt;
        continue;
      }
      want = ai_keeper(m, i);
      if (p.act == Act::Dive) continue;
      move(p, want, kDt, 60);
      if (len(want) < 3) face_to(p, ball2(m) - p.p);
      continue;
    }
    if (i == m.sel[s] && !m.cpu[s]) {
      const Input& c = in[s];
      const V2 stick = stick_of(c);
      if (len(stick) > 0) want = unit(stick) * (len(stick) > .7f ? 1.f : .5f);
      if (c.close) want = want * .7f;
      sprint = c.sprint && !c.close && p.stamina > .02f && len(stick) > .7f;
      // A through ball is taken on the run, unless somebody is close enough to get there first.
      bool on = m.run[s] > 0 && b.last != i;
      for (int j = (1 - s) * kTeam; on && len(ball2(m) - p.p) < 2.5f && j < (1 - s) * kTeam + kTeam; ++j) on = len(m.pl[j].p - p.p) > 4;
      const V2 to = b.owner >= 0 ? V2{} : on ? ball2(m) + V2{b.vx, b.vy} * .35f - p.p : meet(m, p) - p.p;
      if (pass_coming(m, s)) {
        // The receiver comes for a pass by himself. The direction still held is the one of the pass, or where to go
        // with the ball afterwards; following it would take him away from the ball.
        want = unit(to) * std::min(1.f, len(to) * 2 + .3f);
        sprint = p.stamina > .02f;
      } else if (b.owner < 0 && len(to) < 6 && (len(stick) == 0 ? b.last >= 0 && b.last != i : dot(unit(stick), unit(to)) > .5f)) {
        want = unit(to);  // a free ball: roughly towards it is enough
      } else if (m.pressing[s] > .18f && b.owner >= 0 && side_of(b.owner) != s && !is_keeper(b.owner)) {
        // Closes the opponent down, from the side of the own goal
        const V2 goal{-m.dir[s] * kHalfX, 0}, q = m.pl[b.owner].p;
        const V2 off = ball2(m) + unit(goal - q) * std::min(1.2f, len(q - p.p) * .25f) + m.pl[b.owner].v * .15f - p.p;
        want = unit(off) * std::min(1.f, len(off) * 3);
        sprint = p.stamina > .02f && (c.sprint || len(off) > 2.5f);
      } else if (m.settle[s] > 0 && len(p.v) > 1) {
        want = unit(p.v) * std::min(1.f, len(p.v) / kRun);
      }
      if (e[s].shoot && b.owner != i) {
        const float d = len(ball2(m) - p.p);
        if (b.owner >= 0 && side_of(b.owner) != s) {
          if (p.cool <= 0 && !is_keeper(b.owner) && b.held > .15f) {  // not when the shot came just too late
            // The slide helps a little with the direction.
            const V2 to = ball2(m) + V2{b.vx, b.vy} * .2f - p.p;
            const V2 f = len(stick) > 0 ? unit(stick) : V2{cosine(p.face), sine(p.face)};
            face_to(p, d < 3.5f && dot(unit(to), f) > .3f ? to : f);
            set_act(p, Act::Slide);
            p.side = 0;
            continue;
          }
        } else {
          m.buffered[s] = .9f;
          m.power[s] = 0;
        }
      }
      if (m.buffered[s] > 0 && in[s].shoot) {
        m.power[s] = std::min(1.f, m.power[s] + kDt / .7f);
        m.buffered[s] = .9f;
      }
    } else if (b.owner == i) {
      ai_with_ball(m, i, want, sprint);
      if (b.owner != i) continue;
    } else {
      want = ai_move(m, i, sprint);
      if (p.act == Act::Slide) continue;
    }
    if (sprint) p.stamina = std::max(0.f, p.stamina - kDt / 3.5f);
    else p.stamina = std::min(1.f, p.stamina + kDt / 5);
    if (p.t < .28f && (p.act == Act::Kick || p.act == Act::Volley || p.act == Act::Header)) want = want * .55f;
    move(p, want * top_speed(m, i, sprint), kDt);
    if (i == m.sel[s] && !m.cpu[s] && in[s].close && b.owner >= 0 && side_of(b.owner) != s && p.act == Act::Run) face_to(p, ball2(m) - p.p);
    p.p.x = std::clamp(p.p.x, -kHalfX - 1.2f, kHalfX + 1.2f);
    p.p.y = std::clamp(p.p.y, -kHalfY - .9f, kHalfY + .9f);
  }
  apart(m);

  // The ball
  if (b.owner >= 0) {
    const int o = b.owner, s = side_of(o);
    ++m.ball_time[s];
    carry(m);
    if (!m.cpu[s] && (o == m.sel[s])) {
      if (m.winding[s] || m.charging[s]) m.pl[o].wind += (.3f + .7f * (m.winding[s] ? m.hold[s] / kWind : m.power[s]) - m.pl[o].wind) * .4f;
      human_ball(m, s, in[s], e[s]);
      bool ignored = false;
      if (b.owner == o && is_keeper(o) && b.held > 4) ai_with_ball(m, o, m.pl[o].plan, ignored);
    } else if (is_keeper(o)) {
      bool ignored = false;
      if (b.held > 1.1f) ai_with_ball(m, o, m.pl[o].plan, ignored);
    }
    if (b.owner >= 0 && m.pl[b.owner].act == Act::Fall) {
      b.last = b.owner;
      b.owner = -1;
      b.loose = 0;
    }
  } else {
    fly(m);
  }
  slides(m);
  if (m.phase != Phase::Play) return;
  keeper_touch(m, 0);
  keeper_touch(m, kTeam);
  contests(m);
  if (m.phase != Phase::Play) return;
  check_lines(m);
  if (m.phase != Phase::Play) return;

  const float limit = m.half == 2 ? kGoldenTime : kHalfTime;
  if (m.clock >= limit && !(b.shot && b.loose < 1.2f)) end_of_half(m);
}

}  // namespace zk
