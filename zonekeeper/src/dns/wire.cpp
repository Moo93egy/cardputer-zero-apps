#include "dns/wire.h"

#include <arpa/inet.h>

#include <cstdio>
#include <map>

namespace zonekeeper::dns {

void put16(std::string& s, uint16_t v) { s += static_cast<char>(v >> 8), s += static_cast<char>(v & 255); }
void put32(std::string& s, uint32_t v) { put16(s, static_cast<uint16_t>(v >> 16)), put16(s, static_cast<uint16_t>(v)); }

namespace {
uint8_t u8(const std::string& s, size_t i) { return static_cast<uint8_t>(s[i]); }
uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
uint32_t get32(const uint8_t* p) { return static_cast<uint32_t>(get16(p)) << 16 | get16(p + 2); }

// Reads a possibly compressed name at `off`; `off` moves behind it.
bool read_name(const uint8_t* p, size_t n, size_t& off, Name& out) {
  out.clear();
  size_t at = off;
  size_t lowest = off;  // every pointer must go further back, so there are no loops
  bool jumped = false;
  for (;;) {
    if (at >= n) return false;
    const uint8_t len = p[at];
    if ((len & 0xC0) == 0xC0) {
      if (at + 1 >= n) return false;
      const size_t to = static_cast<size_t>(len & 0x3F) << 8 | p[at + 1];
      if (!jumped) off = at + 2;
      jumped = true;
      if (to >= lowest) return false;
      lowest = at = to;
      continue;
    }
    if (len & 0xC0) return false;
    if (at + 1 + len > n) return false;
    out.append(reinterpret_cast<const char*>(p + at), 1u + len);
    if (out.size() > 255) return false;
    at += 1u + len;
    if (len == 0) break;
  }
  if (!jumped) off = at;
  return true;
}

// Copies record data and writes the names in it in full.
bool read_data(const uint8_t* p, size_t n, size_t off, size_t len, uint16_t type, std::string& out) {
  const size_t end = off + len;
  if (end > n) return false;
  size_t fixed = 0;
  int names = 0;
  switch (type) {
    case kNS: case kCNAME: case kPTR: case kDNAME: names = 1; break;
    case kSOA: names = 2; break;
    case kMX: fixed = 2, names = 1; break;
    case kSRV: fixed = 6, names = 1; break;
    default: out.assign(reinterpret_cast<const char*>(p + off), len); return true;
  }
  if (len < fixed) return false;
  out.assign(reinterpret_cast<const char*>(p + off), fixed);
  off += fixed;
  for (int i = 0; i < names; ++i) {
    Name nm;
    if (off >= end || !read_name(p, end, off, nm) || off > end) return false;
    out += nm;
  }
  const size_t rest = end - off;
  if (rest != (type == kSOA ? 20u : 0u)) return false;
  out.append(reinterpret_cast<const char*>(p + off), rest);
  return true;
}

class Writer {
 public:
  std::string out;
  void name(const Name& n) {
    size_t i = 0;
    while (i < n.size() && n[i] != 0) {
      const std::string rest = n.substr(i);
      const auto it = seen_.find(rest);
      if (it != seen_.end()) {
        put16(out, static_cast<uint16_t>(0xC000 | it->second));
        return;
      }
      if (out.size() < 0x3FFF) seen_[rest] = out.size();
      const size_t len = 1u + u8(n, i);
      out.append(n, i, len);
      i += len;
    }
    out += '\0';
  }
  void record(const Record& r) {
    name(r.name);
    put16(out, r.type), put16(out, r.cls), put32(out, r.ttl);
    put16(out, static_cast<uint16_t>(r.data.size()));
    out += r.data;
  }

