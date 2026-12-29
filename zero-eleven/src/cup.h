// The cup: 16 teams in four groups, then quarter-finals, semi-finals and the final. One team is played by the person,
// the other matches are drawn by lot from the strength of the teams.
#pragma once

#include <cstdint>
#include <string>
#include <utility>

namespace ze {

constexpr int kCupTeams = 16, kCupGroups = 4;
constexpr int kCupGroupGames = 24, kCupGames = 31;  // then 4 quarter-finals, 2 semi-finals and the final
constexpr int kCupRounds = 6;                       // three in the groups, three after them

struct CupScore {
  bool played = false;
  uint8_t goals[2] = {0, 0}, pens[2] = {0, 0};
};
struct CupRow {
  int place = 0;  // of the team in Cup::team
  int played = 0, won = 0, drawn = 0, lost = 0, scored = 0, conceded = 0, points = 0;
};

struct Cup {
  bool running = false;
  uint8_t team[kCupTeams] = {};  // four for each group; the numbers of kTeams
  int me = 0, level = 0;
  int round = 0;  // the next to be played; kCupRounds: over
  uint32_t rng = 1;
  CupScore games[kCupGames];
  uint32_t booked = 0, banned = 0;  // of my squad, one bit each: one yellow card so far; may not play the next match

  void start(int my_team, int my_level, uint32_t seed);
  // The places of the two teams, -1 while they are not known.
  std::pair<int, int> pairing(int game) const;
  int winner_of(int game) const;  // -1: not known, or a draw
  void table(int group, CupRow out[4]) const;  // the best first
  int my_game() const;                         // in the next round; -1: out, or over
  int my_rival() const;                        // the number of the team
  bool knockout() const { return round >= 3; }
  int champion() const { return winner_of(kCupGames - 1); }
  // My match of this round is over; plays the others, and all the rest once I am out.
  void finish(int mine, int theirs, int my_pens, int their_pens);
  void punish(uint32_t yellow, uint32_t red);  // the cards of my match: two yellow ones or a red one cost the next match
  std::string save() const;
  // Takes one line of the settings file. Call check() after the last one.
  void load(const std::string& name, int value);
  void check();  // drops a cup that cannot be right

 private:
  float chance();
  void play_others();
};

int first_game(int round);
int game_count(int round);
const char* round_name(int round);

}  // namespace ze
