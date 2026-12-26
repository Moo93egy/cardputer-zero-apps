#include "dcom/ntlm.h"

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <strings.h>
#include <unistd.h>

#include <cctype>
#include <ctime>

#include "dcom/ndr.h"

namespace fieldrack::dcom {

namespace {

constexpr uint32_t kUnicode = 0x1, kRequestTarget = 0x4, kSign = 0x10, kSeal = 0x20, kNtlm = 0x200, kAnonymous = 0x800, kAlwaysSign = 0x8000,
                   kTargetServer = 0x20000, kExtended = 0x80000, kTargetInfo = 0x800000, kVersion = 0x2000000, k128 = 0x20000000, kKeyExchange = 0x40000000,
                   k56 = 0x80000000;
constexpr uint32_t kWanted = kUnicode | kRequestTarget | kSign | kSeal | kNtlm | kAlwaysSign | kExtended | kTargetInfo | kVersion | k128 | kKeyExchange | k56;
constexpr uint32_t kNeeded = kUnicode | kNtlm | kExtended;
const Bytes kOsVersion = {10, 0, 0x61, 0x4a, 0, 0, 0, 15};

Key md5(const Bytes& data) {
  Key k;
  unsigned n = 16;
  EVP_Digest(data.data(), data.size(), k.data(), &n, EVP_md5(), nullptr);
  return k;
}
Key hmac(const Key& key, const Bytes& data) {
  Key k;
  unsigned n = 16;
  HMAC(EVP_md5(), key.data(), 16, data.data(), data.size(), k.data(), &n);
  return k;
}
void add(Bytes& b, const void* p, size_t n) {
  const auto* c = static_cast<const uint8_t*>(p);
  b.insert(b.end(), c, c + n);
}
template <class T> void add(Bytes& b, const T& v) { add(b, v.data(), v.size()); }
Bytes wide(const std::string& s) {
  Bytes b;
  for (const char16_t c : to_utf16(s)) b.push_back(static_cast<uint8_t>(c)), b.push_back(static_cast<uint8_t>(c >> 8));
  return b;
}
std::string narrow(const Bytes& b) {
  std::u16string s;
  for (size_t i = 0; i + 1 < b.size(); i += 2) s += static_cast<char16_t>(b[i] | b[i + 1] << 8);
  return to_utf8(s);
}
std::string upper(std::string s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}
uint32_t get32(const Bytes& b, size_t at) { return at + 4 <= b.size() ? b[at] | b[at + 1] << 8 | b[at + 2] << 16 | static_cast<uint32_t>(b[at + 3]) << 24 : 0; }
void put16(Bytes& b, size_t v) { b.push_back(static_cast<uint8_t>(v)), b.push_back(static_cast<uint8_t>(v >> 8)); }
void put32(Bytes& b, uint32_t v) { put16(b, v & 0xffff), put16(b, v >> 16); }
void put64(Bytes& b, uint64_t v) { put32(b, static_cast<uint32_t>(v)), put32(b, static_cast<uint32_t>(v >> 32)); }

bool is_message(const Bytes& b, uint32_t type) { return b.size() >= 32 && !std::memcmp(b.data(), "NTLMSSP", 8) && get32(b, 8) == type; }

// The variable parts: size, room and place stand at `at`.
bool field(const Bytes& b, size_t at, Bytes& out) {
  if (at + 8 > b.size()) return false;
  const size_t n = b[at] | b[at + 1] << 8, from = get32(b, at + 4);
  if (from > b.size() || n > b.size() - from) return n == 0;
  out.assign(b.begin() + static_cast<ptrdiff_t>(from), b.begin() + static_cast<ptrdiff_t>(from + n));
  return true;
}

uint64_t file_time() { return (static_cast<uint64_t>(std::time(nullptr)) + 11644473600ull) * 10000000ull; }

// The names and the time that a server tells: id, size, value.
void pair(Bytes& b, uint16_t id, const Bytes& v) { put16(b, id), put16(b, v.size()), add(b, v); }
bool find_pair(const Bytes& b, uint16_t id, Bytes& out) {
  for (size_t at = 0; at + 4 <= b.size();) {
    const int kind = b[at] | b[at + 1] << 8;
    const size_t n = static_cast<size_t>(b[at + 2] | b[at + 3] << 8);
    if (kind == 0 || at + 4 + n > b.size()) return false;
    if (kind == id) return out.assign(b.begin() + static_cast<ptrdiff_t>(at + 4), b.begin() + static_cast<ptrdiff_t>(at + 4 + n)), true;
    at += 4 + n;
  }
  return false;
}

Key owner_key(const Account& a, const std::string& user, const std::string& domain) { return hmac(md4(wide(a.password)), wide(upper(user) + domain)); }

// The fixed part of the third message, up to and with the check over all three.
constexpr size_t kMicAt = 72, kHead = 88;

Key check_all(const Key& session, const Bytes& a, const Bytes& b, Bytes c) {
  std::fill(c.begin() + kMicAt, c.begin() + kHead, uint8_t{0});
  Bytes all = a;
  add(all, b), add(all, c);
  return hmac(session, all);
}

Key side_key(const Key& session, size_t used, const char* text) {
  Bytes b(session.begin(), session.begin() + static_cast<ptrdiff_t>(used));
  add(b, text, std::strlen(text) + 1);
  return md5(b);
}

}  // namespace

Rc4::Rc4(const Key& key) {
  for (int i = 0; i < 256; ++i) s_[i] = static_cast<uint8_t>(i);
  uint8_t j = 0;
  for (int i = 0; i < 256; ++i) {
    j = static_cast<uint8_t>(j + s_[i] + key[static_cast<size_t>(i) % 16]);
    std::swap(s_[i], s_[j]);
  }
}
void Rc4::apply(uint8_t* p, size_t n) {
  while (n--) {
    j_ = static_cast<uint8_t>(j_ + s_[++i_]);
    std::swap(s_[i_], s_[j_]);
    *p++ ^= s_[static_cast<uint8_t>(s_[i_] + s_[j_])];
  }
}

// RFC 1320. OpenSSL keeps it in a module that is not always there.
Key md4(const Bytes& data) {
  uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  Bytes m = data;
  m.push_back(0x80);
  while (m.size() % 64 != 56) m.push_back(0);
  put64(m, data.size() * 8);
  const auto rol = [](uint32_t v, int n) { return v << n | v >> (32 - n); };
  constexpr int kPlace[3][16] = {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, {0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14, 3, 7, 11, 15}, {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15}};
  constexpr int kTurn[3][4] = {{3, 7, 11, 19}, {3, 5, 9, 13}, {3, 9, 11, 15}};
  constexpr uint32_t kAdd[3] = {0, 0x5a827999, 0x6ed9eba1};
  for (size_t at = 0; at < m.size(); at += 64) {
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    for (int r = 0; r < 3; ++r)
      for (int i = 0; i < 16; ++i) {
        const uint32_t f = r == 0 ? (b & c) | (~b & d) : r == 1 ? (b & c) | (b & d) | (c & d) : b ^ c ^ d;
        const uint32_t t = rol(a + f + get32(m, at + static_cast<size_t>(kPlace[r][i]) * 4) + kAdd[r], kTurn[r][i % 4]);
        a = d, d = c, c = b, b = t;
      }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d;
  }
  Bytes out;
  for (const uint32_t v : h) put32(out, v);
  Key k{};
  std::copy(out.begin(), out.end(), k.begin());
  return k;
}

NtlmSession::NtlmSession(const Key& s, bool client, uint32_t flags)
    : out_{side_key(s, 16, client ? "session key to client-to-server signing key magic constant" : "session key to server-to-client signing key magic constant"),
           Rc4(side_key(s, flags & k128 ? 16 : flags & k56 ? 7 : 5, client ? "session key to client-to-server sealing key magic constant" : "session key to server-to-client sealing key magic constant"))},
      in_{side_key(s, 16, client ? "session key to server-to-client signing key magic constant" : "session key to client-to-server signing key magic constant"),
          Rc4(side_key(s, flags & k128 ? 16 : flags & k56 ? 7 : 5, client ? "session key to server-to-client sealing key magic constant" : "session key to client-to-server sealing key magic constant"))},
      key_exchange_(flags & kKeyExchange) {}

Bytes NtlmSession::signature(Way& w, const uint8_t* message, size_t n) {
  Bytes all;
  put32(all, w.count);
  add(all, message, n);
  Key k = hmac(w.sign, all);
  if (key_exchange_) w.seal.apply(k.data(), 8);
  Bytes out;
  put32(out, 1);
  add(out, k.data(), 8);
  put32(out, w.count++);
  return out;
}

Bytes NtlmSession::protect(uint8_t* message, size_t n, size_t secret, size_t size) {
  const Bytes plain(message, message + n);
  out_.seal.apply(message + secret, size);
  return signature(out_, plain.data(), n);
}

bool NtlmSession::open(uint8_t* message, size_t n, size_t secret, size_t size, const uint8_t* sent) {
  in_.seal.apply(message + secret, size);
  const Bytes want = signature(in_, message, n);
  return !std::memcmp(want.data(), sent, kSignature);
}

Bytes NtlmClient::negotiate() {
  first_ = {'N', 'T', 'L', 'M', 'S', 'S', 'P', 0};
  put32(first_, 1);
  put32(first_, kWanted);
  for (int i = 0; i < 2; ++i) put32(first_, 0), put32(first_, 40);  // no domain and no computer name
  add(first_, kOsVersion);
  return first_;
}

Bytes NtlmClient::authenticate(const Bytes& c) {
  Bytes info;
  if (!is_message(c, 2) || c.size() < 48 || !field(c, 40, info)) return {};
  const uint32_t flags = get32(c, 20) & kWanted;
  if ((flags & kNeeded) != kNeeded) return {};
  Key base{}, session{};
  Bytes nt, lm;
  const bool nobody = account_.user.empty();
  Bytes time;
  const bool check = find_pair(info, 7, time) && time.size() == 8 && !nobody;
  if (nobody) {
    lm = {0};
  } else {
    if (time.size() != 8) time.clear(), put64(time, file_time());
    // The server's names come back, with a mark that this message carries a check over all three.
    Bytes names;
    for (size_t at = 0; at + 4 <= info.size();) {
      const size_t n = 4 + static_cast<size_t>(info[at + 2] | info[at + 3] << 8);
      if ((info[at] | info[at + 1]) == 0 || at + n > info.size()) break;
      if ((info[at] | info[at + 1] << 8) != 6) names.insert(names.end(), info.begin() + static_cast<ptrdiff_t>(at), info.begin() + static_cast<ptrdiff_t>(at + n));
      at += n;
    }
    if (check) pair(names, 6, {2, 0, 0, 0});
    put32(names, 0);
    Bytes blob = {1, 1, 0, 0, 0, 0, 0, 0};
    add(blob, time);
    uint8_t own[8];
    RAND_bytes(own, 8);
    add(blob, own, 8);
    put32(blob, 0);
    add(blob, names);
    put32(blob, 0);
    const Key owner = owner_key(account_, account_.user, account_.domain);
    Bytes asked(c.begin() + 24, c.begin() + 32);
    add(asked, blob);
    const Key proof = hmac(owner, asked);
    add(nt, proof), add(nt, blob);
    lm.assign(24, 0);
    if (!check) {
      Bytes both(c.begin() + 24, c.begin() + 32);
      add(both, own, 8);
      const Key l = hmac(owner, both);
      std::copy(l.begin(), l.end(), lm.begin());
      std::copy(own, own + 8, lm.begin() + 16);
    }
    base = hmac(owner, Bytes(proof.begin(), proof.end()));
  }
  Bytes sent;
  session = base;
  if (flags & kKeyExchange) {
    RAND_bytes(session.data(), 16);
    add(sent, session);
    Rc4(base).apply(sent.data(), 16);
  }
  char host[64] = "";
  gethostname(host, sizeof host - 1);
  const Bytes parts[6] = {lm, nt, wide(account_.domain), wide(account_.user), wide(upper(host)), sent};
  Bytes m = {'N', 'T', 'L', 'M', 'S', 'S', 'P', 0}, tail;
  put32(m, 3);
  // The place of the text comes first, then the answers.
  size_t at[6], next = kHead;
  for (const int i : {2, 3, 4, 0, 1, 5}) at[i] = next, next += parts[i].size(), add(tail, parts[i]);
  for (int i = 0; i < 6; ++i) put16(m, parts[i].size()), put16(m, parts[i].size()), put32(m, static_cast<uint32_t>(at[i]));
  put32(m, flags | (nobody ? kAnonymous : 0));
  add(m, kOsVersion);
  m.resize(kHead);
  add(m, tail);
  if (check) {
    const Key k = check_all(session, first_, c, m);
    std::copy(k.begin(), k.end(), m.begin() + kMicAt);
  }
  this->session = std::make_unique<NtlmSession>(session, true, flags);
  return m;
}

Bytes NtlmServer::challenge(const Bytes& negotiate) {
  if (!is_message(negotiate, 1) && !(negotiate.size() >= 16 && !std::memcmp(negotiate.data(), "NTLMSSP", 8) && get32(negotiate, 8) == 1)) return {};
  const uint32_t asked = get32(negotiate, 12);
  if ((asked & kNeeded) != kNeeded) return {};
  first_ = negotiate;
  char host[64] = "";
  gethostname(host, sizeof host - 1);
  const std::string low = host;
  const std::string name = upper(low.substr(0, std::min<size_t>(15, low.find('.'))));
  Bytes info;
  pair(info, 2, wide(name)), pair(info, 1, wide(name)), pair(info, 4, wide(low)), pair(info, 3, wide(low));
  Bytes now;
  put64(now, file_time());
  pair(info, 7, now);
  put32(info, 0);
  const Bytes target = wide(name);
  Bytes m = {'N', 'T', 'L', 'M', 'S', 'S', 'P', 0};
  put32(m, 2);
  put16(m, target.size()), put16(m, target.size()), put32(m, 56);
  put32(m, (asked & kWanted) | kTargetInfo | kTargetServer);
  m.resize(32);
  RAND_bytes(m.data() + 24, 8);
  put64(m, 0);
  put16(m, info.size()), put16(m, info.size()), put32(m, static_cast<uint32_t>(56 + target.size()));
  add(m, kOsVersion);
  add(m, target), add(m, info);
  return second_ = m;
}

std::string NtlmServer::check(const Bytes& m) {
  Bytes lm, nt, domain, name, sent;
  if (second_.empty() || !is_message(m, 3) || m.size() < 64 || !field(m, 12, lm) || !field(m, 20, nt) || !field(m, 28, domain) || !field(m, 36, name) || !field(m, 52, sent)) return "a damaged sign-in message";
  const uint32_t flags = get32(m, 60);
  if ((flags & kNeeded) != kNeeded) return "the sign-in is too old, NTLM version 2 is needed";
  Key base{};
  user = narrow(name);
  if (user.empty() && nt.empty()) {
    if (!account_.user.empty()) return "nobody signed in, a user name is needed";
  } else {
    if (account_.user.empty()) return "\"" + user + "\" signed in, but no user is set up here";
    if (strcasecmp(user.c_str(), account_.user.c_str()) != 0) return "\"" + user + "\" is not the user set up here";
    if (nt.size() < 44) return "the sign-in is too old, NTLM version 2 is needed";
    const Key owner = owner_key(account_, user, narrow(domain));
    Bytes asked(second_.begin() + 24, second_.begin() + 32);
    asked.insert(asked.end(), nt.begin() + 16, nt.end());
    const Key proof = hmac(owner, asked);
    if (!std::equal(proof.begin(), proof.end(), nt.begin())) return "wrong password for \"" + user + "\"";
    base = hmac(owner, Bytes(proof.begin(), proof.end()));
  }
  Key key = base;
  if (flags & kKeyExchange) {
    if (sent.size() != 16) return "a damaged sign-in message";
    std::copy(sent.begin(), sent.end(), key.begin());
    Rc4(base).apply(key.data(), 16);
  }
  Bytes mark;
  if (nt.size() > 44 && find_pair(Bytes(nt.begin() + 44, nt.end()), 6, mark) && !mark.empty() && mark[0] & 2) {
    if (m.size() < kHead) return "a damaged sign-in message";
    const Key k = check_all(key, first_, second_, m);
    if (!std::equal(k.begin(), k.end(), m.begin() + kMicAt)) return "somebody changed the sign-in on its way";
  }
  session = std::make_unique<NtlmSession>(key, false, flags);
  return "";
}

}  // namespace fieldrack::dcom
