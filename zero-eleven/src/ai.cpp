// The computer: team-mates of a person, whole teams, goalkeepers.
#include <algorithm>

#include "angles.h"
#include "sim.h"

namespace ze {
namespace {

float reading(Level l) { return l == Level::Easy ? .85f : l == Level::Normal ? .4f : .2f; }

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
    case Level::Easy: return {.85f, 2.f, .35f, .42f, .27f};
    case Level::Normal: return {.6f, 1.4f, .6f, .58f, .22f};
    default: return {.42f, 1.f, .8f, .74f, .18f};
  }
}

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
    if (i == skip || m.pl[i].act == Act::Fall || is_off(m, i)) continue;
    const float behind = (m.pl[i].p.x - b.x) * static_cast<float>(m.dir[s]);
    const float c = len(m.pl[i].p - b) + (behind > 0 && !attacking(m, s) ? 1.5f : 0);
    if (c < cost) cost = c, best = i;
  }
  return best;
}

constexpr float kKeeperX = kHalfX - 1;

// Where the defence stands, how deep the team is, and how wide, seen in its own direction.
struct Shape {
  float line, length, wide;
};
Shape shape(const Match& m, int s, bool attack) {
  const float bx = m.ball.x * static_cast<float>(m.dir[s]), will = .75f * static_cast<float>(m.push[s]);
  if (attack) return {std::clamp(bx - 21 + 3 * will, -30.f, 9.f), 33 + 2 * will, 1};
  const float up = (has(m, s, Order::Trap) ? 5.f : 0) + (has(m, s, Order::Press) ? 2.f : 0);
  return {std::clamp(bx - 15 + 3 * will + up, -33.f, 1 + up), 26 + 2 * will - .6f * up, .68f};
}

}  // namespace

