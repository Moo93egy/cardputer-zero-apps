#include "pve/rfb.h"

#include <algorithm>
#include <cstring>

namespace proxzero::rfb {
namespace {

// ---------- DES (FIPS 46-3), one block, encryption only ----------

const uint8_t kIP[64] = {58, 50, 42, 34, 26, 18, 10, 2, 60, 52, 44, 36, 28, 20, 12, 4, 62, 54, 46, 38, 30, 22,
                         14, 6,  64, 56, 48, 40, 32, 24, 16, 8, 57, 49, 41, 33, 25, 17, 9,  1,  59, 51, 43, 35,
                         27, 19, 11, 3,  61, 53, 45, 37, 29, 21, 13, 5, 63, 55, 47, 39, 31, 23, 15, 7};
const uint8_t kFP[64] = {40, 8, 48, 16, 56, 24, 64, 32, 39, 7, 47, 15, 55, 23, 63, 31, 38, 6, 46, 14, 54, 22,
                         62, 30, 37, 5, 45, 13, 53, 21, 61, 29, 36, 4, 44, 12, 52, 20, 60, 28, 35, 3, 43, 11,
                         51, 19, 59, 27, 34, 2, 42, 10, 50, 18, 58, 26, 33, 1, 41, 9, 49, 17, 57, 25};
const uint8_t kE[48] = {32, 1,  2,  3,  4,  5,  4,  5,  6,  7,  8,  9,  8,  9,  10, 11,
                        12, 13, 12, 13, 14, 15, 16, 17, 16, 17, 18, 19, 20, 21, 20, 21,
                        22, 23, 24, 25, 24, 25, 26, 27, 28, 29, 28, 29, 30, 31, 32, 1};
const uint8_t kP[32] = {16, 7, 20, 21, 29, 12, 28, 17, 1, 15, 23, 26, 5, 18, 31, 10,
                        2,  8, 24, 14, 32, 27, 3,  9,  19, 13, 30, 6, 22, 11, 4,  25};
const uint8_t kPC1[56] = {57, 49, 41, 33, 25, 17, 9,  1,  58, 50, 42, 34, 26, 18, 10, 2,  59, 51, 43,
                          35, 27, 19, 11, 3,  60, 52, 44, 36, 63, 55, 47, 39, 31, 23, 15, 7,  62, 54,
                          46, 38, 30, 22, 14, 6,  61, 53, 45, 37, 29, 21, 13, 5,  28, 20, 12, 4};
const uint8_t kPC2[48] = {14, 17, 11, 24, 1,  5,  3,  28, 15, 6,  21, 10, 23, 19, 12, 4,
                          26, 8,  16, 7,  27, 20, 13, 2,  41, 52, 31, 37, 47, 55, 30, 40,
                          51, 45, 33, 48, 44, 49, 39, 56, 34, 53, 46, 42, 50, 36, 29, 32};
const uint8_t kShifts[16] = {1, 1, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 1};
const uint8_t kS[8][64] = {
    {14, 4, 13, 1, 2, 15, 11, 8, 3, 10, 6, 12, 5, 9, 0, 7, 0, 15, 7, 4, 14, 2, 13, 1, 10, 6, 12, 11, 9, 5, 3, 8,
     4, 1, 14, 8, 13, 6, 2, 11, 15, 12, 9, 7, 3, 10, 5, 0, 15, 12, 8, 2, 4, 9, 1, 7, 5, 11, 3, 14, 10, 0, 6, 13},
    {15, 1, 8, 14, 6, 11, 3, 4, 9, 7, 2, 13, 12, 0, 5, 10, 3, 13, 4, 7, 15, 2, 8, 14, 12, 0, 1, 10, 6, 9, 11, 5,
     0, 14, 7, 11, 10, 4, 13, 1, 5, 8, 12, 6, 9, 3, 2, 15, 13, 8, 10, 1, 3, 15, 4, 2, 11, 6, 7, 12, 0, 5, 14, 9},
    {10, 0, 9, 14, 6, 3, 15, 5, 1, 13, 12, 7, 11, 4, 2, 8, 13, 7, 0, 9, 3, 4, 6, 10, 2, 8, 5, 14, 12, 11, 15, 1,
     13, 6, 4, 9, 8, 15, 3, 0, 11, 1, 2, 12, 5, 10, 14, 7, 1, 10, 13, 0, 6, 9, 8, 7, 4, 15, 14, 3, 11, 5, 2, 12},
    {7, 13, 14, 3, 0, 6, 9, 10, 1, 2, 8, 5, 11, 12, 4, 15, 13, 8, 11, 5, 6, 15, 0, 3, 4, 7, 2, 12, 1, 10, 14, 9,
     10, 6, 9, 0, 12, 11, 7, 13, 15, 1, 3, 14, 5, 2, 8, 4, 3, 15, 0, 6, 10, 1, 13, 8, 9, 4, 5, 11, 12, 7, 2, 14},
    {2, 12, 4, 1, 7, 10, 11, 6, 8, 5, 3, 15, 13, 0, 14, 9, 14, 11, 2, 12, 4, 7, 13, 1, 5, 0, 15, 10, 3, 9, 8, 6,
     4, 2, 1, 11, 10, 13, 7, 8, 15, 9, 12, 5, 6, 3, 0, 14, 11, 8, 12, 7, 1, 14, 2, 13, 6, 15, 0, 9, 10, 4, 5, 3},
    {12, 1, 10, 15, 9, 2, 6, 8, 0, 13, 3, 4, 14, 7, 5, 11, 10, 15, 4, 2, 7, 12, 9, 5, 6, 1, 13, 14, 0, 11, 3, 8,
     9, 14, 15, 5, 2, 8, 12, 3, 7, 0, 4, 10, 1, 13, 11, 6, 4, 3, 2, 12, 9, 5, 15, 10, 11, 14, 1, 7, 6, 0, 8, 13},
    {4, 11, 2, 14, 15, 0, 8, 13, 3, 12, 9, 7, 5, 10, 6, 1, 13, 0, 11, 7, 4, 9, 1, 10, 14, 3, 5, 12, 2, 15, 8, 6,
     1, 4, 11, 13, 12, 3, 7, 14, 10, 15, 6, 8, 0, 5, 9, 2, 6, 11, 13, 8, 1, 4, 10, 7, 9, 5, 0, 15, 14, 2, 3, 12},
    {13, 2, 8, 4, 6, 15, 11, 1, 10, 9, 3, 14, 5, 0, 12, 7, 1, 15, 13, 8, 10, 3, 7, 4, 12, 5, 6, 11, 0, 14, 9, 2,
     7, 11, 4, 1, 9, 12, 14, 2, 0, 6, 10, 13, 15, 3, 5, 8, 2, 1, 14, 7, 4, 10, 8, 13, 15, 12, 9, 0, 3, 5, 6, 11}};

// Bit n (1 = most significant) of a big-endian value of `width` bits.
uint64_t permute(uint64_t in, const uint8_t* table, int n, int width) {
  uint64_t out = 0;
  for (int i = 0; i < n; ++i) out = (out << 1) | ((in >> (width - table[i])) & 1);
  return out;
}

uint32_t feistel(uint32_t r, uint64_t k) {
  const uint64_t e = permute(r, kE, 48, 32) ^ k;
  uint32_t s = 0;
  for (int i = 0; i < 8; ++i) {
    const int six = static_cast<int>((e >> (42 - 6 * i)) & 0x3f);
    const int row = ((six & 0x20) >> 4) | (six & 1);
    const int col = (six >> 1) & 0xf;
    s = (s << 4) | kS[i][row * 16 + col];
  }
  return static_cast<uint32_t>(permute(s, kP, 32, 32));
}

uint8_t reverse_bits(uint8_t b) {
  b = static_cast<uint8_t>((b & 0xF0) >> 4 | (b & 0x0F) << 4);
  b = static_cast<uint8_t>((b & 0xCC) >> 2 | (b & 0x33) << 2);
  b = static_cast<uint8_t>((b & 0xAA) >> 1 | (b & 0x55) << 1);
  return b;
}

constexpr int32_t kEncRaw = 0, kEncCopyRect = 1, kEncZlib = 6, kEncDesktopSize = -223;

}  // namespace

void des_encrypt_block(const uint8_t key[8], const uint8_t in[8], uint8_t out[8]) {
  uint64_t k = 0, block = 0;
  for (int i = 0; i < 8; ++i) k = (k << 8) | key[i], block = (block << 8) | in[i];
  const uint64_t cd = permute(k, kPC1, 56, 64);
  uint32_t c = static_cast<uint32_t>(cd >> 28) & 0xfffffff, d = static_cast<uint32_t>(cd) & 0xfffffff;
  uint64_t sub[16];
  for (int i = 0; i < 16; ++i) {
    for (int s = 0; s < kShifts[i]; ++s) {
      c = ((c << 1) | (c >> 27)) & 0xfffffff;
      d = ((d << 1) | (d >> 27)) & 0xfffffff;
    }
    sub[i] = permute((uint64_t(c) << 28) | d, kPC2, 48, 56);
  }
  const uint64_t ip = permute(block, kIP, 64, 64);
  uint32_t l = static_cast<uint32_t>(ip >> 32), r = static_cast<uint32_t>(ip);
  for (int i = 0; i < 16; ++i) {
    const uint32_t t = r;
    r = l ^ feistel(r, sub[i]);
    l = t;
  }
  const uint64_t pre = (uint64_t(r) << 32) | l;
  const uint64_t fp = permute(pre, kFP, 64, 64);
  for (int i = 0; i < 8; ++i) out[i] = static_cast<uint8_t>(fp >> (56 - 8 * i));
}

std::string vnc_auth_response(const std::string& challenge, const std::string& password) {
  uint8_t key[8] = {};
  for (size_t i = 0; i < 8 && i < password.size(); ++i) key[i] = reverse_bits(static_cast<uint8_t>(password[i]));
  std::string out(16, '\0');
  for (int b = 0; b < 2; ++b) {
    uint8_t in[8], res[8];
    for (int i = 0; i < 8; ++i) in[i] = static_cast<uint8_t>(i + 8 * b < static_cast<int>(challenge.size()) ? challenge[8 * b + i] : 0);
    des_encrypt_block(key, in, res);
    std::memcpy(&out[8 * b], res, 8);
  }
  return out;
}

bool needs_shift(char c) {
  if (c >= 'A' && c <= 'Z') return true;
  return std::strchr("~!@#$%^&*()_+{}|:\"<>?", c) != nullptr && c != 0;
}

// ---------- Client ----------

Client::Client(std::string password) : password_(std::move(password)) {}

Client::~Client() {
  if (zs_init_) inflateEnd(&zs_);
}

bool Client::fail(const std::string& why) {
  error_ = why;
  state_ = State::Failed;
  return false;
}

std::string Client::take_out() {
  std::string o;
  o.swap(out_);
  return o;
}

bool Client::take_dirty() {
  const bool d = dirty_;
  dirty_ = false;
  return d;
}

bool Client::feed(const char* data, size_t n) {
  if (state_ == State::Failed) return false;
  in_.append(data, n);
  while (state_ != State::Failed && step()) {
  }
  // Drop what was used.
  if (pos_ > 0 && (pos_ > 65536 || pos_ == in_.size())) {
    in_.erase(0, pos_);
    pos_ = 0;
  }
  return state_ != State::Failed;
}

void Client::resize(int w, int h) {
  w_ = std::clamp(w, 1, 8192);
  h_ = std::clamp(h, 1, 8192);
  fb_.assign(static_cast<size_t>(w_) * static_cast<size_t>(h_), 0);
  dirty_ = true;
}

void Client::request_update(bool incremental) {
  if (state_ != State::Normal) return;
  put_u8(3);
  put_u8(incremental ? 1 : 0);
  put_u16(0);
  put_u16(0);
  put_u16(static_cast<uint16_t>(w_));
  put_u16(static_cast<uint16_t>(h_));
  waiting_ = true;
}

void Client::key(uint32_t ks, bool down) {
  if (state_ != State::Normal) return;
  put_u8(4);
  put_u8(down ? 1 : 0);
  put_u16(0);
  put_u32(ks);
}

void Client::pointer(int x, int y, uint8_t buttons) {
  if (state_ != State::Normal) return;
  put_u8(5);
  put_u8(buttons);
  put_u16(static_cast<uint16_t>(std::clamp(x, 0, w_ - 1)));
  put_u16(static_cast<uint16_t>(std::clamp(y, 0, h_ - 1)));
}

void Client::store_raw(const uint8_t* src, int x, int y, int w, int h) {
  for (int row = 0; row < h; ++row) {
    const int ty = y + row;
    if (ty < 0 || ty >= h_) continue;
    for (int col = 0; col < w; ++col) {
      const int tx = x + col;
      if (tx < 0 || tx >= w_) continue;
      const uint8_t* p = src + (static_cast<size_t>(row) * w + col) * 2;
      fb_[static_cast<size_t>(ty) * w_ + tx] = static_cast<uint16_t>(p[0] | (p[1] << 8));  // little endian
    }
  }
}

bool Client::rect() {
  if (avail() < 12) return false;
  const int x = u16(0), y = u16(2), w = u16(4), h = u16(6);
  const int32_t enc = static_cast<int32_t>(u32(8));
  const size_t raw_len = static_cast<size_t>(w) * h * 2;
  switch (enc) {
    case kEncRaw:
      if (avail() < 12 + raw_len) return false;
      store_raw(reinterpret_cast<const uint8_t*>(in_.data() + pos_ + 12), x, y, w, h);
      pos_ += 12 + raw_len;
      break;
    case kEncCopyRect: {
      if (avail() < 16) return false;
      const int sx = u16(12), sy = u16(14);
      pos_ += 16;
      if (sx + w <= w_ && sy + h <= h_ && x + w <= w_ && y + h <= h_) {
        std::vector<uint16_t> tmp(static_cast<size_t>(w) * h);
        for (int r = 0; r < h; ++r)
          std::memcpy(&tmp[static_cast<size_t>(r) * w], &fb_[static_cast<size_t>(sy + r) * w_ + sx], static_cast<size_t>(w) * 2);
        for (int r = 0; r < h; ++r)
          std::memcpy(&fb_[static_cast<size_t>(y + r) * w_ + x], &tmp[static_cast<size_t>(r) * w], static_cast<size_t>(w) * 2);
      }
      break;
    }
    case kEncZlib: {
      if (avail() < 16) return false;
      const uint32_t len = u32(12);
      if (len > (64u << 20)) return fail("VNC: bad zlib rectangle");
      if (avail() < 16 + len) return false;
      if (!zs_init_) {
        std::memset(&zs_, 0, sizeof(zs_));
        if (inflateInit(&zs_) != Z_OK) return fail("VNC: zlib failed");
        zs_init_ = true;
      }
      zbuf_.resize(raw_len);
      zs_.next_in = reinterpret_cast<Bytef*>(&in_[pos_ + 16]);
      zs_.avail_in = len;
      zs_.next_out = zbuf_.data();
      zs_.avail_out = static_cast<uInt>(raw_len);
      while (zs_.avail_out > 0) {
        const int rc = inflate(&zs_, Z_SYNC_FLUSH);
        if (rc == Z_BUF_ERROR && zs_.avail_in == 0) break;
        if (rc != Z_OK && rc != Z_STREAM_END) return fail("VNC: zlib data damaged");
        if (rc == Z_STREAM_END) break;
      }
      store_raw(zbuf_.data(), x, y, w, h);
      pos_ += 16 + len;
      break;
    }
    case kEncDesktopSize:
      pos_ += 12;
      resize(w, h);
      break;
    default:
      return fail("VNC: unsupported encoding " + std::to_string(enc));
  }
  dirty_ = true;
  return true;
}

bool Client::step() {
  switch (state_) {
    case State::Version: {
      if (avail() < 12) return false;
      const std::string v = in_.substr(pos_, 12);
      pos_ += 12;
      if (v.rfind("RFB ", 0) != 0) return fail("Not a VNC server");
      const int major = std::atoi(v.substr(4, 3).c_str());
      minor_ = std::atoi(v.substr(8, 3).c_str());
      if (major != 3) return fail("Unsupported VNC version");
      minor_ = minor_ >= 8 ? 8 : (minor_ >= 7 ? 7 : 3);
      out_ += "RFB 003.00" + std::to_string(minor_) + "\n";
      state_ = minor_ >= 7 ? State::SecTypes : State::SecType33;
      return true;
    }
    case State::SecTypes: {
      if (avail() < 1) return false;
      const int n = u8(0);
      if (n == 0) {
        state_ = State::FailReason;
        pos_ += 1;
        return true;
      }
      if (avail() < static_cast<size_t>(1 + n)) return false;
      bool none = false, vnc = false;
      for (int i = 0; i < n; ++i) {
        none = none || u8(1 + i) == 1;
        vnc = vnc || u8(1 + i) == 2;
      }
      pos_ += 1 + n;
      if (vnc && !password_.empty()) {
        put_u8(2);
        state_ = State::Challenge;
      } else if (none) {
        put_u8(1);
        if (minor_ >= 8) {
          state_ = State::SecResult;
        } else {
          put_u8(1);  // ClientInit (shared)
          state_ = State::ServerInit;
        }
      } else if (vnc) {
        put_u8(2);
        state_ = State::Challenge;
      } else {
        return fail("VNC: no supported sign-in method");
      }
      return true;
    }
    case State::SecType33: {
      if (avail() < 4) return false;
      const uint32_t t = u32(0);
      pos_ += 4;
      if (t == 0) {
        state_ = State::FailReason;
      } else if (t == 2) {
        state_ = State::Challenge;
      } else if (t == 1) {
        put_u8(1);
        state_ = State::ServerInit;
      } else {
        return fail("VNC: no supported sign-in method");
      }
      return true;
    }
    case State::Challenge: {
      if (avail() < 16) return false;
      out_ += vnc_auth_response(in_.substr(pos_, 16), password_);
      pos_ += 16;
      state_ = State::SecResult;
      return true;
    }
    case State::SecResult: {
      if (avail() < 4) return false;
      const uint32_t r = u32(0);
      pos_ += 4;
      if (r != 0) {
        if (minor_ >= 8) {
          state_ = State::FailReason;
          return true;
        }
        return fail("VNC sign-in failed");
      }
      put_u8(1);  // ClientInit: shared
      state_ = State::ServerInit;
      return true;
    }
    case State::FailReason: {
      if (avail() < 4) return false;
      const uint32_t len = std::min<uint32_t>(u32(0), 4096);
      if (avail() < 4 + len) return false;
      const std::string why = in_.substr(pos_ + 4, len);
      pos_ += 4 + len;
      return fail(why.empty() ? "VNC sign-in failed" : "VNC: " + why);
    }
    case State::ServerInit: {
      if (avail() < 24) return false;
      const uint32_t len = std::min<uint32_t>(u32(20), 4096);
      if (avail() < 24 + len) return false;
      resize(u16(0), u16(2));
      name_ = in_.substr(pos_ + 24, len);
      pos_ += 24 + len;
      state_ = State::Normal;
      // SetPixelFormat: RGB565, little endian, true colour.
      put_u8(0);
      put_u8(0), put_u8(0), put_u8(0);
      put_u8(16), put_u8(16), put_u8(0), put_u8(1);
      put_u16(31), put_u16(63), put_u16(31);
      put_u8(11), put_u8(5), put_u8(0);
      put_u8(0), put_u8(0), put_u8(0);
      // SetEncodings
      const int32_t encs[] = {kEncZlib, kEncCopyRect, kEncRaw, kEncDesktopSize};
      put_u8(2);
      put_u8(0);
      put_u16(static_cast<uint16_t>(sizeof(encs) / sizeof(encs[0])));
      for (int32_t e : encs) put_u32(static_cast<uint32_t>(e));
      request_update(false);
      return true;
    }
    case State::Normal: {
      if (in_update_) {
        if (rects_left_ == 0) {
          in_update_ = false;
          waiting_ = false;
          return true;
        }
        if (!rect()) return false;
        --rects_left_;
        return true;
      }
      if (avail() < 1) return false;
      switch (u8(0)) {
        case 0:  // FramebufferUpdate
          if (avail() < 4) return false;
          rects_left_ = u16(2);
          in_update_ = true;
          pos_ += 4;
          return true;
        case 1: {  // SetColourMapEntries
          if (avail() < 6) return false;
          const size_t n = u16(4);
          if (avail() < 6 + n * 6) return false;
          pos_ += 6 + n * 6;
          return true;
        }
        case 2: pos_ += 1; return true;  // Bell
        case 3: {  // ServerCutText
          if (avail() < 8) return false;
          const uint32_t len = u32(4);
          if (len > (1u << 20)) return fail("VNC: clipboard too big");
          if (avail() < 8 + len) return false;
          pos_ += 8 + len;
          return true;
        }
        default:
          return fail("VNC: unknown message " + std::to_string(u8(0)));
      }
    }
    case State::Failed: return false;
  }
  return false;
}

}  // namespace proxzero::rfb