 private:
  std::map<std::string, size_t> seen_;
};

std::string label_text(const std::string& n, size_t at, size_t len) {
  std::string s;
  for (size_t i = at; i < at + len; ++i) {
    const uint8_t c = u8(n, i);
    if (c == '.' || c == '\\') s += '\\', s += static_cast<char>(c);
    else if (c > 32 && c < 127) s += static_cast<char>(c);
    else {
      char b[6];
      std::snprintf(b, sizeof(b), "\\%03u", c);
      s += b;
    }
  }
  return s;
}
}  // namespace

std::string lower(const std::string& s) {
  std::string r = s;
  for (char& c : r) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
  return r;
}

bool name_from_text(const std::string& text, Name& out) {
  std::string t = text;
  out.clear();
  if (t == ".") {
    out.push_back('\0');
    return true;
  }
  if (!t.empty() && t.back() == '.') t.pop_back();
  if (t.empty()) return false;
  size_t at = 0;
  while (at <= t.size()) {
    const size_t dot = std::min(t.find('.', at), t.size());
    const size_t len = dot - at;
    if (len == 0 || len > 63) return false;
    out += static_cast<char>(len);
    out.append(t, at, len);
    at = dot + 1;
  }
  out.push_back('\0');
  return out.size() <= 255;
}

std::string name_to_text(const Name& n) {
  std::string s;
  for (size_t i = 0; i < n.size() && n[i] != 0; i += 1u + u8(n, i)) {
    if (!s.empty()) s += '.';
    s += label_text(n, i + 1, u8(n, i));
  }
  return s.empty() ? "." : s;
}

int label_count(const Name& n) {
  int c = 0;
  for (size_t i = 0; i < n.size() && n[i] != 0; i += 1u + u8(n, i)) ++c;
  return c;
}

Name parent(const Name& n) { return n.size() <= 1 ? n : n.substr(1u + u8(n, 0)); }

bool is_under(const Name& n, const Name& zone) {
  for (size_t i = 0; i < n.size(); i += 1u + u8(n, i)) {
    if (n.size() - i == zone.size()) return n.compare(i, zone.size(), zone) == 0;
    if (n[i] == 0) break;
  }
  return false;
}

Name reverse_name(uint32_t ip) {
  Name n;
  char b[64];
  std::snprintf(b, sizeof(b), "%u.%u.%u.%u.in-addr.arpa", ip & 255, ip >> 8 & 255, ip >> 16 & 255, ip >> 24);
  name_from_text(b, n);
  return n;
}

bool ip_from_reverse(const Name& n, uint32_t& ip) {
  static const Name kRoot = [] { Name r; name_from_text("in-addr.arpa", r); return r; }();
  const Name l = lower(n);
  if (label_count(l) != 6 || !is_under(l, kRoot)) return false;
  ip = 0;
  size_t i = 0;
  for (int k = 0; k < 4; ++k) {
    const std::string s = l.substr(i + 1, u8(l, i));
    if (s.empty() || s.size() > 3 || s.find_first_not_of("0123456789") != std::string::npos || std::stoi(s) > 255) return false;
    ip |= static_cast<uint32_t>(std::stoi(s)) << (8 * k);
    i += 1u + u8(l, i);
  }
  return true;
}

namespace {
const std::pair<uint16_t, const char*> kTypes[] = {
    {kA, "A"}, {kNS, "NS"}, {kCNAME, "CNAME"}, {kSOA, "SOA"}, {kPTR, "PTR"}, {kMX, "MX"}, {kTXT, "TXT"}, {kAAAA, "AAAA"},
    {kSRV, "SRV"}, {kDNAME, "DNAME"}, {kSVCB, "SVCB"}, {kHTTPS, "HTTPS"}, {kIXFR, "IXFR"}, {kAXFR, "AXFR"}, {kANY, "ANY"},
    {kCAA, "CAA"}, {35, "NAPTR"}, {43, "DS"}, {46, "RRSIG"}, {47, "NSEC"}, {48, "DNSKEY"}, {50, "NSEC3"}, {52, "TLSA"}};
}

std::string type_name(uint16_t t) {
  for (const auto& [v, s] : kTypes) if (v == t) return s;
  return "TYPE" + std::to_string(t);
}
uint16_t type_from_name(const std::string& s) {
  for (const auto& [v, n] : kTypes) if (s == n) return v;
  return 0;
}

bool ip_from_text(const std::string& s, uint32_t& ip) {
  in_addr a{};
  if (inet_pton(AF_INET, s.c_str(), &a) != 1) return false;
  ip = ntohl(a.s_addr);
  return true;
}
std::string ip_to_text(uint32_t ip) {
  char b[20];
  std::snprintf(b, sizeof(b), "%u.%u.%u.%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
  return b;
}
bool is_private(uint32_t ip) {
  return ip >> 24 == 10 || ip >> 20 == (172u << 4 | 1) || ip >> 16 == (192u << 8 | 168) || ip >> 16 == (169u << 8 | 254);
}

std::string record_text(const Record& r) {
  const std::string& d = r.data;
  const auto* p = reinterpret_cast<const uint8_t*>(d.data());
  const auto name_at = [&](size_t off) {
    Name n;
    return read_name(p, d.size(), off, n) ? name_to_text(n) : std::string("?");
  };
  switch (r.type) {
    case kA: return d.size() == 4 ? ip_to_text(get32(p)) : "?";
    case kAAAA: {
      char b[INET6_ADDRSTRLEN] = "?";
      if (d.size() == 16) inet_ntop(AF_INET6, p, b, sizeof(b));
      return b;
    }
    case kNS: case kCNAME: case kPTR: case kDNAME: return name_at(0);
    case kMX: return d.size() < 3 ? "?" : std::to_string(get16(p)) + " " + name_at(2);
    case kSRV:
      return d.size() < 7 ? "?" : std::to_string(get16(p)) + " " + std::to_string(get16(p + 2)) + " " + std::to_string(get16(p + 4)) + " " + name_at(6);
    case kSOA: {
      size_t off = 0;
      Name a, b;
      if (!read_name(p, d.size(), off, a) || !read_name(p, d.size(), off, b) || off + 20 != d.size()) return "?";
      std::string s = name_to_text(a) + " " + name_to_text(b);
      for (int i = 0; i < 5; ++i) s += " " + std::to_string(get32(p + off + 4 * i));
      return s;
    }
    case kTXT: {
      std::string s;
      for (size_t i = 0; i < d.size() && i + 1 + p[i] <= d.size(); i += 1u + p[i]) {
        for (size_t k = i + 1; k <= i + p[i]; ++k) s += p[k] >= 32 && p[k] < 127 ? d[k] : '?';
      }
      return s;
    }
    case kCAA: {
      if (d.size() < 2 || 2u + p[1] > d.size()) return "?";
      std::string s = std::to_string(p[0]) + " ";
      for (size_t k = 2; k < d.size(); ++k) {
        if (k == 2u + p[1]) s += ' ';
        s += p[k] >= 32 && p[k] < 127 ? d[k] : '?';
      }
      return s;
    }
    default: return std::to_string(d.size()) + " bytes";
  }
}

bool parse(const uint8_t* p, size_t n, Message& m, int* questions) {
  m = Message{};
  if (n < 12) return false;
  m.id = get16(p);
  const uint16_t f = get16(p + 2);
  m.qr = f >> 15 & 1, m.opcode = f >> 11 & 15, m.aa = f >> 10 & 1, m.tc = f >> 9 & 1, m.rd = f >> 8 & 1;
  m.ra = f >> 7 & 1, m.ad = f >> 5 & 1, m.cd = f >> 4 & 1, m.rcode = f & 15;
  const int qd = get16(p + 4);
  if (questions) *questions = qd;
  size_t off = 12;
  for (int i = 0; i < qd; ++i) {
    Name q;
    if (!read_name(p, n, off, q) || off + 4 > n) return false;
    if (i == 0) m.has_question = true, m.qname = q, m.qtype = get16(p + off), m.qclass = get16(p + off + 2);
    off += 4;
  }
  std::vector<Record>* const lists[] = {&m.answers, &m.authority, &m.additional};
  for (int s = 0; s < 3; ++s) {
    for (int left = get16(p + 6 + 2 * s); left > 0; --left) {
      Record r;
      if (!read_name(p, n, off, r.name) || off + 10 > n) return false;
      r.type = get16(p + off), r.cls = get16(p + off + 2), r.ttl = get32(p + off + 4);
      const size_t len = get16(p + off + 8);
      off += 10;
      if (off + len > n) return false;
      if (r.type == kOPT) {
        if (s != 2 || m.edns || r.name.size() != 1) return false;
        m.edns = true;
        m.udp_size = r.cls;
        m.edns_version = static_cast<uint8_t>(r.ttl >> 16);
        m.dnssec_ok = r.ttl >> 15 & 1;
        m.rcode = static_cast<uint16_t>(m.rcode | (r.ttl >> 24) << 4);
      } else {
        if (r.ttl >> 31) r.ttl = 0;  // RFC 2181, 8
        if (!read_data(p, n, off, len, r.type, r.data)) return false;
        lists[s]->push_back(std::move(r));
      }
      off += len;
    }
  }
  return true;
}

std::string build(const Message& m, size_t limit) {
  const auto write = [&m](bool full) {
    Writer w;
    put16(w.out, m.id);
    put16(w.out, static_cast<uint16_t>(m.qr << 15 | m.opcode << 11 | m.aa << 10 | (m.tc || !full) << 9 | m.rd << 8 | m.ra << 7 |
                                       m.ad << 5 | m.cd << 4 | (m.rcode & 15)));
    put16(w.out, m.has_question);
    put16(w.out, static_cast<uint16_t>(full ? m.answers.size() : 0));
    put16(w.out, static_cast<uint16_t>(full ? m.authority.size() : 0));
    put16(w.out, static_cast<uint16_t>((full ? m.additional.size() : 0) + (m.edns ? 1 : 0)));
    if (m.has_question) w.name(m.qname), put16(w.out, m.qtype), put16(w.out, m.qclass);
    if (full) {
      for (const auto* l : {&m.answers, &m.authority, &m.additional}) for (const auto& r : *l) w.record(r);
    }
    if (m.edns) {
      w.out += '\0';
      put16(w.out, kOPT), put16(w.out, 1232);
      put32(w.out, static_cast<uint32_t>(m.rcode >> 4) << 24 | (m.dnssec_ok ? 0x8000u : 0u));
      put16(w.out, 0);
    }
    return std::move(w.out);
  };
  std::string s = write(true);
  return s.size() > limit ? write(false) : s;
}

}  // namespace zonekeeper::dns
