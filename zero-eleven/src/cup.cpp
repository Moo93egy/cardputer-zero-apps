#include "cup.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <vector>

#include "teams.h"

namespace ze {
namespace {

// Everybody meets everybody, in three rounds of two matches.
constexpr int kPlan[6][2] = {{0, 1}, {2, 3}, {0, 2}, {1, 3}, {0, 3}, {1, 2}};
// Group and rank. The first two of a group can only meet again in the final.
constexpr int kQuarters[4][4] = {{0, 0, 1, 1}, {2, 0, 3, 1}, {1, 0, 0, 1}, {3, 0, 2, 1}};
constexpr int kMostGoals = 31;  // five bits in the settings file

int strength(int team) { return bars_of(kTeams[team]).overall; }

}  // namespace

int first_game(int round) { return round < 3 ? round * 8 : round == 3 ? 24 : round == 4 ? 28 : 30; }
int game_count(int round) { return round < 3 ? 8 : round == 3 ? 4 : round == 4 ? 2 : 1; }

const char* round_name(int round) {
  static constexpr const char* kNames[] = {"Group match 1", "Group match 2", "Group match 3", "Quarter-final", "Semi-final", "Final"};
  return kNames[std::clamp(round, 0, kCupRounds - 1)];
}

float Cup::chance() {
  rng ^= rng << 13, rng ^= rng >> 17, rng ^= rng << 5;
  return static_cast<float>(rng >> 8) / 16777216.f;
}

void Cup::start(int my_team, int my_level, uint32_t seed) {
  *this = Cup{};
  rng = seed ? seed : 1;
  level = my_level;
  const auto shuffle = [this](auto begin, int count) {
    for (int i = count - 1; i > 0; --i) std::swap(begin[i], begin[static_cast<int>(chance() * static_cast<float>(i + 1))]);
  };
  std::vector<int> others;
  for (int i = 0; i < kTeamCount; ++i)
    if (i != my_team) others.push_back(i);
  shuffle(others.begin(), static_cast<int>(others.size()));
  others.resize(kCupTeams - 1);
  others.push_back(my_team);
  // Each group gets one of the four best, one of the next four and so on.
  std::stable_sort(others.begin(), others.end(), [](int a, int b) { return strength(a) > strength(b); });
  for (int pot = 0; pot < 4; ++pot) {
    shuffle(others.begin() + pot * 4, 4);
    for (int g = 0; g < kCupGroups; ++g) team[g * 4 + pot] = static_cast<uint8_t>(others[static_cast<size_t>(pot * 4 + g)]);
  }
  for (int g = 0; g < kCupGroups; ++g) shuffle(team + g * 4, 4);
  for (int i = 0; i < kCupTeams; ++i)
    if (team[i] == my_team) me = i;
  running = true;
}

std::pair<int, int> Cup::pairing(int game) const {
  if (game < kCupGroupGames) {
    const int group = game % 8 / 2, *const plan = kPlan[game / 8 * 2 + game % 2];
    return {group * 4 + plan[0], group * 4 + plan[1]};
  }
  if (game < 28) {
    if (round < 3) return {-1, -1};
    const int* const q = kQuarters[game - 24];
    CupRow a[4], b[4];
    table(q[0], a), table(q[2], b);
    return {a[q[1]].place, b[q[3]].place};
  }
  const int before = game < 30 ? 24 + (game - 28) * 2 : 28;
  return {winner_of(before), winner_of(before + 1)};
}

int Cup::winner_of(int game) const {
  const CupScore& s = games[game];
  if (!s.played) return -1;
  const auto [a, b] = pairing(game);
  if (s.goals[0] != s.goals[1]) return s.goals[0] > s.goals[1] ? a : b;
  if (s.pens[0] != s.pens[1]) return s.pens[0] > s.pens[1] ? a : b;
  return -1;
}

void Cup::table(int group, CupRow out[4]) const {
  for (int i = 0; i < 4; ++i) out[i] = CupRow{}, out[i].place = group * 4 + i;
  for (int g = 0; g < kCupGroupGames; ++g) {
    if (g % 8 / 2 != group || !games[g].played) continue;
    const auto [a, b] = pairing(g);
    for (int s = 0; s < 2; ++s) {
      CupRow& row = out[(s ? b : a) % 4];
      const int mine = games[g].goals[s], theirs = games[g].goals[1 - s];
      ++row.played, row.scored += mine, row.conceded += theirs;
      row.won += mine > theirs, row.drawn += mine == theirs, row.lost += mine < theirs;
      row.points += mine > theirs ? 3 : mine == theirs;
    }
  }
  // Points, goal difference, goals. After that the draw decides, which is the order of the places.
  std::stable_sort(out, out + 4, [](const CupRow& a, const CupRow& b) {
    if (a.points != b.points) return a.points > b.points;
    if (a.scored - a.conceded != b.scored - b.conceded) return a.scored - a.conceded > b.scored - b.conceded;
    return a.scored > b.scored;
  });
}

int Cup::my_game() const {
  if (!running || round >= kCupRounds) return -1;
  for (int g = first_game(round); g < first_game(round) + game_count(round); ++g)
    if (const auto [a, b] = pairing(g); a == me || b == me) return g;
  return -1;
}

int Cup::my_rival() const {
  const int g = my_game();
  if (g < 0) return -1;
  const auto [a, b] = pairing(g);
  return team[a == me ? b : a];
}

void Cup::play_others() {
  for (int g = first_game(round); g < first_game(round) + game_count(round); ++g) {
    CupScore& s = games[g];
    if (s.played) continue;
    const auto [a, b] = pairing(g);
    const float better = static_cast<float>(strength(team[a]) - strength(team[b]));
    for (int side = 0; side < 2; ++side) {
      // Poisson, by multiplying
      const float limit = std::exp(-1.4f * std::exp((side ? -.035f : .035f) * better));
      int goals = 0;
      for (float p = chance(); p > limit && goals < 9; p *= chance()) ++goals;
      s.goals[side] = static_cast<uint8_t>(goals);
    }
    if (knockout() && s.goals[0] == s.goals[1]) {
      const int lucky = chance() < .5f, less = 2 + static_cast<int>(chance() * 3);
      s.pens[lucky] = static_cast<uint8_t>(less + 1), s.pens[1 - lucky] = static_cast<uint8_t>(less);
    }
    s.played = true;
  }
  ++round;
}

void Cup::finish(int mine, int theirs, int my_pens, int their_pens) {
  const int g = my_game();
  if (g < 0) return;
  const int side = pairing(g).first == me ? 0 : 1;
  const auto small = [](int n) { return static_cast<uint8_t>(std::clamp(n, 0, kMostGoals)); };
  CupScore& s = games[g];
  s.goals[side] = small(mine), s.goals[1 - side] = small(theirs);
  s.pens[side] = small(my_pens), s.pens[1 - side] = small(their_pens);
  s.played = true;
  play_others();
  while (round < kCupRounds && my_game() < 0) play_others();
}

void Cup::punish(uint32_t yellow, uint32_t red) {
  banned = red | (yellow & booked);
  booked = (booked | yellow) & ~banned;
}

std::string Cup::save() const {
  if (!running) return "";
  std::ostringstream out;
  out << "cup_me " << me << "\ncup_level " << level << "\ncup_round " << round << "\ncup_rng " << static_cast<int32_t>(rng) << "\ncup_booked " << booked << "\ncup_banned " << banned << "\n";
  for (int i = 0; i < kCupTeams; ++i) out << "cup_team" << i << " " << static_cast<int>(team[i]) << "\n";
  for (int i = 0; i < kCupGames; ++i)
    if (const CupScore& s = games[i]; s.played) out << "cup_game" << i << " " << (s.goals[0] | s.goals[1] << 5 | s.pens[0] << 10 | s.pens[1] << 15) << "\n";
  return out.str();
}

void Cup::load(const std::string& name, int value) {
  if (name == "cup_me") me = value, running = true;
  if (name == "cup_level") level = value;
  if (name == "cup_round") round = value;
  if (name == "cup_booked") booked = static_cast<uint32_t>(value) & 0x3FFFF;
  if (name == "cup_banned") banned = static_cast<uint32_t>(value) & 0x3FFFF;
  if (name == "cup_rng") rng = static_cast<uint32_t>(value);
  for (int i = 0; i < kCupTeams; ++i)
    if (name == "cup_team" + std::to_string(i)) team[i] = static_cast<uint8_t>(std::clamp(value, 0, 255));
  for (int i = 0; i < kCupGames; ++i)
    if (name == "cup_game" + std::to_string(i)) {
      const auto part = [value](int shift) { return static_cast<uint8_t>(value >> shift & kMostGoals); };
      games[i] = {true, {part(0), part(5)}, {part(10), part(15)}};
    }
}

void Cup::check() {
  bool good = running && rng && me >= 0 && me < kCupTeams && level >= 0 && level < 3 && round >= 0 && round <= kCupRounds;
  for (int i = 0; good && i < kCupTeams; ++i) {
    good = team[i] < kTeamCount;
    for (int k = 0; k < i; ++k) good = good && team[i] != team[k];
  }
  const int done = !good ? 0 : round < kCupRounds ? first_game(round) : kCupGames;
  for (int i = 0; good && i < kCupGames; ++i) good = games[i].played == (i < done) && (i < kCupGroupGames || i >= done || winner_of(i) >= 0);
  if (good && round < kCupRounds) good = my_game() >= 0;
  if (!good) *this = Cup{};
}

}  // namespace ze
