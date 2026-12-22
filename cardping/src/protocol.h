// The CardPing_Multi wire format, byte for byte as the Cardputer / Cardputer ADV firmware sends it
// (packed structs, little endian, UDP port 41000). Do not change the packets 1-5: that is what lets
// a Cardputer Zero play against an ADV running the original firmware.
#pragma once

#include <cstddef>
#include <cstdint>

namespace cardping::proto {

constexpr uint16_t kPort = 41000;
constexpr size_t kNameLen = 16;  // includes the final NUL, so 15 characters travel

enum class Type : uint8_t {
  Join = 1,     // client -> broadcast, every 800 ms while searching
  JoinAck = 2,  // host -> client
  State = 3,    // host -> client, about 30 per second
  Paddle = 4,   // client -> host, at least every 45 ms while playing
  Start = 5,    // host -> client, new match
  Leave = 6,    // new on the Zero: the player quit. The original firmware ignores unknown types.
};

constexpr uint8_t kFlagMatchActive = 0x01;
constexpr uint8_t kFlagWaitingServe = 0x02;
constexpr uint8_t kFlagGameOver = 0x04;
constexpr uint8_t kFlagPaused = 0x08;

#pragma pack(push, 1)
struct Name {  // Join and JoinAck
  uint8_t type;
  char name[kNameLen];
};
struct Start {
  uint8_t type;
  uint32_t seed;
};
struct Paddle {
  uint8_t type;
  float y;
};
struct State {
  uint8_t type;
  uint8_t flags;
  uint8_t host_score;
  uint8_t client_score;
  uint32_t frame_id;
  float ball_x, ball_y;
  float ball_vx, ball_vy;
  float host_y, client_y;
};
struct Leave {
  uint8_t type;
};
#pragma pack(pop)

static_assert(sizeof(Name) == 17 && sizeof(Start) == 5 && sizeof(Paddle) == 5 && sizeof(State) == 32,
              "wire format changed");
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the packets are sent as they are in memory");

}  // namespace cardping::proto
