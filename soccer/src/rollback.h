// One match on two devices. Both run the whole match and send each other only the pressed keys. The other
// player's keys arrive late, so they are guessed (still holding the same ones); if the guess was wrong, the
// match goes back to that moment and runs forward again. The player's own keys therefore feel immediate.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "sim.h"

namespace zk {

class Rollback {
 public:
  static constexpr int kDelay = 2;      // steps between a key and its effect: most guesses become unnecessary
  static constexpr int kMaxAhead = 12;  // steps to run on guesses before waiting for the other device
  static constexpr size_t kMaxPacket = 256;

  void start(const Match& first, int me);
  // Runs one step with my keys. False: it had to wait, call again later.
  bool step(const Input& mine);
  // True now and then for the device that is ahead: leave out one step.
  bool should_wait();

  // The keys the other side has not confirmed yet, for one datagram.
  size_t write(uint8_t* out) const;
  // False if the datagram makes no sense.
  bool read(const uint8_t* in, size_t len);

  const Match& now() const { return states_[at(frame_)]; }  // partly guessed
  // The next state that is final, in order, or null. Goals and whistles are taken from these.
  const Match* next_final();
  uint32_t frame() const { return frame_; }
  bool apart() const { return apart_; }  // the two matches are no longer the same

 private:
  static constexpr uint32_t kRing = 128, kHashEvery = 30;
  static size_t at(uint32_t frame) { return frame % kRing; }
  void settle();
  void run(uint32_t frame);
  uint32_t final_frame() const { return remote_ < frame_ ? remote_ : frame_; }

  std::array<Match, kRing> states_;  // before each step
  std::array<Input, kRing> keys_[2];
  std::array<Input, kRing> used_;    // what was guessed or known for the other side
  int me_ = 0;
  uint32_t frame_ = 0;     // the next step
  uint32_t local_ = 0;     // my keys are known before this step
  uint32_t remote_ = 0;    // theirs too
  uint32_t acked_ = 0;     // mine that they have
  uint32_t wrong_ = 0;     // the first step that ran on a wrong guess
  uint32_t told_ = 0;      // final states handed out
  uint32_t rested_ = 0;
  float lead_ = 0, their_lead_ = 0;
  uint32_t hash_frame_ = 0, hash_ = 0, their_hash_frame_ = 0, their_hash_ = 0;
  bool apart_ = false;
};

uint32_t fingerprint(const Match& m);

}  // namespace zk
