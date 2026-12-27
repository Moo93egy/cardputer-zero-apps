#include "dns/zones.h"

#include <arpa/inet.h>

#include <algorithm>
#include <ctime>
#include <sstream>

namespace zonekeeper::dns {

using nlohmann::json;

namespace {
const char* answers_text(Answers a) { return a == Answers::All ? "all" : a == Answers::LocalOnly ? "local" : "none"; }

bool digits(const std::string& s, uint32_t max, uint32_t& v) {
  if (s.empty() || s.size() > 10 || s.find_first_not_of("0123456789") != std::string::npos) return false;
  const unsigned long long x = std::stoull(s);
  if (x > max) return false;
  v = static_cast<uint32_t>(x);
  return true;
}

// Host names and the usual service names ("_ldap._tcp", "*").
bool good_label_chars(const std::string& s) {
  return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '*' || c == '/'; });
}

std::string trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// A name inside a value: "nas" is in the zone, "nas.example.com" and "nas." are complete.
bool target_name(const std::string& s, const Name& zone, Name& out) {
  if (s.empty() || !good_label_chars(s)) return false;
  if (s.find('.') == std::string::npos) return full_name(s, zone, out);
  if (!name_from_text(s, out)) return false;
  out = lower(out);
  return true;
}
}  // namespace

json to_json(const Config& c) {
  json zones = json::array(), machines = json::array(), networks = json::array();
  for (const auto& z : c.zones) {
    json entries = json::array();
    for (const auto& e : z.entries) entries.push_back({{"name", e.name}, {"type", e.type}, {"value", e.value}, {"ttl", e.ttl}});
    zones.push_back({{"name", z.name}, {"ttl", z.ttl}, {"serial", z.serial}, {"secondaries", z.secondaries}, {"entries", entries}});
  }
  for (const auto& m : c.machines) {
    machines.push_back({{"mac", m.mac}, {"name", m.name}, {"zone", m.zone}, {"ip", m.ip}, {"follow", m.follow}, {"answers", answers_text(m.answers)}});
  }
  for (const auto& n : c.networks) networks.push_back({{"iface", n.iface}, {"subnet", n.subnet}, {"gateway", n.gateway}});
  json fixed = json::array();
  for (const auto& f : c.fixed) fixed.push_back({{"iface", f.iface}, {"address", f.address}});
  return {{"revision", c.revision}, {"enabled", c.enabled}, {"zones", zones}, {"machines", machines}, {"networks", networks}, {"fixed", fixed},
          {"upstreams", c.upstreams}, {"short_names", c.short_names}, {"keep_questions", c.keep_questions}};
}

Config from_json(const json& j) {
  Config c;
  c.revision = j.value("revision", uint64_t{0});
  c.enabled = j.value("enabled", false);
  for (const auto& z : j.value("zones", json::array())) {
    Zone o;
    o.name = z.value("name", ""), o.ttl = z.value("ttl", 300u), o.serial = z.value("serial", 1u);
    o.secondaries = z.value("secondaries", std::vector<std::string>{});
    for (const auto& e : z.value("entries", json::array())) {
      o.entries.push_back({e.value("name", ""), e.value("type", ""), e.value("value", ""), e.value("ttl", 0u)});
    }
    c.zones.push_back(std::move(o));
  }
  for (const auto& m : j.value("machines", json::array())) {
    Machine o;
    o.mac = m.value("mac", ""), o.name = m.value("name", ""), o.zone = m.value("zone", ""), o.ip = m.value("ip", "");
    o.follow = m.value("follow", true);
    const std::string a = m.value("answers", "all");
    o.answers = a == "none" ? Answers::None : a == "local" ? Answers::LocalOnly : Answers::All;
    c.machines.push_back(std::move(o));
  }
  for (const auto& n : j.value("networks", json::array())) c.networks.push_back({n.value("iface", ""), n.value("subnet", ""), n.value("gateway", "")});
  for (const auto& f : j.value("fixed", json::array())) c.fixed.push_back({f.value("iface", ""), f.value("address", "")});
  c.upstreams = j.value("upstreams", std::vector<std::string>{});
  c.short_names = j.value("short_names", true);
  c.keep_questions = j.value("keep_questions", true);
  return c;
}

