#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace fieldrack {

using Bytes = std::vector<uint8_t>;

// Appends integers to a buffer, big-endian (the wire order of Modbus and PROFINET).
class Writer {
 public:
  Bytes b;
  size_t size() const { return b.size(); }
  Writer& u8(unsigned v) { b.push_back(static_cast<uint8_t>(v)); return *this; }
  Writer& u16(unsigned v) { return u8(v >> 8).u8(v); }
  Writer& u32(uint32_t v) { return u16(v >> 16).u16(v & 0xffff); }
  Writer& bytes(const void* p, size_t n) {
    const auto* c = static_cast<const uint8_t*>(p);
    b.insert(b.end(), c, c + n);
    return *this;
  }
  Writer& bytes(const Bytes& v) { return bytes(v.data(), v.size()); }
  Writer& text(const std::string& s) { return bytes(s.data(), s.size()); }
  // Exactly n characters: cut, or filled with `pad`.
  Writer& padded(const std::string& s, size_t n, char pad = ' ') {
    for (size_t i = 0; i < n; ++i) u8(static_cast<uint8_t>(i < s.size() ? s[i] : pad));
    return *this;
  }
  Writer& zeros(size_t n) { b.insert(b.end(), n, 0); return *this; }
  Writer& align(size_t n) { while (b.size() % n) b.push_back(0); return *this; }
  void set16(size_t at, unsigned v) {
    b[at] = static_cast<uint8_t>(v >> 8);
    b[at + 1] = static_cast<uint8_t>(v);
  }
};

// Reads integers from a buffer. Reading past the end returns zeros and clears ok(), so a parser
// can read a whole block and check once.
class Reader {
 public:
  Reader(const uint8_t* p, size_t n, bool little = false) : p_(p), n_(n), little_(little) {}
  explicit Reader(const Bytes& b) : Reader(b.data(), b.size()) {}
  bool ok() const { return ok_; }
  size_t pos() const { return at_; }
  size_t left() const { return n_ - at_; }
  const uint8_t* here() const { return p_ + at_; }
  uint8_t u8() { return need(1) ? p_[at_++] : uint8_t{0}; }
  uint16_t u16() {
    if (!need(2)) return 0;
    const uint16_t a = p_[at_], b = p_[at_ + 1];
    at_ += 2;
    return static_cast<uint16_t>(little_ ? b << 8 | a : a << 8 | b);
  }
  uint32_t u32() {
    if (!need(4)) return 0;
    const uint32_t a = u16(), b = u16();
    return little_ ? b << 16 | a : a << 16 | b;
  }
  Bytes bytes(size_t n) {
    if (!need(n)) return {};
    Bytes v(p_ + at_, p_ + at_ + n);
    at_ += n;
    return v;
  }
  std::string text(size_t n) {
    const Bytes v = bytes(n);
    return std::string(v.begin(), v.end());
  }
  void skip(size_t n) { if (need(n)) at_ += n; }
  void align(size_t n) { while (at_ % n && at_ < n_) ++at_; }
  // A reader over the next n bytes, which this reader steps over.
  Reader sub(size_t n) {
    if (!need(n)) return Reader(p_ + n_, 0, little_);
    Reader r(p_ + at_, n, little_);
    at_ += n;
    return r;
  }

 private:
  bool need(size_t n) {
    if (ok_ && n <= n_ - at_) return true;
    ok_ = false;
    return false;
  }
  const uint8_t* p_;
  size_t n_;
  size_t at_ = 0;
  bool little_;
  bool ok_ = true;
};

}  // namespace fieldrack
