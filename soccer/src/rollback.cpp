#include "rollback.h"

#include <algorithm>
#include <cstring>

namespace zk {
namespace {

uint8_t pack(const Input& i) {
  return static_cast<uint8_t>((i.mx + 1) | (i.my + 1) << 2 | i.pass << 4 | i.shoot << 5 | i.sprint << 6 | i.high << 7);
}

Input unpack(uint8_t b) {
  Input i;
  i.mx = static_cast<int8_t>(std::min(b & 3, 2) - 1);
  i.my = static_cast<int8_t>(std::min(b >> 2 & 3, 2) - 1);
  i.pass = b >> 4 & 1, i.shoot = b >> 5 & 1, i.sprint = b >> 6 & 1, i.high = b >> 7 & 1;
  return i;
}

bool same(const Input& a, const Input& b) { return pack(a) == pack(b); }

struct Header {
  uint32_t frame, start, ack, hash_frame, hash;
  int8_t lead;
  uint8_t count;
};
constexpr size_t kHeader = 22;

}  // namespace

uint32_t fingerprint(const Match& m) {
  uint32_t h = 2166136261u;
  const auto add = [&h](const auto& value) {
    uint8_t bytes[sizeof value];
    std::memcpy(bytes, &value, sizeof value);
    for (const uint8_t b : bytes) h = (h ^ b) * 16777619u;
  };
  for (const Player& p : m.pl) add(p.p.x), add(p.p.y), add(p.v.x), add(p.v.y), add(p.stamina), add(p.act);
  add(m.ball.x), add(m.ball.y), add(m.ball.z), add(m.ball.vx), add(m.ball.vy), add(m.ball.vz), add(m.ball.owner);
  add(m.phase), add(m.clock), add(m.timer), add(m.rng), add(m.score[0]), add(m.score[1]);
  return h;
}

void Rollback::start(const Match& first, int me) {
  *this = Rollback{};
  me_ = me;
  states_[0] = first;
  states_[0].events = 0;
  local_ = remote_ = acked_ = kDelay;  // nobody can have pressed anything yet
  wrong_ = UINT32_MAX;
}

void Rollback::run(uint32_t frame) {
  const int other = 1 - me_;
  Input in[2];
  in[me_] = keys_[me_][at(frame)];
  in[other] = frame < remote_ ? keys_[other][at(frame)] : keys_[other][at(remote_ - 1)];
  used_[at(frame)] = in[other];
  Match& next = states_[at(frame + 1)];
  next = states_[at(frame)];
  next.events = 0;
  zk::step(next, in);
}

// Repeats the steps since the first wrong guess.
void Rollback::settle() {
  if (wrong_ >= frame_) {
    wrong_ = UINT32_MAX;
    return;
  }
  for (uint32_t f = wrong_; f < frame_; ++f) run(f);
  wrong_ = UINT32_MAX;
}

bool Rollback::step(const Input& mine) {
  settle();
  if (frame_ >= remote_ + kMaxAhead || local_ - acked_ > 60) return false;
  keys_[me_][at(local_++)] = mine;
  run(frame_++);
  return true;
}

bool Rollback::should_wait() {
  // Each side sees the other late by the same delay, so half of the difference is the real lead.
  if ((lead_ - their_lead_) / 2 < 1 || frame_ < rested_ + 15) return false;
  rested_ = frame_;
  return true;
}

const Match* Rollback::next_final() {
  settle();
  if (told_ >= final_frame()) return nullptr;
  ++told_;
  const Match& m = states_[at(told_)];
  if (told_ % kHashEvery == 0) {
    hash_frame_ = told_;
    hash_ = fingerprint(m);
    if (their_hash_frame_ == hash_frame_ && their_hash_ != hash_) apart_ = true;
  }
  return &m;
}

size_t Rollback::write(uint8_t* out) const {
  Header h{};
  h.frame = frame_, h.start = acked_, h.ack = remote_, h.hash_frame = hash_frame_, h.hash = hash_;
  h.lead = static_cast<int8_t>(std::clamp(lead_, -30.f, 30.f) * 4);
  h.count = static_cast<uint8_t>(local_ - acked_);
  const uint32_t words[5] = {h.frame, h.start, h.ack, h.hash_frame, h.hash};
  std::memcpy(out, words, sizeof words);
  out[20] = static_cast<uint8_t>(h.lead);
  out[21] = h.count;
  for (uint32_t i = 0; i < h.count; ++i) out[kHeader + i] = pack(keys_[me_][at(acked_ + i)]);
  return kHeader + h.count;
}

bool Rollback::read(const uint8_t* in, size_t len) {
  if (len < kHeader) return false;
  uint32_t words[5];
  std::memcpy(words, in, sizeof words);
  const Header h{words[0], words[1], words[2], words[3], words[4], static_cast<int8_t>(in[20]), in[21]};
  // Never ahead of what I sent, never keys from beyond the ring.
  if (len != kHeader + h.count || h.ack > local_ || h.start > remote_ || h.count > 64) return false;
  acked_ = std::max(acked_, h.ack);
  const int other = 1 - me_;
  for (uint32_t i = 0; i < h.count; ++i) {
    const uint32_t f = h.start + i;
    if (f != remote_) continue;
    if (f >= told_ + 100) break;
    const Input key = unpack(in[kHeader + i]);
    keys_[other][at(f)] = key;
    if (f < frame_ && !same(used_[at(f)], key)) wrong_ = std::min(wrong_, f);
    ++remote_;
  }
  const float lead = static_cast<float>(static_cast<int32_t>(frame_ - h.frame));
  lead_ += (std::clamp(lead, -30.f, 30.f) - lead_) * .08f;
  their_lead_ = static_cast<float>(h.lead) / 4;
  if (h.hash_frame >= their_hash_frame_) {
    their_hash_frame_ = h.hash_frame, their_hash_ = h.hash;
    if (hash_frame_ && their_hash_frame_ == hash_frame_ && their_hash_ != hash_) apart_ = true;
  }
  return true;
}

}  // namespace zk