// Depth and side of each place; the last two begin at the kick-off.
const Formation kFormations[kFormationCount] = {
    {"4-4-2", {{Role::GK, 0, 0}, {Role::RB, .1f, -19}, {Role::CB, 0, -6.5f}, {Role::CB, 0, 6.5f}, {Role::LB, .1f, 19}, {Role::RM, .52f, -20},
               {Role::CM, .4f, -6.5f}, {Role::CM, .44f, 6.5f}, {Role::LM, .52f, 20}, {Role::ST, .94f, -6}, {Role::ST, 1, 6}}},
    {"4-3-3", {{Role::GK, 0, 0}, {Role::RB, .1f, -19}, {Role::CB, 0, -6.5f}, {Role::CB, 0, 6.5f}, {Role::LB, .1f, 19}, {Role::DM, .3f, 0},
               {Role::CM, .5f, -9}, {Role::CM, .5f, 9}, {Role::RW, .9f, -19}, {Role::LW, .9f, 19}, {Role::ST, 1, 0}}},
    {"4-2-3-1", {{Role::GK, 0, 0}, {Role::RB, .1f, -19}, {Role::CB, 0, -6.5f}, {Role::CB, 0, 6.5f}, {Role::LB, .1f, 19}, {Role::DM, .32f, -6},
                 {Role::DM, .34f, 6}, {Role::RW, .74f, -18.5f}, {Role::LW, .74f, 18.5f}, {Role::AM, .68f, 0}, {Role::ST, 1, 0}}},
    {"3-5-2", {{Role::GK, 0, 0}, {Role::CB, .02f, -12}, {Role::CB, 0, 0}, {Role::CB, .02f, 12}, {Role::RM, .45f, -22}, {Role::CM, .46f, -8},
               {Role::DM, .28f, 0}, {Role::CM, .46f, 8}, {Role::LM, .45f, 22}, {Role::ST, .94f, -5.5f}, {Role::ST, 1, 5.5f}}},
    {"5-3-2", {{Role::GK, 0, 0}, {Role::RB, .14f, -21}, {Role::CB, .02f, -10.5f}, {Role::CB, 0, 0}, {Role::CB, .02f, 10.5f}, {Role::LB, .14f, 21},
               {Role::CM, .46f, -10}, {Role::DM, .34f, 0}, {Role::CM, .46f, 10}, {Role::ST, .94f, -5.5f}, {Role::ST, 1, 5.5f}}},
    {"3-4-3", {{Role::GK, 0, 0}, {Role::CB, .02f, -12}, {Role::CB, 0, 0}, {Role::CB, .02f, 12}, {Role::RM, .45f, -21}, {Role::CM, .4f, -6.5f},
               {Role::CM, .4f, 6.5f}, {Role::LM, .45f, 21}, {Role::RW, .9f, -17}, {Role::LW, .9f, 17}, {Role::ST, 1, 0}}},
    {"4-5-1", {{Role::GK, 0, 0}, {Role::RB, .1f, -19}, {Role::CB, 0, -6.5f}, {Role::CB, 0, 6.5f}, {Role::LB, .1f, 19}, {Role::RM, .54f, -20},
               {Role::CM, .46f, -8}, {Role::DM, .3f, 0}, {Role::CM, .46f, 8}, {Role::LM, .54f, 20}, {Role::ST, 1, 0}}},
    {"4-1-4-1", {{Role::GK, 0, 0}, {Role::RB, .1f, -19}, {Role::CB, 0, -6.5f}, {Role::CB, 0, 6.5f}, {Role::LB, .1f, 19}, {Role::DM, .24f, 0},
                 {Role::RM, .6f, -20}, {Role::CM, .52f, -7}, {Role::CM, .52f, 7}, {Role::LM, .6f, 20}, {Role::ST, 1, 0}}},
    {"4-3-1-2", {{Role::GK, 0, 0}, {Role::RB, .12f, -19}, {Role::CB, 0, -6.5f}, {Role::CB, 0, 6.5f}, {Role::LB, .12f, 19}, {Role::DM, .28f, 0},
                 {Role::CM, .44f, -10}, {Role::CM, .44f, 10}, {Role::AM, .7f, 0}, {Role::ST, .95f, -6.5f}, {Role::ST, 1, 6.5f}}},
    {"4-4-2 D", {{Role::GK, 0, 0}, {Role::RB, .1f, -19}, {Role::CB, 0, -6.5f}, {Role::CB, 0, 6.5f}, {Role::LB, .1f, 19}, {Role::DM, .26f, 0},
                 {Role::RM, .5f, -16}, {Role::LM, .5f, 16}, {Role::AM, .72f, 0}, {Role::ST, .95f, -6}, {Role::ST, 1, 6}}},
    {"4-4-1-1", {{Role::GK, 0, 0}, {Role::RB, .1f, -19}, {Role::CB, 0, -6.5f}, {Role::CB, 0, 6.5f}, {Role::LB, .1f, 19}, {Role::RM, .5f, -20},
                 {Role::CM, .38f, -6.5f}, {Role::CM, .42f, 6.5f}, {Role::LM, .5f, 20}, {Role::AM, .78f, 0}, {Role::ST, 1, 0}}},
    {"4-2-4", {{Role::GK, 0, 0}, {Role::RB, .1f, -19}, {Role::CB, 0, -6.5f}, {Role::CB, 0, 6.5f}, {Role::LB, .1f, 19}, {Role::CM, .4f, -7},
               {Role::CM, .4f, 7}, {Role::RW, .86f, -20}, {Role::LW, .86f, 20}, {Role::ST, .95f, -5.5f}, {Role::ST, 1, 5.5f}}},
    {"3-6-1", {{Role::GK, 0, 0}, {Role::CB, .02f, -12}, {Role::CB, 0, 0}, {Role::CB, .02f, 12}, {Role::RM, .48f, -22}, {Role::DM, .3f, -6},
               {Role::DM, .3f, 6}, {Role::LM, .48f, 22}, {Role::AM, .68f, -7}, {Role::AM, .68f, 7}, {Role::ST, 1, 0}}},
    {"3-4-1-2", {{Role::GK, 0, 0}, {Role::CB, .02f, -12}, {Role::CB, 0, 0}, {Role::CB, .02f, 12}, {Role::RM, .45f, -21}, {Role::CM, .36f, -6.5f},
                 {Role::CM, .36f, 6.5f}, {Role::LM, .45f, 21}, {Role::AM, .7f, 0}, {Role::ST, .95f, -6}, {Role::ST, 1, 6}}},
    {"5-4-1", {{Role::GK, 0, 0}, {Role::RB, .14f, -21}, {Role::CB, .02f, -10.5f}, {Role::CB, 0, 0}, {Role::CB, .02f, 10.5f}, {Role::LB, .14f, 21},
               {Role::RM, .54f, -18}, {Role::CM, .4f, -6.5f}, {Role::CM, .4f, 6.5f}, {Role::LM, .54f, 18}, {Role::ST, 1, 0}}},
    {"5-2-3", {{Role::GK, 0, 0}, {Role::RB, .16f, -21}, {Role::CB, .02f, -10.5f}, {Role::CB, 0, 0}, {Role::CB, .02f, 10.5f}, {Role::LB, .16f, 21},
               {Role::CM, .42f, -7}, {Role::CM, .42f, 7}, {Role::RW, .88f, -17}, {Role::LW, .88f, 17}, {Role::ST, 1, 0}}}};