bool parse_fixed(const std::string& text, uint32_t& ip, int& prefix) {
  const size_t slash = text.find('/');
  prefix = 24;
  if (slash != std::string::npos) {
    const std::string p = text.substr(slash + 1);
    if (p.empty() || p.size() > 2 || p.find_first_not_of("0123456789") != std::string::npos) return false;
    prefix = std::atoi(p.c_str());
  }
  return ip_from_text(text.substr(0, slash), ip);
}

bool good_fixed_address(uint32_t ip, int prefix) {
  const int own = ip >> 24 == 10 ? 8 : ip >> 20 == 0xAC1 ? 12 : ip >> 16 == 0xC0A8 ? 16 : 99;  // RFC 1918
  if (prefix < own || prefix > 30) return false;
  const uint32_t machine = ip & (0xFFFFFFFFu >> prefix);
  return machine != 0 && machine != 0xFFFFFFFFu >> prefix;
}

bool full_name(const std::string& name, const Name& zone, Name& out) {
  if (name == "@" || name.empty()) {
    out = lower(zone);
    return true;
  }
  if (!good_label_chars(name)) return false;
  Name n;
  if (!name_from_text(name, n)) return false;
  n = lower(n);
  if (is_under(n, lower(zone))) {
    out = n;
    return true;
  }
  if (name.back() == '.') return false;  // complete, but not in this zone
  n.pop_back();
  out = n + lower(zone);
  return out.size() <= 255;
}

bool encode_value(uint16_t type, const std::string& raw, const Name& zone, std::string& data, std::string& error) {
  const std::string value = trim(raw);
  std::stringstream ss(value);
  std::vector<std::string> w;
  for (std::string s; ss >> s;) w.push_back(s);
  data.clear();
  Name n;
  uint32_t a = 0, b = 0, c = 0;
  switch (type) {
    case kA: {
      uint32_t ip = 0;
      if (!ip_from_text(value, ip)) return error = "Type an address like 192.168.1.20", false;
      put32(data, ip);
      return true;
    }
    case kAAAA: {
      in6_addr ip{};
      if (inet_pton(AF_INET6, value.c_str(), &ip) != 1) return error = "Type an IPv6 address like fd00::20", false;
      data.assign(reinterpret_cast<const char*>(&ip), 16);
      return true;
    }
    case kCNAME: case kNS: case kPTR:
      if (w.size() != 1 || !target_name(w[0], zone, n)) return error = "Type a name like nas or www.example.com", false;
      data = n;
      return true;
    case kMX:
      if (w.size() == 1) w.insert(w.begin(), "10");
      if (w.size() != 2 || !digits(w[0], 65535, a) || !target_name(w[1], zone, n)) return error = "Type priority and server: 10 mail", false;
      put16(data, static_cast<uint16_t>(a));
      data += n;
      return true;
    case kSRV:
      if (w.size() != 4 || !digits(w[0], 65535, a) || !digits(w[1], 65535, b) || !digits(w[2], 65535, c) || !target_name(w[3], zone, n)) {
        return error = "Type priority, weight, port, server: 0 5 443 nas", false;
      }
      put16(data, static_cast<uint16_t>(a)), put16(data, static_cast<uint16_t>(b)), put16(data, static_cast<uint16_t>(c));
      data += n;
      return true;
    case kTXT:
      if (value.empty()) return error = "Type a text", false;
      for (size_t i = 0; i < value.size(); i += 255) {
        const std::string part = value.substr(i, 255);
        data += static_cast<char>(part.size());
        data += part;
      }
      return true;
    case kCAA:
      if (w.size() != 3 || !digits(w[0], 255, a) || w[1].size() > 15) return error = "Type flag, tag, value: 0 issue letsencrypt.org", false;
      data += static_cast<char>(a);
      data += static_cast<char>(w[1].size());
      data += w[1];
      if (w[2].size() >= 2 && w[2].front() == '"' && w[2].back() == '"') w[2] = w[2].substr(1, w[2].size() - 2);
      data += w[2];
      return true;
    default: error = "This record type is not supported"; return false;
  }
}

