// The teams: 30 countries, five from each continent, and five invented big clubs.
// All players and clubs are made up.
#pragma once

#include <cstdint>

#include "sim.h"

namespace zk {

struct Kit {
  uint32_t shirt, shorts, socks;  // 0xRRGGBB
};
struct Team {
  const char* name;
  const char* code;  // three letters for the score display
  uint8_t group;     // index into kGroups
  Kit home, away;
  uint8_t speed, shot, defence;  // 1..5, shown as bars
  const char* players[kTeam];    // the goalkeeper first
};

constexpr const char* kGroups[] = {"Africa", "Asia", "Europe", "North America", "South America", "Oceania", "Clubs"};
constexpr int kGroupCount = 7, kTeamsPerGroup = 5, kTeamCount = kGroupCount * kTeamsPerGroup;
extern const Team kTeams[kTeamCount];

Stats stats_of(const Team& team);
// True if the second team should change its shirts against the first.
bool clash(const Kit& a, const Kit& b);

}  // namespace zk
