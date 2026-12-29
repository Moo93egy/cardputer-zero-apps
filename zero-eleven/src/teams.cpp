#include "teams.h"

#include <algorithm>
#include <cstdlib>

namespace ze {
namespace {

// Which part of the pitch and which side a role belongs to
struct Area {
  float depth;
  int side;  // 1 left, -1 right
};
Area area(Role r) {
  switch (r) {
    case Role::GK: return {-9, 0};
    case Role::CB: return {0, 0};
    case Role::LB: return {.2f, 1};
    case Role::RB: return {.2f, -1};
    case Role::DM: return {.35f, 0};
    case Role::CM: return {.5f, 0};
    case Role::LM: return {.6f, 1};
    case Role::RM: return {.6f, -1};
    case Role::AM: return {.7f, 0};
    case Role::LW: return {.8f, 1};
    case Role::RW: return {.8f, -1};
    case Role::ST: return {1, 0};
  }
  return {0, 0};
}

float fit(Role from, Role to) {
  if (from == to) return 1;
  if (from == Role::GK || to == Role::GK) return .3f;
  const Area a = area(from), b = area(to);
  return 1 - .22f * std::fabs(a.depth - b.depth) - .03f * static_cast<float>(std::abs(a.side - b.side)) - .01f;
}

uint8_t clip(int v) { return static_cast<uint8_t>(std::clamp(v, 20, 99)); }

}  // namespace

const char* role_name(Role role) {
  static constexpr const char* kNames[] = {"GK", "CB", "LB", "RB", "DM", "CM", "LM", "RM", "AM", "LW", "RW", "ST"};
  return kNames[static_cast<int>(role)];
}

int rating_in(const Person& p, Role place) { return static_cast<int>(static_cast<float>(p.rating) * fit(p.role, place) + .5f); }

Skill skill_of(const Person& p, Role place) {
  // Speed, shot, pass, tackle, control against the rating
  static constexpr int kProfile[][5] = {{-30, -45, -20, -40, -30}, {-6, -24, -8, 4, -10}, {3, -14, -2, 0, -1}, {3, -14, -2, 0, -1}, {-5, -10, 2, 2, 0}, {-4, -5, 4, -5, 2},
                                        {4, -5, 1, -10, 3},        {4, -5, 1, -10, 3},    {-1, 0, 4, -22, 4},  {6, 0, -1, -26, 4},  {6, 0, -1, -26, 4}, {1, 4, -7, -32, 0}};
  const int* q = kProfile[static_cast<int>(p.role)];
  const int base = rating_in(p, place);
  unsigned h = 17;  // small differences between players, always the same ones; without the Z-
  for (const char* c = p.name + 2; *c; ++c) h = h * 31 + static_cast<unsigned char>(*c);
  int v[5];
  for (int i = 0; i < 5; ++i) v[i] = base + q[i] + static_cast<int>(h >> (4 * i) & 15) % 7 - 3;
  const auto plus = [&v](int i, int by) { v[i] += by; };
  switch (p.gift) {
    case 'p': plus(0, 8); break;
    case 's': plus(1, 7); break;
    case 'c': plus(2, 7); break;
    case 't': plus(3, 7); break;
    case 'd': plus(4, 7), plus(0, 3); break;
    default: break;
  }
  static constexpr int kBreath[] = {-12, -4, 6, 6, 5, 7, 5, 5, 0, 0, 0, -3}, kHead[] = {-40, 7, -8, -8, 1, -5, -14, -14, -10, -14, -14, 5};
  const int breath = base + kBreath[static_cast<int>(p.role)] + static_cast<int>(h >> 20 & 15) % 9 - 4;
  const int head = base + kHead[static_cast<int>(p.role)] + static_cast<int>(h >> 24 & 15) % 11 - 5;
  return {clip(v[0]), clip(v[1]), clip(v[2]), clip(v[3]), clip(v[4]), clip(p.role == Role::GK ? base : 25), clip(breath), clip(head)};
}

void line_up(const Team& team, Sheet& sheet) {
  bool used[kSquad] = {}, done[kTeam] = {};
  for (int n = 0; n < kTeam; ++n) {
    int who = -1, where = -1;
    float best = -1;
    for (int place = 0; place < kTeam; ++place)
      for (int i = 0; i < kSquad && !done[place]; ++i) {
        if (used[i]) continue;
        const Role role = kFormations[sheet.formation].places[place].role;
        const float f = fit(team.squad[i].role, role), v = static_cast<float>(team.squad[i].rating) * f * f * f * f;
        if (v > best) best = v, who = i, where = place;
      }
    used[who] = done[where] = true;
    sheet.line[where] = static_cast<uint8_t>(who);
  }
  int next = kTeam;
  for (int i = 0; i < kSquad; ++i)
    if (!used[i]) sheet.line[next++] = static_cast<uint8_t>(i);
}

Sheet best_sheet(const Team& team) {
  Sheet s;
  s.formation = s.second = team.formation;
  line_up(team, s);
  // Attacks over the better side, or through the middle if that is where the best forwards are
  int left = 0, right = 0, centre = 0;
  for (int i = 1; i < kTeam; ++i) {
    const Person& p = team.squad[s.line[i]];
    const Role r = kFormations[s.formation].places[i].role;
    if (r == Role::LW || r == Role::LM) left = std::max<int>(left, p.rating);
    else if (r == Role::RW || r == Role::RM) right = std::max<int>(right, p.rating);
    else if (r == Role::AM || r == Role::ST) centre = std::max<int>(centre, p.rating);
  }
  const Order way = centre > std::max(left, right) + 2 ? Order::Centre : left >= right ? Order::Left : Order::Right;
  const Order keys[kOrderKeys] = {way, Order::Press, Order::Counter, Order::Overlap};
  for (int i = 0; i < kOrderKeys; ++i) s.key[i] = static_cast<uint8_t>(keys[i]);
  s.second = team.formation == 1 ? 11 : 1;  // more forwards when nothing else helps
  return s;
}

int doer(const Team& team, const Sheet& s, Job job) {
  const int8_t named = s.job[static_cast<int>(job)];
  int best = 1, most = -1;
  for (int i = 0; i < kTeam; ++i) {
    if (s.line[i] == named) return i;
    if (i == 0) continue;
    const Skill k = skill_of(team.squad[s.line[i]], team.squad[s.line[i]].role);
    const int value = job == Job::Captain ? team.squad[s.line[i]].rating : job == Job::Penalty ? k.shot : job == Job::FreeNear ? k.shot + k.pass : k.pass;
    if (value > most) most = value, best = i;
  }
  return best;
}

bool valid(const Sheet& s) {
  uint32_t seen = 0;
  for (uint8_t i : s.line)
    if (i < kSquad) seen |= 1u << i;
  bool good = seen == (1u << kSquad) - 1 && s.formation < kFormationCount && s.second < kFormationCount && std::abs(s.push) <= kMostPush;
  for (const uint8_t k : s.key) good = good && k < kOrders;
  for (int i = 0; i < kTeam; ++i)
    good = good && std::abs(s.will[i]) <= 1 && s.mark[i] < kMan + kTeam && std::abs(s.ahead[i]) <= kMostMoved && std::abs(s.aside[i]) <= kMostMoved;
  for (const int8_t j : s.job) good = good && j >= -1 && j < kSquad;
  return good;
}

void put_on(Match& m, int side, const Team& team, const Sheet& s, const int8_t* form) {
  Plan& p = m.plan[side];
  const Plan before = p;
  p.formation = s.formation, p.second = s.second, p.push = s.push;
  p.automatic = s.automatic != 0, p.manual = s.manual != 0;
  for (int i = 0; i < kOrderKeys; ++i) p.key[i] = static_cast<Order>(s.key[i]);
  for (int i = 0; i < kTeam; ++i) p.will[i] = s.will[i], p.mark[i] = s.mark[i], p.ahead[i] = s.ahead[i], p.aside[i] = s.aside[i];
  const auto who = [&](Job j) { return static_cast<int8_t>(doer(team, s, j)); };
  p.captain = who(Job::Captain), p.penalty = who(Job::Penalty), p.free_near = who(Job::FreeNear), p.free_far = who(Job::FreeFar);
  p.corner_left = who(Job::CornerLeft), p.corner_right = who(Job::CornerRight);
  if (!std::equal(p.key, p.key + kOrderKeys, before.key)) m.active[side] = 0;  // orders that are no longer on a key
  m.formation[side] = has(m, side, Order::Second) ? p.second : p.formation;
  m.push[side] = p.push;
  for (int i = 0; i < kTeam; ++i) {
    Skill k = skill_of(team.squad[s.line[i]], kFormations[s.formation].places[i].role);
    if (const int feels = form ? 3 * form[s.line[i]] : 0)
      for (uint8_t* v : {&k.speed, &k.shot, &k.pass, &k.tackle, &k.control, &k.keeping, &k.stamina, &k.heading}) *v = clip(*v + feels);
    m.skill[side * kTeam + i] = k;
  }
}

const char* order_name(Order o) {
  static constexpr const char* kNames[] = {"None", "Centre attack", "Left side attack", "Right side attack", "Switch the play", "Swap the wings",
                                           "Centre back joins in", "Press the ball", "Counter attack", "Offside trap", "Second formation"};
  return kNames[static_cast<int>(o)];
}

const char* order_words(Order o) {
  static constexpr const char* kWords[] = {"This key does nothing", "Close together, through the middle", "Winger and full-back on the left", "Winger and full-back on the right",
                                           "The far wing stays wide and free", "Left and right change places", "A centre back goes forward", "Two go for the ball, costs breath",
                                           "Forwards wait near the last line", "Defenders move up, risky", "The other formation, and back"};
  return kWords[static_cast<int>(o)];
}

Bars bars_of(const Team& team) {
  const Sheet s = best_sheet(team);
  int sum[3] = {}, count[3] = {};
  for (int i = 0; i < kTeam; ++i) {
    const Role role = kFormations[s.formation].places[i].role;
    const int part = role <= Role::RB ? 2 : role <= Role::RM ? 1 : 0;
    sum[part] += rating_in(team.squad[s.line[i]], role), ++count[part];
  }
  const auto mean = [&](int i) { return (sum[i] + count[i] / 2) / std::max(1, count[i]); };
  return {mean(0), mean(1), mean(2), (sum[0] + sum[1] + sum[2] + kTeam / 2) / kTeam};
}

bool clash(const Kit& a, const Kit& b) {
  int d = 0;
  for (int shift = 0; shift <= 16; shift += 8)
    d += std::abs(static_cast<int>(a.shirt >> shift & 255) - static_cast<int>(b.shirt >> shift & 255));
  return d < 190;
}

}  // namespace ze