std::string check(Config& c) {
  if (c.zones.size() > 64) return "At most 64 zones";
  if (c.machines.size() > 1024) return "At most 1024 machines";
  std::set<Name> seen_zones;
  for (auto& z : c.zones) {
    Name apex;
    z.name = lower(trim(z.name));
    if (!z.name.empty() && z.name.back() == '.') z.name.pop_back();
    if (!good_label_chars(z.name) || z.name.find('*') != std::string::npos || !name_from_text(z.name, apex) || apex.size() <= 1) {
      return "\"" + z.name + "\" is not a zone name";
    }
    if (z.name == "local" || is_under(apex, Name("\5local\0", 7))) return "Names ending in .local belong to another system (mDNS). Use home.arpa";
    if (!seen_zones.insert(apex).second) return "The zone " + z.name + " exists already";
    if (z.ttl > 604800) return "A zone's answers can be kept for a week at most";
    if (z.entries.size() > 2000) return "At most 2000 records in a zone";
    if (z.secondaries.size() > 8) return "At most 8 secondary servers";
    for (auto& s : z.secondaries) {
      uint32_t ip = 0;
      s = trim(s);
      if (!ip_from_text(s, ip)) return "\"" + s + "\" is not an address";
    }
    std::map<Name, std::pair<bool, int>> at;  // has CNAME, number of others
    const auto place = [&](const Name& n, bool alias) {
      auto& p = at[n];
      if (alias ? p.first || p.second : p.first) return false;
      if (alias) p.first = true;
      else ++p.second;
      return true;
    };
    std::set<std::string> same;
    for (auto& e : z.entries) {
      e.name = lower(trim(e.name));
      if (e.name.empty()) e.name = "@";
      e.value = trim(e.value);
      const uint16_t t = type_from_name(e.type);
      Name n;
      std::string data, error;
      if (!full_name(e.name, apex, n)) return "\"" + e.name + "\" is not a name in " + z.name;
      const std::string text = name_to_text(n);
      if (text.find('*', 1) != std::string::npos || (text[0] == '*' && text.size() > 1 && text[1] != '.')) return "* must stand alone at the start of a name";
      if (!encode_value(t, e.value, apex, data, error)) return error;
      if (e.ttl > 604800) return "An answer can be kept for a week at most";
      if (t == kNS && n != apex) return "NS records are only possible for the zone itself (@)";
      if (t == kCNAME && n == apex) return "The zone itself (@) can't be an alias";
      if (!place(n, t == kCNAME)) return name_to_text(n) + " can be an alias or have other records, not both";
      if (!same.insert(text + '\0' + e.type + '\0' + data).second) return "This record exists already";
    }
    for (auto& m : c.machines) {
      if (m.name.empty() || lower(trim(m.zone)) != z.name) continue;
      Name n;
      if (full_name(trim(m.name), apex, n) && !place(n, false)) return name_to_text(n) + " is already an alias";
    }
  }
  std::set<std::string> macs, names;
  for (auto& m : c.machines) {
    m.name = lower(trim(m.name)), m.zone = lower(trim(m.zone)), m.ip = trim(m.ip), m.mac = lower(trim(m.mac));
    if (!m.mac.empty() && !macs.insert(m.mac).second) return "The machine " + m.mac + " is in the list twice";
    uint32_t ip = 0;
    if (!ip_from_text(m.ip, ip)) return "Type the machine's address, like 192.168.1.20";
    if (m.name.empty()) continue;
    Name apex, n;
    if (m.name.find_first_of(".*@/") != std::string::npos || !name_from_text(m.name, n) || !good_label_chars(m.name)) {
      return "\"" + m.name + "\" can't be a machine's name. Use letters, digits and -";
    }
    if (std::none_of(c.zones.begin(), c.zones.end(), [&](const Zone& z) { return z.name == m.zone; })) return "Choose a zone for " + m.name;
    if (!names.insert(m.name + "." + m.zone).second) return "Another machine is already called " + m.name;
  }
  if (c.networks.size() > 64) return "Too many networks";
  std::set<std::string> ports;
  for (auto& f : c.fixed) {
    uint32_t ip = 0;
    int prefix = 0;
    f.address = trim(f.address);
    if (f.iface.empty() || !ports.insert(f.iface).second) return "Each port can have one fixed address";
    if (!parse_fixed(f.address, ip, prefix)) return "Type an address like 192.168.50.1 or 10.1.2.3/16";
    if (!good_fixed_address(ip, prefix)) return "Use a private address, like 192.168.50.1 or 10.1.2.3/16";
    f.address = ip_to_text(ip) + "/" + std::to_string(prefix);
  }
  if (c.upstreams.size() > 4) return "At most 4 name servers";
  for (auto& u : c.upstreams) {
    uint32_t ip = 0;
    u = trim(u);
    if (!ip_from_text(u, ip) || ip >> 24 == 0 || ip >> 24 == 127 || ip >> 24 >= 224) return "\"" + u + "\" is not a name server's address";
  }
  return "";
}