Place place_of(const Match& m, int i) {
  const int s = side_of(i), n = i % kTeam;
  const Plan& plan = m.plan[s];
  Place p = kFormations[m.formation[s]].places[n];
  if (n == 0) return p;
  if (m.formation[s] == plan.formation) p.depth += kDepthStep * plan.ahead[n], p.y += kSideStep * plan.aside[n];
  if (has(m, s, Order::Swap) && p.depth > .3f && std::fabs(p.y) > 11) p.y = -p.y;
  return p;
}

namespace {

int will_of(const Match& m, int i) {  // with everybody told to attack or to defend, his own habits do not count
  const int s = side_of(i);
  return m.push[s] == kMostPush ? 1 : m.push[s] == -kMostPush ? -1 : m.plan[s].will[i % kTeam];
}

// The centre back who goes along with the attack
bool overlaps(const Match& m, int i) {
  const int s = side_of(i);
  if (!has(m, s, Order::Overlap)) return false;
  const Place* const places = kFormations[m.formation[s]].places;
  int who = 1;
  while (who < kTeam - 1 && (places[who].role != Role::CB || is_off(m, s * kTeam + who))) ++who;
  return i % kTeam == who;
}

// How his place changes with the orders while the team attacks
void advance(const Match& m, int i, Place& p) {
  const int s = side_of(i), will = will_of(m, i);
  if (will) p.depth += will > 0 ? std::min(.16f, std::max(0.f, 1 - p.depth)) : -.12f;
  if (overlaps(m, i)) p.depth = .72f, p.y *= .6f;
  if (has(m, s, Order::Centre)) p.y *= .72f;
  for (const float to : {1.f, -1.f}) {
    if (!has(m, s, to > 0 ? Order::Left : Order::Right)) continue;
    if (p.y * to > 11 && p.depth < .8f) p.depth += .16f;  // full-back and winger together
    else p.y = std::clamp(p.y + 5 * to, -23.f, 23.f);
  }
  if (has(m, s, Order::Opposite) && std::fabs(p.y) > 11 && p.y * m.ball.y * static_cast<float>(m.dir[s]) < 0) p.depth += p.depth < .85f ? .12f : 0, p.y *= 1.12f;
}

}  // namespace

V2 run_on(const Match& m, int side) {
  const V2 v{m.ball.vx, m.ball.vy};
  const float t = std::max(.35f, m.run[side] - .5f), slower = m.ball.z > kBallR + .05f ? 1.f : std::max(.5f, 1 - .5f * kDrag * t);
  const V2 at = ball2(m) + v * (t * slower);
  return {std::clamp(at.x, -kHalfX, kHalfX), std::clamp(at.y, -kHalfY, kHalfY)};
}

