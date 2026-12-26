#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <string>

#include "sim/bytes.h"

// The data format of DCE/RPC (NDR 2.0, little-endian), as far as DCOM and OPC need it.
namespace fieldrack::dcom {

struct Guid {
  std::array<uint8_t, 16> b{};  // as on the wire
  bool operator==(const Guid& o) const { return b == o.b; }
  bool operator!=(const Guid& o) const { return b != o.b; }
  bool operator<(const Guid& o) const { return b < o.b; }
  bool empty() const { return *this == Guid{}; }
};
bool parse_guid(const std::string& text, Guid& out);  // with or without braces
Guid guid(const char* text);                          // for constants
std::string guid_text(const Guid& g);                 // "{F8582CF2-...}"
Guid random_guid();

std::u16string to_utf16(const std::string& s);
std::string to_utf8(const std::u16string& s);

// Appends values, each aligned to its own size from the start of the buffer.
class NdrWriter {
 public:
  Bytes b;
  NdrWriter& align(size_t n) { while (b.size() % n) b.push_back(0); return *this; }
  NdrWriter& u8(uint8_t v) { b.push_back(v); return *this; }
  NdrWriter& u16(uint16_t v) { return raw(v); }
  NdrWriter& u32(uint32_t v) { return raw(v); }
  NdrWriter& i32(int32_t v) { return raw(static_cast<uint32_t>(v)); }
  NdrWriter& u64(uint64_t v) { return raw(v); }
  NdrWriter& f32(float v) { uint32_t u; std::memcpy(&u, &v, 4); return raw(u); }
  NdrWriter& f64(double v) { uint64_t u; std::memcpy(&u, &v, 8); return raw(u); }
  NdrWriter& guid(const Guid& g) { align(4); b.insert(b.end(), g.b.begin(), g.b.end()); return *this; }
  NdrWriter& bytes(const Bytes& v) { b.insert(b.end(), v.begin(), v.end()); return *this; }
  // The place of a pointer: what it points to follows after the structure it is in.
  NdrWriter& ptr(bool there = true) { return u32(there ? next_ += 4 : 0); }
  // A [string] wchar_t*, with its closing zero.
  NdrWriter& wstr(const std::u16string& s);
  NdrWriter& wstr(const std::string& s) { return wstr(to_utf16(s)); }
  NdrWriter& unique_wstr(const std::string* s) { ptr(s); return s ? wstr(*s) : *this; }
  void set32(size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = static_cast<uint8_t>(v >> 8 * i); }

 private:
  template <class T> NdrWriter& raw(T v) {
    align(sizeof v);
    for (size_t i = 0; i < sizeof v; ++i) b.push_back(static_cast<uint8_t>(v >> 8 * i));
    return *this;
  }
  uint32_t next_ = 0x0001fffc;
};

// Reads them back. Past the end it gives zeros and clears ok().
class NdrReader {
 public:
  NdrReader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
  explicit NdrReader(const Bytes& v) : NdrReader(v.data(), v.size()) {}
  bool ok() const { return ok_; }
  void fail() { ok_ = false; }
  size_t pos() const { return at_; }
  size_t left() const { return n_ - at_; }
  void align(size_t n) { while (at_ % n && at_ < n_) ++at_; }
  uint8_t u8() { return need(1) ? p_[at_++] : uint8_t{0}; }
  uint16_t u16() { return raw<uint16_t>(); }
  uint32_t u32() { return raw<uint32_t>(); }
  int32_t i32() { return static_cast<int32_t>(raw<uint32_t>()); }
  uint64_t u64() { return raw<uint64_t>(); }
  float f32() { const uint32_t u = u32(); float v; std::memcpy(&v, &u, 4); return v; }
  double f64() { const uint64_t u = u64(); double v; std::memcpy(&v, &u, 8); return v; }
  Guid guid() {
    align(4);
    Guid g;
    if (need(16)) std::memcpy(g.b.data(), p_ + at_, 16), at_ += 16;
    return g;
  }
  bool ptr() { return u32() != 0; }
  Bytes bytes(size_t n) {
    if (!need(n)) return {};
    Bytes v(p_ + at_, p_ + at_ + n);
    at_ += n;
    return v;
  }
  void skip(size_t n) { if (need(n)) at_ += n; }
  // The size in front of an array. More elements than could be there is an error.
  size_t count(size_t element) {
    const size_t n = u32();
    if (n > left() / (element ? element : 1)) return fail(), 0;
    return n;
  }
  std::string wstr();
  std::string unique_wstr() { return ptr() ? wstr() : std::string(); }

 private:
  bool need(size_t n) {
    if (ok_ && n <= n_ - at_) return true;
    ok_ = false;
    return false;
  }
  template <class T> T raw() {
    align(sizeof(T));
    if (!need(sizeof(T))) return 0;
    T v = 0;
    for (size_t i = 0; i < sizeof(T); ++i) v = static_cast<T>(v | static_cast<T>(static_cast<T>(p_[at_ + i]) << 8 * i));
    at_ += sizeof(T);
    return v;
  }
  const uint8_t* p_;
  size_t n_, at_ = 0;
  bool ok_ = true;
};

}  // namespace fieldrack::dcom