Record Table::soa() const {
  Name mail;
  name_from_text("hostmaster", mail);
  mail.pop_back();
  mail += apex;
  std::string d = ns + (mail.size() <= 255 ? mail : apex);
  put32(d, serial), put32(d, 3600), put32(d, 600), put32(d, 604800), put32(d, std::min(ttl, 300u));
  return {apex, kSOA, kIN, ttl, d};
}

Table::Found Table::find(const Name& name, uint16_t type, uint32_t here) const {
  Found f;
  Name owner = name;
  if (!nodes.count(name)) {
    // RFC 4592: the wildcard right below the closest name that exists.
    Name up = name;
    while (up != apex && !nodes.count(up)) up = parent(up);
    owner = std::string("\1*", 2) + up;
    if (!nodes.count(owner)) return f;
  }
  f.kind = Found::Kind::NoData;
  const auto it = records.find(owner);
  std::vector<Record> here_all;
  if (it != records.end()) here_all = it->second;
  if (own_ns && owner == ns) {
    std::string d;
    put32(d, here);
    here_all.push_back({ns, kA, kIN, ttl, d});
  }
  for (auto& r : here_all) {
    r.name = name;
    if (r.type == type || type == kANY) f.records.push_back(r);
  }
  if (name == apex && (type == kSOA || type == kANY)) f.records.push_back(soa());
  if (!f.records.empty()) {
    f.kind = Found::Kind::Answer;
  } else if (here_all.size() == 1 && here_all[0].type == kCNAME) {
    f.kind = Found::Kind::Alias;
    f.records = here_all;
  }
  return f;
}

std::vector<Record> Table::all(uint32_t here) const {
  std::vector<Record> v;
  for (const auto& [n, l] : records) v.insert(v.end(), l.begin(), l.end());
  if (own_ns) {
    std::string d;
    put32(d, here);
    v.push_back({ns, kA, kIN, ttl, d});
  }
  return v;
}

const Table* Tables::zone_for(const Name& n) const {
  const Table* best = nullptr;
  for (const auto& z : zones) if (is_under(n, z.apex) && (!best || z.apex.size() > best->apex.size())) best = &z;
  return best;
}

Tables compile(const Config& c) {
  Tables out;
  std::map<uint32_t, Name> from_entries;
  for (const auto& z : c.zones) {
    Table t;
    if (!name_from_text(z.name, t.apex)) continue;
    t.apex = lower(t.apex);
    t.serial = z.serial, t.ttl = z.ttl;
    for (const auto& s : z.secondaries) {
      uint32_t ip = 0;
      if (ip_from_text(s, ip)) t.secondaries.insert(ip);
    }
    for (const auto& m : c.machines) {
      Name n;
      uint32_t ip = 0;
      if (m.name.empty() || m.zone != z.name || !full_name(m.name, t.apex, n) || !ip_from_text(m.ip, ip)) continue;
      std::string d;
      put32(d, ip);
      t.records[n].push_back({n, kA, kIN, std::min(t.ttl, 60u), d});  // short, because the address can move
      out.reverse.emplace(ip, n);
    }
    for (const auto& e : z.entries) {
      Record r;
      std::string error;
      r.type = type_from_name(e.type), r.ttl = e.ttl ? e.ttl : t.ttl;
      if (!full_name(e.name, t.apex, r.name) || !encode_value(r.type, e.value, t.apex, r.data, error)) continue;
      auto& l = t.records[r.name];
      if (std::any_of(l.begin(), l.end(), [&](const Record& o) { return o.type == r.type && o.data == r.data; })) continue;
      uint32_t ip = 0;
      if (r.type == kA && r.name.compare(0, 2, "\1*", 2) != 0 && ip_from_text(e.value, ip)) from_entries.emplace(ip, r.name);
      l.push_back(std::move(r));
    }
    t.ns = std::string("\2ns", 3) + t.apex;
    const auto it = t.records.find(t.ns);
    t.own_ns = it == t.records.end();
    t.records[t.apex].insert(t.records[t.apex].begin(), Record{t.apex, kNS, kIN, t.ttl, t.ns});
    out.zones.push_back(std::move(t));
  }
  for (const auto& [ip, n] : from_entries) out.reverse.emplace(ip, n);
  // Reverse zones the person made get the names of the machines too.
  for (auto& t : out.zones) {
    for (const auto& [ip, n] : out.reverse) {
      const Name r = reverse_name(ip);
      if (is_under(r, t.apex) && out.zone_for(r) == &t && !t.records.count(r)) t.records[r].push_back({r, kPTR, kIN, std::min(t.ttl, 60u), n});
    }
    if (t.own_ns) t.nodes.insert(t.ns);
    for (const auto& [n, l] : t.records) {
      for (Name k = n; t.nodes.insert(k).second && k != t.apex;) k = parent(k);
    }
  }
  return out;
}

