// The national teams, with their squads. The players are real people; every number about them is this project's own estimate.
#pragma once

#include <cstdint>

#include "sim.h"

namespace ze {

struct Kit {
  uint32_t shirt, shorts, socks;  // 0xRRGGBB
};
constexpr int kWeathers = 4;  // see Weather in render.h
constexpr int kSquad = 18;  // eleven and a bench of seven

struct Person {
  const char* name;
  Role role;
  uint8_t number, rating;
  char gift;  // what he does better than his rating says: p pace, s shot, c passes, t tackles, d dribbles; or ' '
};
struct Team {
  const char* name;
  const char* code;   // three letters for the score display
  uint8_t group;      // index into kGroups
  Kit home, away;
  uint8_t formation;  // index into kFormations
  Person squad[kSquad];
};

constexpr const char* kGroups[] = {"Africa", "Asia, Oceania", "Europe 1", "Europe 2", "North America", "South America"};
constexpr int kGroupCount = 6, kTeamsPerGroup = 6, kTeamCount = kGroupCount * kTeamsPerGroup;
extern const Team kTeams[kTeamCount];

// Who takes the kicks, and the captain: places in the squad, -1 for whoever suits best
enum class Job : uint8_t { Captain, Penalty, FreeNear, FreeFar, CornerLeft, CornerRight };
constexpr int kJobs = 6;

// How a team lines up: places 0..10 of the formation, then the bench. The numbers are places in the squad.
// Only single bytes, so that it can be stored and sent as it is.
struct Sheet {
  uint8_t formation = 0, second = 0;
  int8_t push = 0;
  uint8_t automatic = 1, manual = 0;
  uint8_t key[kOrderKeys] = {};  // Order
  uint8_t line[kSquad] = {};
  int8_t will[kTeam] = {};       // these four as in Plan
  uint8_t mark[kTeam] = {};
  int8_t ahead[kTeam] = {}, aside[kTeam] = {};
  int8_t job[kJobs] = {-1, -1, -1, -1, -1, -1};
};
constexpr int kSheetBytes = static_cast<int>(sizeof(Sheet));
constexpr int kMostMoved = 6;    // steps a place can be moved, see kDepthStep and kSideStep
Sheet best_sheet(const Team& team);  // with the formation and the strategies that suit the team
int doer(const Team& team, const Sheet& sheet, Job job);  // the place 0..10 of the man for it
void line_up(const Team& team, Sheet& sheet);  // the best player for every place of its formation
bool valid(const Sheet& sheet);                // every player once, a formation that exists

const char* role_name(Role role);
Skill skill_of(const Person& person, Role place);  // a little less in a strange place
int rating_in(const Person& person, Role place);
// Before or during a match. `form`: how everybody of the squad feels today, -2..2.
void put_on(Match& m, int side, const Team& team, const Sheet& sheet, const int8_t* form = nullptr);
const char* order_name(Order o);
const char* order_words(Order o);  // what it does, in one line

struct Bars {
  int attack, midfield, defence, overall;  // 0..99
};
Bars bars_of(const Team& team);
// True if the second team should change its shirts against the first.
bool clash(const Kit& a, const Kit& b);

}  // namespace ze
