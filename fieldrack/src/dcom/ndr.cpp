#include "dcom/ndr.h"

#include <openssl/rand.h>

#include <cctype>
#include <cstdio>

namespace fieldrack::dcom {

namespace {
// The first three groups of a GUID are little-endian numbers on the wire.
constexpr int kOrder[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
}  // namespace

bool parse_guid(const std::string& text, Guid& out) {
  std::string hex;
  for (const char c : text) {
    if (std::isxdigit(static_cast<unsigned char>(c))) hex += c;
    else if (c != '-' && c != '{' && c != '}' && c != ' ') return false;
  }
  if (hex.size() != 32) return false;
  for (int i = 0; i < 16; ++i) out.b[kOrder[i]] = static_cast<uint8_t>(std::stoi(hex.substr(2 * i, 2), nullptr, 16));
  return true;
}

Guid guid(const char* text) {
  Guid g;
  parse_guid(text, g);
  return g;
}

std::string guid_text(const Guid& g) {
  std::string s = "{";
  char two[3];
  for (int i = 0; i < 16; ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) s += '-';
    std::snprintf(two, sizeof two, "%02X", g.b[kOrder[i]]);
    s += two;
  }
  return s + "}";
}

Guid random_guid() {
  Guid g;
  RAND_bytes(g.b.data(), 16);
  g.b[7] = static_cast<uint8_t>((g.b[7] & 0x0f) | 0x40);
  g.b[8] = static_cast<uint8_t>((g.b[8] & 0x3f) | 0x80);
  return g;
}

std::u16string to_utf16(const std::string& s) {
  std::u16string out;
  for (size_t i = 0; i < s.size();) {
    const auto c = static_cast<unsigned char>(s[i]);
    const int n = c < 0x80 ? 1 : c >> 5 == 6 ? 2 : c >> 4 == 14 ? 3 : c >> 3 == 30 ? 4 : 0;
    uint32_t v = n == 1 ? c : n ? c & (0x7f >> n) : 0xfffd;
    if (!n || i + static_cast<size_t>(n) > s.size()) {
      out += char16_t{0xfffd};
      ++i;
      continue;
    }
    for (int k = 1; k < n; ++k) v = v << 6 | (static_cast<unsigned char>(s[i + static_cast<size_t>(k)]) & 0x3f);
    if (v >= 0x10000) out += static_cast<char16_t>(0xd800 + ((v - 0x10000) >> 10)), out += static_cast<char16_t>(0xdc00 + ((v - 0x10000) & 0x3ff));
    else out += static_cast<char16_t>(v);
    i += static_cast<size_t>(n);
  }
  return out;
}

std::string to_utf8(const std::u16string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    uint32_t v = s[i];
    if (v >= 0xd800 && v < 0xdc00 && i + 1 < s.size() && s[i + 1] >= 0xdc00 && s[i + 1] < 0xe000) v = 0x10000 + ((v - 0xd800) << 10) + (s[++i] - 0xdc00u);
    else if (v >= 0xd800 && v < 0xe000) v = 0xfffd;
    const auto add = [&out](uint32_t x) { out += static_cast<char>(x); };
    if (v < 0x80) add(v);
    else if (v < 0x800) add(0xc0 | v >> 6), add(0x80 | (v & 63));
    else if (v < 0x10000) add(0xe0 | v >> 12), add(0x80 | (v >> 6 & 63)), add(0x80 | (v & 63));
    else add(0xf0 | v >> 18), add(0x80 | (v >> 12 & 63)), add(0x80 | (v >> 6 & 63)), add(0x80 | (v & 63));
  }
  return out;
}

NdrWriter& NdrWriter::wstr(const std::u16string& s) {
  const auto n = static_cast<uint32_t>(s.size() + 1);
  u32(n).u32(0).u32(n);
  for (const char16_t c : s) u16(c);
  return u16(0);
}

std::string NdrReader::wstr() {
  u32();  // room for
  const uint32_t skip = u32();
  const size_t n = count(2);
  if (skip) fail();
  std::u16string s;
  for (size_t i = 0; i < n && ok_; ++i) s += static_cast<char16_t>(u16());
  if (const auto end = s.find(u'\0'); end != s.npos) s.resize(end);
  return to_utf8(s);
}

}  // namespace fieldrack::dcom