std::vector<std::string> bump_serials(const Config& before, Config& after, int64_t unix_time) {
  std::vector<std::string> changed;
  // Compares what a secondary would copy, so changes to a machine and to the reverse zone count as well.
  const Tables a = compile(before), b = compile(after);
  uint32_t today = 0;
  if (unix_time > 1700000000) {
    const auto t = static_cast<std::time_t>(unix_time);
    std::tm tm{};
    gmtime_r(&t, &tm);
    today = static_cast<uint32_t>((tm.tm_year + 1900) * 1000000 + (tm.tm_mon + 1) * 10000 + tm.tm_mday * 100);
  }
  const auto same = [](const Table& x, const Table& y) {
    if (x.ttl != y.ttl) return false;
    const auto l = x.all(0), r = y.all(0);
    return std::equal(l.begin(), l.end(), r.begin(), r.end(), [](const Record& p, const Record& q) {
      return p.name == q.name && p.type == q.type && p.ttl == q.ttl && p.data == q.data;
    });
  };
  for (auto& z : after.zones) {
    Name apex;
    if (!name_from_text(z.name, apex)) continue;
    const Table *old = nullptr, *now = nullptr;
    for (const auto& t : a.zones) if (t.apex == apex) old = &t;
    for (const auto& t : b.zones) if (t.apex == apex) now = &t;
    if (!now) continue;
    if (old && same(*old, *now)) {
      z.serial = old->serial;
      continue;
    }
    const uint32_t floor = old ? old->serial + 1 : 1;
    z.serial = std::max(floor, today);
    changed.push_back(z.name);
  }
  return changed;
}

std::string zone_file(const Config& c, const std::string& zone, uint32_t here) {
  const Tables t = compile(c);
  std::string out;
  for (const auto& z : t.zones) {
    if (name_to_text(z.apex) != zone) continue;
    out = "$ORIGIN " + zone + ".\n$TTL " + std::to_string(z.ttl) + "\n";
    auto list = z.all(here);
    list.insert(list.begin(), z.soa());
    for (const auto& r : list) {
      std::string v = record_text(r);
      if (r.type == kNS || r.type == kCNAME || r.type == kPTR || r.type == kMX || r.type == kSRV) v += ".";
      if (r.type == kSOA) {
        const size_t a = v.find(' '), b = v.find(' ', a + 1);
        v = v.substr(0, a) + ". " + v.substr(a + 1, b - a - 1) + "." + v.substr(b);
      }
      if (r.type == kTXT) {
        std::string q;
        for (size_t i = 0; i < r.data.size(); i += 1u + static_cast<uint8_t>(r.data[i])) {
          q += q.empty() ? "\"" : " \"";
          for (const char ch : r.data.substr(i + 1, static_cast<uint8_t>(r.data[i]))) {
            char esc[6];
            const auto u = static_cast<unsigned char>(ch);
            if (ch == '"' || ch == '\\') q += '\\', q += ch;
            else if (u >= 32 && u < 127) q += ch;
            else std::snprintf(esc, sizeof(esc), "\\%03u", u), q += esc;
          }
          q += '"';
        }
        v = q;
      }
      if (r.type == kCAA) {
        const size_t a = v.find(' ', v.find(' ') + 1);
        v = v.substr(0, a + 1) + "\"" + v.substr(a + 1) + "\"";
      }
      out += name_to_text(r.name) + ".\t" + std::to_string(r.ttl) + "\tIN\t" + type_name(r.type) + "\t" + v + "\n";
    }
  }
  return out;
}

}  // namespace zonekeeper::dns
