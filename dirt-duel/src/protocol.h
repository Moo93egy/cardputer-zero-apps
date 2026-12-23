// What two Dirt Duels say to each other over UDP. Every packet holds everything the sender knows about
// the match: the list of actions is the match, so a lost packet needs no repair, the next one brings it.
#pragma once

#include <cstddef>
#include <cstdint>

#include "world.h"

namespace dirtduel::proto {

constexpr uint16_t kPort = 41001;
constexpr size_t kNameLen = 16;  // includes the final NUL
constexpr size_t kMaxActions = kWeapons + 2 * kShots + 2 * kMoves;

enum class Type : uint8_t {
  Join = 1,   // looking for a host: broadcast
  State = 2,  // to the other player, several times per second
  Leave = 3,
};

#pragma pack(push, 1)
struct Packet {
  char magic[2] = {'D', 'D'};
  uint8_t version = kRulesVersion;
  uint8_t type = 0;
  uint32_t nonce = 0;  // chosen by the player who joins; both sides ignore packets without it
  char name[kNameLen] = {};
  uint32_t seed = 0;   // State from the host: the ground of match n comes from seed + n
  uint8_t match = 0;   // 0 = in the lobby
  uint8_t angle = 0, power = 0, weapon = 0;  // where the sender aims now
  uint8_t hash_at = 0;                       // the sender's battlefield after so many actions...
  uint32_t hash = 0;                         // ...has this hash
  uint8_t count = 0;
  Action actions[kMaxActions];
};
#pragma pack(pop)

static_assert(sizeof(Action) == 4 && sizeof(Packet) == 38 + 4 * kMaxActions, "wire format changed");
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the packets are sent as they are in memory");

}  // namespace dirtduel::proto
