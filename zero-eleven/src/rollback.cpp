#include "rollback.h"

#include <algorithm>
#include <cstring>

namespace ze {
namespace {

// Three bytes for one step
uint32_t pack(const Input& i) {
  const auto nibble = [](int v) { return static_cast<uint32_t>(std::clamp(v, -kStick, kStick) + kStick); };
  return nibble(i.mx) | nibble(i.my) << 4 | static_cast<uint32_t>(i.ax + 1) << 8 | static_cast<uint32_t>(i.ay + 1) << 10 | static_cast<uint32_t>(i.pass) << 12 |
         static_cast<uint32_t>(i.shoot) << 13 | static_cast<uint32_t>(i.high) << 14 | static_cast<uint32_t>(i.sprint) << 15 |
         static_cast<uint32_t>(i.through) << 16 | static_cast<uint32_t>(i.change) << 17 | static_cast<uint32_t>(i.close) << 18 |
         static_cast<uint32_t>(i.order & 7) << 19;
}

Input unpack(uint32_t b) {
  const auto part = [b](int from, uint32_t mask, int half) { return static_cast<int8_t>(std::min(static_cast<int>(b >> from & mask), 2 * half) - half); };
  Input i;
  i.mx = part(0, 15, kStick), i.my = part(4, 15, kStick), i.ax = part(8, 3, 1), i.ay = part(10, 3, 1);
  i.pass = b >> 12 & 1, i.shoot = b >> 13 & 1, i.high = b >> 14 & 1, i.sprint = b >> 15 & 1;
  i.through = b >> 16 & 1, i.change = b >> 17 & 1, i.close = b >> 18 & 1;
  i.order = static_cast<uint8_t>(b >> 19 & 7);
  return i;
}

bool same(const Input& a, const Input& b) { return pack(a) == pack(b); }

struct Header {
  uint32_t frame, start, ack, hash_frame, hash;
  int8_t lead;
  uint8_t count;
};
constexpr size_t kHeader = 22, kKeyBytes = 3;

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
  add(m.phase), add(m.clock), add(m.timer), add(m.rng), add(m.score[0]), add(m.score[1]), add(m.active[0]), add(m.active[1]), add(m.off);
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
  ze::step(next, in);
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
  for (uint32_t i = 0; i < h.count; ++i) {
    const uint32_t key = pack(keys_[me_][at(acked_ + i)]);
    for (uint32_t k = 0; k < kKeyBytes; ++k) out[kHeader + kKeyBytes * i + k] = static_cast<uint8_t>(key >> 8 * k);
  }
  return kHeader + kKeyBytes * h.count;
}

bool Rollback::read(const uint8_t* in, size_t len) {
  if (len < kHeader) return false;
  uint32_t words[5];
  std::memcpy(words, in, sizeof words);
  const Header h{words[0], words[1], words[2], words[3], words[4], static_cast<int8_t>(in[20]), in[21]};
  // Never ahead of what I sent, never keys from beyond the ring.
  if (len != kHeader + kKeyBytes * h.count || h.ack > local_ || h.start > remote_ || h.count > 64) return false;
  acked_ = std::max(acked_, h.ack);
  const int other = 1 - me_;
  for (uint32_t i = 0; i < h.count; ++i) {
    const uint32_t f = h.start + i;
    if (f != remote_) continue;
    if (f >= told_ + 100) break;
    const uint8_t* k = in + kHeader + kKeyBytes * i;
    const Input key = unpack(k[0] | static_cast<uint32_t>(k[1]) << 8 | static_cast<uint32_t>(k[2]) << 16);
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

}  // namespace ze