// Where a moving free ball can be met.
V2 meet(const Match& m, const Player& p) {
  V2 at = ball2(m), v{m.ball.vx, m.ball.vy};
  float z = m.ball.z, vz = m.ball.vz;
  for (float t = 0; t < 3.f; t += .06f) {
    if (z < 2.2f && len(at - p.p) < 6.4f * t + .5f) break;
    at = at + v * .06f;
    v = v * (z > kBallR + .05f ? .993f : std::max(0.f, 1 - .06f * (kDrag + kRub / std::max(.1f, len(v)))));  // it only slows down on the grass
    z = std::max(kBallR, z + vz * .06f);
    vz -= kGravity * .06f;
  }
  at.x = std::clamp(at.x, -kHalfX, kHalfX);
  at.y = std::clamp(at.y, -kHalfY, kHalfY);
  return at;
}

float keeper_skill(const Match& m, int s) { return std::clamp(mind(m, s).keeper * edge(m.skill[s * kTeam].keeping, .012f), 0.f, 1.f); }

V2 home(const Match& m, int i) {
  const int s = side_of(i), role = i % kTeam;
  const float d = m.dir[s];
  Place place = place_of(m, i);
  const bool restart = m.phase == Phase::Restart, ours = m.side == s;
  if (role == 0) {
    if (restart && m.kind == Kind::Penalty && !ours) return {-d * (kHalfX - .3f), 0};
    return {-d * kKeeperX, 0};
  }
  const bool attack = restart ? ours : attacking(m, s);
  const Shape form = shape(m, s, attack);
  if (attack) advance(m, i, place);
  else if (will_of(m, i) < 0) place.depth -= .08f;
  V2 p{form.line + place.depth * form.length, place.y * form.wide + m.ball.y * d * (1.05f - form.wide)};
  if (restart) {
    const V2 spot{m.spot.x * d, m.spot.y * d};
    const float n = static_cast<float>(role);
    switch (m.kind) {
      case Kind::Kickoff:
        p = {-25 + place.depth * 23, place.y};
        if (ours && role == kTeam - 1) p = {-.6f, 0};
        else if (ours && role == kTeam - 2) p = {-1.5f, 6};
        break;
      case Kind::Penalty:
        p = {ours ? kHalfX - kBoxX - 2 : -kHalfX + kBoxX + 2, (n - 5.5f) * 2.6f + (ours ? .7f : -.7f)};
        break;
      case Kind::Corner:
        // Six of them wait in front of the goal, the others stay behind; the defenders keep between them and the goal.
        if (ours) p = role >= 5 ? V2{kHalfX - 4.5f - 1.5f * static_cast<float>(role % 3), (n - 7.5f) * 2.7f} : V2{4 + 3 * static_cast<float>(role % 2), (n - 2.5f) * 10};
        else p = role <= 8 ? V2{-kHalfX + 2.4f + 1.5f * static_cast<float>(role % 3), (n - 4.5f) * 2.3f} : V2{-14 + 8 * static_cast<float>(role - 9), (n - 9.5f) * 14};
        break;
      case Kind::FreeKick:
        if (std::fabs(kHalfX - spot.x) < 26 && ours && role >= 6) p = {kHalfX - 9 - 1.5f * static_cast<float>(role % 3), (n - 8) * 4};
        if (std::fabs(-kHalfX - spot.x) < 26 && !ours) {
          p = {-kHalfX + 7.5f + 1.5f * static_cast<float>(role % 3), (n - 5) * 3};
          if (role >= 6 && role <= 9) {  // the wall
            const V2 way = unit(V2{-kHalfX, 0} - spot);
            const float along = (n - 7.5f) * .75f;
            p = spot + way * (kWall + .1f) + V2{-way.y, way.x} * along;
          }
        }
        break;
      case Kind::GoalKick:
        if (!ours) p.x = std::min(p.x, kHalfX - kBoxX - 5);
        break;
      case Kind::Throw:
        p.y += (spot.y - p.y) * .3f;
        break;
    }
    if (!ours && m.kind != Kind::Kickoff) {  // keep a distance
      const V2 off = p - spot;
      if (len(off) < kWall) p = spot + unit(off, {-1, .1f}) * kWall;
    }
    if (ours && m.kind == Kind::FreeKick) p.x = std::min(p.x, offside_line(m, s) - .3f);
  } else {
    p.x = std::clamp(p.x, -kHalfX + 4, kHalfX - 5);
    if (attack) p.x = std::min(p.x, offside_line(m, s) - .6f);
    else if (has(m, s, Order::Counter) && place.depth > .85f) p.x = std::max(p.x, std::min(offside_line(m, s) - 1.f, 20.f));  // waits in front
  }
  p.y = std::clamp(p.y, -kHalfY + 1.2f, kHalfY - 1.2f);
  return {p.x * d, p.y * d};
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
    V2 to_there = offer.to;
    // He waits on the last line until the ball is about to go, or he would be offside.
    if (b.owner >= 0 && !m.winding[s]) to_there.x = d * std::min(to_there.x * d, offside_line(m, s) - .4f);
    const V2 off = to_there - p.p;
    sprint = p.stamina > .15f && len(off) > 2;
    return unit(off) * std::min(1.f, len(off));
  }
  if (b.owner < 0) {
    const bool receiver = b.last >= 0 && side_of(b.last) == s && i == m.sel[s] && !b.shot;
    const int first = chaser(m, s, person);
    // With a person near the ball the others leave it to him.
    const bool his = person >= 0 && !m.before[s].high && (len(m.pl[person].p - ball2(m)) < 7 || pass_coming(m, s));
    // The computer needs a moment to read a pass of a person.
    const bool late = m.cpu[s] && !m.cpu[1 - s] && b.last >= 0 && side_of(b.last) != s && !b.shot && b.loose < reading(m.level[s]);
    if (receiver || (i == first && !his && !late)) {
      to = receiver && m.run[s] > .85f ? run_on(m, s) : meet(m, p);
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
      if (helped || (m.cpu[s] && m.level[s] == Level::Easy && danger > 20)) {
        // Hold him up: stay between him and the goal, attack only near the box.
        const float room = helped && danger > 16 ? 2.4f : m.cpu[s] ? 1.6f : .8f;
        to = q.p + unit(goal - q.p) * room;
      } else {
        to = ball2(m) + q.v * std::min(.35f, gap * .06f);
        if (gap > 3) to = to + unit(goal - q.p) * 1.2f;
      }
      sprint = gap > 2.5f && p.stamina > .2f && (!m.cpu[s] || m.level[s] != Level::Easy);
      // A slide when the ball is about to get away.
      if (m.cpu[s] && gap < 1.9f && gap > .9f && p.cool <= 0 && len(q.v) > 5 && danger < 24 &&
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
    const bool press = has(m, s, Order::Press);
    const V2 post = q.p + unit(goal - q.p) * std::min(press ? 1.f : 5.5f, len(goal - q.p) * .5f);
    for (int j = s * kTeam + 1; j < s * kTeam + kTeam; ++j) {
      if (j == first || j == person || is_off(m, j)) continue;
      if (const float c = len(m.pl[j].p - post); c < least) least = c, cover = j;
    }
    if (i == cover) {
      sprint = least > (press ? 1.5f : 3.f) && p.stamina > .3f;
      const V2 off = post - p.p;
      return unit(off) * std::min(1.f, len(off) * 1.5f);
    }
    // The others mark whoever is in their zone, goal side.
    const int job = m.plan[s].mark[i % kTeam];
    int mark = job > kMan ? (1 - s) * kTeam + job - kMan : -1;
    if (mark >= 0 && (is_off(m, mark) || mark == b.owner)) mark = -1;
    if (mark >= 0) {  // his man, wherever he goes
      const V2 guard = m.pl[mark].p + unit(goal - m.pl[mark].p) * 1.3f, off = guard - p.p;
      sprint = len(off) > 4 && p.stamina > .3f;
      return len(off) < .4f ? V2{} : unit(off) * std::min(1.f, .3f + len(off) * .25f);
    }
    float close = job == kCover ? 0.f : 8.f;
    for (int j = (1 - s) * kTeam + 1; j < (1 - s) * kTeam + kTeam; ++j) {
      if (j == b.owner) continue;
      if (const float c = len(m.pl[j].p - to); c < close) close = c, mark = j;
    }
    if (mark >= 0) {
      const V2 guard = m.pl[mark].p + unit(goal - m.pl[mark].p) * 1.6f;
      // Tighter in front of the goal, and around the ball when the team presses
      const float near = len(m.pl[mark].p - goal) < 24 ? .75f : press && len(m.pl[mark].p - q.p) < 20 ? .9f : .45f;
      to = to * (1 - near) + guard * near;
      // The defence keeps its line, so that a runner behind it stands offside.
      if (place_of(m, i).depth < .2f && b.x * -d < 22) to.x = home(m, i).x;
    }
  } else if (side_of(b.owner) == s) {
    // Make space: away from opponents and out of the shadow behind them.
    Place place = place_of(m, i);
    advance(m, i, place);
    const V2 owner = m.pl[b.owner].p;
    const float n = static_cast<float>(i), line = offside_line(m, s) - .5f;
    if (place.depth > .25f) {
      to.x += d * sine(m.clock * .8f + n * 2.1f) * 2.6f;
      to.y += 2.6f * sine(m.clock * .6f + n * 1.3f);
    }
    // The two closest ones offer a short pass.
    int closer = 0;
    const float mine = len(p.p - owner);
    for (int j = s * kTeam + 1; j < s * kTeam + kTeam; ++j) closer += j != i && j != b.owner && len(m.pl[j].p - owner) < mine;
    if (closer < 2 && place.depth < .9f) {
      const V2 offer = owner + unit(to - owner, {d, 0}) * 8.5f;
      to = to * .45f + offer * .55f;
    }
    // Forwards move along the last line; one after the other tries to get away behind it.
    const bool runs = place.depth > .7f && sine(m.clock * 1.1f + n * 2.4f) > .45f && b.x * d > -12;
    if (place.depth > .7f && b.x * d > kHalfX - 20) {
      to.x = d * std::min(kHalfX - 5, std::max(to.x * d, b.x * d + 1));  // into the box
      to.y *= .6f;
    } else if (runs) {
      to.x = d * line;
    }
    // Full-backs go along on the wing.
    if ((place.role == Role::LB || place.role == Role::RB) && b.x * d > 4 && b.y * place.y * d > 0 && m.push[s] >= 0 && will_of(m, i) >= 0) to.x += d * 9;
    for (int j = (1 - s) * kTeam + 1; j < (1 - s) * kTeam + kTeam; ++j) {
      const V2 off = p.p - m.pl[j].p;
      const float l = len(off);
      if (l < 3.2f) to = to + unit(off) * ((3.2f - l) * .9f);
    }
    const V2 near = p.p - ball2(m);
    if (len(near) < 4) to = to + unit(near) * (4 - len(near));
    to.x = d * std::clamp(std::min(to.x * d, line), -kHalfX + 3, kHalfX - 4);
    to.y = std::clamp(to.y, -kHalfY + 1, kHalfY - 1);
    sprint = place.depth > .4f && (to.x - p.p.x) * d > 5 && p.stamina > .5f;
  }
  const V2 off = to - p.p;
  const float l = len(off);
  // Walk the last metres; hurry back when the opponent attacks.
  if (b.owner >= 0 && side_of(b.owner) != s && l > 9 && (to.x - p.p.x) * d < 0) sprint = p.stamina > .4f;
  return l < .5f ? V2{} : unit(off) * std::min(1.f, .22f + l * .16f);
}

namespace {
// Passes that suit the orders are worth more.
float favour(const Match& m, int s, V2 to) {
  const float y = to.y * static_cast<float>(m.dir[s]);
  if (has(m, s, Order::Centre)) return std::fabs(y) < 9 ? .5f : -.2f;
  if (has(m, s, Order::Left)) return y > 9 ? .6f : -.1f;
  if (has(m, s, Order::Right)) return y < -9 ? .6f : -.1f;
  if (has(m, s, Order::Opposite)) return std::fabs(to.y) > 9 && to.y * m.ball.y < 0 ? .8f : 0;
  return 0;
}
}  // namespace

// Which orders the computer gives, for its own side or for a person who leaves that to it.
void think_about_orders(Match& m, int s) {
  const Plan& plan = m.plan[s];
  const int first = m.cpu[s] ? 0 : 1, lead = m.score[s] - m.score[1 - s];
  if (!m.cpu[s] && !plan.automatic) return;
  if ((m.brain[s] -= kDt) > 0) return;
  m.brain[s] = 3 + 3 * rnd(m);
  const float gone = m.half == 0 ? .5f * m.clock / m.half_time : m.half == 1 ? .5f + .5f * m.clock / m.half_time : 1;
  const float where = m.ball.x * static_cast<float>(m.dir[s]);
  const float dice = rnd(m);
  int sides = 0, turn = 0;  // of several ways to attack only one at a time
  for (int k = first; k < kOrderKeys; ++k) sides += plan.key[k] >= Order::Centre && plan.key[k] <= Order::Opposite;
  const int pick = static_cast<int>(dice * static_cast<float>(sides + 1));
  for (int k = first; k < kOrderKeys; ++k) {
    const Order o = plan.key[k];
    bool want = false;
    switch (o) {
      case Order::None: continue;
      case Order::Centre: case Order::Left: case Order::Right: case Order::Opposite: want = turn++ == pick; break;
      case Order::Swap: want = has(m, s, o) != (dice < .12f); break;
      case Order::Overlap: want = lead < 0 && gone > .6f; break;
      case Order::Press: want = lead < 0 ? where > -10 : where > 12 && dice < .5f; break;
      case Order::Counter: want = lead > 0; break;
      case Order::Trap: want = where > 5 && m.level[s] == Level::Hard && dice < .5f; break;
      case Order::Second: want = lead < 0 && gone > .75f; break;
    }
    if (want != has(m, s, o)) give_order(m, s, k + 1);
  }
  const int push = std::clamp(plan.push + (gone > .7f ? lead < 0 ? 1 + (gone > .88f) : lead > 0 ? -1 : 0 : 0), -kMostPush, kMostPush);
  m.push[s] = static_cast<int8_t>(push);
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
      const float v = free * .8f + std::clamp(safe(m, here, m.pl[j].p, 1 - s), -3.f, 3.f) * .8f - std::fabs(away - 15) * .08f;
      if (v > score) score = v, best = j;
    }
    if (best >= 0) kick_pass(m, i, best, mi.error);
    else kick_clear(m, i, {d, rnd2(m) * .6f});
    return;
  }

  p.think -= kDt;
  if (p.think <= 0) {
    p.think = mi.think * (.7f + .6f * rnd(m));
    const float dist = len(goal - here), press = closest_opponent(m, p.p, s);
    // Shoot?
    const float open = lane(m, here, {goal.x, std::clamp(here.y, -2.5f, 2.5f)}, 1 - s);
    const float angle = std::fabs(goal.x - here.x) / std::max(dist, .1f);
    float shoot = (19.5f - dist) * .1f + (angle - .7f) * 1.2f + (std::min(open, 1.4f) - .7f) * .9f + rnd2(m) * .3f;
    if (dist < 9) shoot += .5f;
    if (dist < 25 && shoot > 1.5f - .35f * mi.eager) {
      const Player& k = m.pl[(1 - s) * kTeam];
      const float far = k.p.y > .25f ? -1.f : k.p.y < -.25f ? 1.f : rnd(m) < .5f ? -1.f : 1.f;
      const float power = std::clamp(.3f + dist * .017f + rnd2(m) * .18f, .2f, .95f);
      const float side = rnd(m) < .8f ? far * (.65f + .35f * rnd(m)) : 0;
      kick_shot(m, i, power, side, mi.error);
      return;
    }
    // From the wing to a team-mate in front of the goal
    const float deep = (goal.x - here.x) * d;
    if (m.cpu[s] && m.level[s] != Level::Easy && std::fabs(here.y) > 10 && deep < 15 && rnd(m) < .6f) {
      for (int j = s * kTeam + 1; j < s * kTeam + kTeam; ++j) {
        const V2 q = m.pl[j].p;
        if (j == i || std::fabs(q.y) > 7 || (goal.x - q.x) * d > 13 || q.x * d > offside_line(m, s) || closest_opponent(m, q, s) < 1.2f) continue;
        kick_high(m, i, j, mi.error);
        return;
      }
    }
    // Pass?
    int best = -1;
    const float line = offside_line(m, s) - .15f + (m.cpu[s] ? 1.1f * mi.error * std::max(0.f, rnd2(m) - .3f) : 0);
    const float will = .75f * static_cast<float>(m.push[s]);
    float score = 2.7f + (press > 2.5f ? 1.6f : press > 1.5f ? .8f : -.2f) - std::min(1.5f, b_held(m) * .45f);
    for (int j = s * kTeam + 1; j < s * kTeam + kTeam; ++j) {
      if (j == i || m.pl[j].act == Act::Fall) continue;
      const V2 q = m.pl[j].p;
      const float away = len(q - here);
      if (away < 3 || away > 34 || q.x * d > line) continue;
      const float forward = (q.x - here.x) * d;
      const float v = forward * (.055f + .02f * will) + std::min(3.5f, closest_opponent(m, q, s)) * .42f + std::clamp(safe(m, here, q + m.pl[j].v * .5f, 1 - s), -3.f, 2.2f) * 1.1f -
                      std::fabs(away - 11) * .045f + (len(goal - q) < 16 ? .7f : 0) + rnd2(m) * .5f * mi.error;
      if (v + favour(m, s, q) > score + .75f) score = v + favour(m, s, q) - .75f, best = j;
    }
    if (best >= 0) {
      const V2 q = m.pl[best].p;
      const bool ahead = (q.x - here.x) * d > 4 && (goal.x - q.x) * d > 12 && closest_opponent(m, q + V2{d * 7, 0}, s) > 3.5f;
      if (m.cpu[s] && m.level[s] != Level::Easy && ahead && rnd(m) < .5f) kick_through(m, i, best, mi.error);
      else kick_pass(m, i, best, mi.error);
      return;
    }
    // Run: towards the goal, around opponents.
    V2 dir = unit(goal - p.p);
    if (dist > 20) dir = unit(V2{d, -p.p.y * .008f});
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
    if (mine < closest_opponent(m, at, s) + .3f) return unit(at - p.p) * std::min(6.2f, mine * 8);
  }
  // Otherwise on the line between the ball and the middle of the goal, further out when an attacker comes alone.
  const V2 mid{gx, 0};
  const float away = len(at - mid);
  float out = std::clamp(.8f + (26 - away) * .09f, .7f, 2.3f);
  if (b.owner >= 0 && side_of(b.owner) != s && away < 16) {
    bool alone = true;
    for (int j = s * kTeam + 1; j < s * kTeam + kTeam; ++j) alone = alone && len(m.pl[j].p - mid) > away - .5f;
    if (alone) out = std::min(away - 1.8f, 6.5f);
  }
  const V2 to = mid + unit(at - mid) * out;
  const V2 off{to.x - p.p.x, std::clamp(to.y, -kGoalY + .4f, kGoalY - .4f) - p.p.y};
  return unit(off) * std::min(4.6f, len(off) * 5);
}

}  // namespace ze
