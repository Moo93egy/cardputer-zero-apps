#include "web/auth.h"

#include <sys/random.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace zerorouter::web {
namespace {
constexpr uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
uint32_t rotate(uint32_t v, int n) { return v >> n | v << (32 - n); }

struct State {
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  void block(const uint8_t* p) {
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; ++i) w[i] = static_cast<uint32_t>(p[i * 4]) << 24 | static_cast<uint32_t>(p[i * 4 + 1]) << 16 | static_cast<uint32_t>(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; ++i) {
      const uint32_t a = w[i - 15], b = w[i - 2];
      w[i] = w[i - 16] + (rotate(a, 7) ^ rotate(a, 18) ^ a >> 3) + w[i - 7] + (rotate(b, 17) ^ rotate(b, 19) ^ b >> 10);
    }
    std::memcpy(v, h, sizeof(v));
    for (int i = 0; i < 64; ++i) {
      const uint32_t t1 = v[7] + (rotate(v[4], 6) ^ rotate(v[4], 11) ^ rotate(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
      const uint32_t t2 = (rotate(v[0], 2) ^ rotate(v[0], 13) ^ rotate(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
      std::memmove(v + 1, v, 28);
      v[4] += t1, v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; ++i) h[i] += v[i];
  }
};
std::string finish(State s, const std::string& rest, uint64_t total) {
  std::string t = rest + '\x80';
  while (t.size() % 64 != 56) t += '\0';
  for (int i = 7; i >= 0; --i) t += static_cast<char>(total * 8 >> (i * 8));
  for (size_t i = 0; i < t.size(); i += 64) s.block(reinterpret_cast<const uint8_t*>(t.data()) + i);
  std::string out;
  for (const uint32_t v : s.h) for (int i = 3; i >= 0; --i) out += static_cast<char>(v >> (i * 8));
  return out;
}
}  // namespace

std::string sha256(const std::string& data) {
  State s;
  const size_t whole = data.size() / 64 * 64;
  for (size_t i = 0; i < whole; i += 64) s.block(reinterpret_cast<const uint8_t*>(data.data()) + i);
  return finish(s, data.substr(whole), data.size());
}

std::string pbkdf2(const std::string& password, const std::string& salt, int rounds) {
  std::string key = password.size() > 64 ? sha256(password) : password;
  key.resize(64, '\0');
  std::string in = key, out = key;
  for (auto& c : in) c = static_cast<char>(c ^ 0x36);
  for (auto& c : out) c = static_cast<char>(c ^ 0x5c);
  State si, so;  // the key's part is the same each time
  si.block(reinterpret_cast<const uint8_t*>(in.data())), so.block(reinterpret_cast<const uint8_t*>(out.data()));
  const auto mac = [&](const std::string& m) {
    State s = si;
    const size_t whole = m.size() / 64 * 64;
    for (size_t i = 0; i < whole; i += 64) s.block(reinterpret_cast<const uint8_t*>(m.data()) + i);
    return finish(so, finish(s, m.substr(whole), 64 + m.size()), 96);
  };
  std::string u = mac(salt + std::string("\0\0\0\1", 4)), r = u;
  for (int i = 1; i < rounds; ++i) {
    u = mac(u);
    for (size_t k = 0; k < 32; ++k) r[k] = static_cast<char>(r[k] ^ u[k]);
  }
  return r;
}

std::string hex(const std::string& b) {
  std::string o;
  for (const unsigned char c : b) o += "0123456789abcdef"[c >> 4], o += "0123456789abcdef"[c & 15];
  return o;
}
std::string random_hex(size_t n) {
  std::string b(n, '\0');
  if (getrandom(b.data(), n, 0) != static_cast<ssize_t>(n)) throw std::runtime_error("no random numbers");
  return hex(b);
}

std::string hash_password(const std::string& password) {
  constexpr int rounds = 60000;  // about 0.1 to 0.2 s on the Zero
  const std::string salt = random_hex(16);
  return std::to_string(rounds) + "$" + salt + "$" + hex(pbkdf2(password, salt, rounds));
}
bool check_password(const std::string& password, const std::string& hash) {
  const size_t a = hash.find('$'), b = a == std::string::npos ? a : hash.find('$', a + 1);
  if (b == std::string::npos) return false;
  const int rounds = std::atoi(hash.c_str());
  if (rounds < 1 || rounds > 10000000) return false;
  const std::string got = hex(pbkdf2(password, hash.substr(a + 1, b - a - 1), rounds)), want = hash.substr(b + 1);
  if (got.size() != want.size()) return false;
  unsigned diff = 0;
  for (size_t i = 0; i < got.size(); ++i) diff |= static_cast<unsigned>(got[i] ^ want[i]);
  return diff == 0;
}

std::string Sessions::open(int64_t now) {
  if (open_.size() >= 20) open_.erase(std::min_element(open_.begin(), open_.end(), [](const auto& a, const auto& b) { return a.second < b.second; }));
  const std::string t = random_hex(24);
  open_[t] = now;
  return t;
}
bool Sessions::valid(const std::string& token, int64_t now) {
  const auto it = open_.find(token);
  if (it == open_.end()) return false;
  if (now - it->second > 3600) return open_.erase(it), false;
  it->second = now;
  return true;
}
int Sessions::wait(const std::string& who, int64_t now) const {
  const auto it = wrong_.find(who);
  return it == wrong_.end() || it->second.until <= now ? 0 : static_cast<int>(it->second.until - now);
}
void Sessions::failed(const std::string& who, int64_t now) {
  if (wrong_.size() > 200) wrong_.clear();
  Wrong& w = wrong_[who];
  if (++w.count >= 5) w.until = now + std::min(30 << std::min(w.count - 5, 5), 900);
}

}  // namespace zerorouter::web
