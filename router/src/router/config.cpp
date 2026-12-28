#include "router/config.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <tuple>

#include "net/ip.h"

namespace zerorouter {
using nlohmann::json;
using namespace net;
namespace {
std::string trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
// These texts go into configuration files of other programs, so nothing that could end a line or a word there.
bool plain(const std::string& s) {
  return std::all_of(s.begin(), s.end(), [](unsigned char c) { return c >= 32 && c != 127; });
}
bool host_name(const std::string& s) {
  if (s.empty() || s.size() > 200 || s.front() == '-' || s.front() == '.' || s.back() == '.') return false;
  return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '.' || c == '_'; });
}
bool overlap(uint32_t a, int pa, uint32_t b, int pb) { return ((a ^ b) & mask_of(std::min(pa, pb))) == 0; }
}  // namespace

std::string net_text(uint32_t ip, int prefix) { return ip_to_text(ip & mask_of(prefix)) + "/" + std::to_string(prefix); }

PortKey split_key(const std::string& key) {
  const size_t s = key.find('/');
  PortKey k{key.substr(0, s), 0};
  if (s != std::string::npos) k.vlan = std::atoi(key.c_str() + s + 1);
  return k;
}
bool is_wifi_key(const std::string& key) { return !key.empty() && key.find(':') == std::string::npos; }
bool good_key(const std::string& key) {
  const PortKey k = split_key(key);
  if (key.find('/') != std::string::npos && (k.vlan < 1 || k.vlan > 4094 || key != k.base + "/" + std::to_string(k.vlan))) return false;
  if (!is_wifi_key(k.base)) return mac_from_text(k.base) == k.base && !k.base.empty();
  return k.vlan == 0 && k.base.size() < 16 && k.base.rfind("wl", 0) == 0 && std::all_of(k.base.begin(), k.base.end(), [](unsigned char c) { return std::isalnum(c); });
}

json to_json(const Config& c) {
  json nets = json::array(), spots = json::array(), machines = json::array(), forwards = json::array(), maps = json::array(), routes = json::array(), names = json::array();
  for (const auto& n : c.networks) {
    nets.push_back({{"id", n.id}, {"name", n.name}, {"address", n.address}, {"ports", n.ports}, {"dhcp", n.dhcp}, {"first", n.first}, {"last", n.last}, {"lease", n.lease},
                    {"internet", n.internet}, {"reach", n.reach}, {"open", n.open}, {"no_gateway", n.no_gateway}, {"limit", n.limit}, {"limit_up", n.limit_up}, {"guest", n.guest}, {"away", n.away}});
  }
  for (const auto& h : c.hotspots) spots.push_back({{"port", h.port}, {"name", h.name}, {"password", h.password}, {"five", h.five}, {"channel", h.channel}, {"hidden", h.hidden}});
  for (const auto& m : c.machines) machines.push_back({{"mac", m.mac}, {"name", m.name}, {"ip", m.ip}, {"blocked", m.blocked}});
  for (const auto& f : c.forwards) forwards.push_back({{"name", f.name}, {"udp", f.udp}, {"port", f.port}, {"ip", f.ip}, {"to", f.to}});
  for (const auto& m : c.maps) maps.push_back({{"outside", m.outside}, {"inside", m.inside}});
  for (const auto& r : c.routes) routes.push_back({{"to", r.to}, {"via", r.via}});
  for (const auto& n : c.names) names.push_back({{"name", n.name}, {"ip", n.ip}});
  json shares = json::array();
  for (const auto& s : c.remote.shares) shares.push_back({{"net", s.net}, {"ip", s.ip}, {"port", s.port}, {"udp", s.udp}, {"at", s.at}});
  const Outside& o = c.out;
  const Dynamic& d = c.dyn;
  return {{"advanced", c.advanced}, {"boot", c.boot}, {"probe", c.probe}, {"dns", c.dns}, {"tailnet", c.tailnet},
          {"out", {{"port", o.port}, {"fixed", o.fixed}, {"address", o.address}, {"gateway", o.gateway}, {"dns", o.dns}, {"nat", o.nat}, {"main", o.main}, {"ssh", o.ssh}, {"backup", o.backup}, {"wifi_name", o.wifi_name}, {"wifi_password", o.wifi_password}}},
          {"networks", nets}, {"hotspots", spots}, {"vlans", c.vlans}, {"machines", machines}, {"forwards", forwards}, {"maps", maps}, {"routes", routes}, {"names", names},
          {"remote", {{"shares", shares}, {"hours", c.remote.hours}, {"keep", c.remote.keep}}},
          {"dyn", {{"protocol", d.protocol}, {"announce", d.announce}, {"inside", d.inside}, {"area", d.area}, {"key", d.key}, {"hello", d.hello}, {"dead", d.dead}, {"own_as", d.own_as}, {"peer_as", d.peer_as}, {"peer", d.peer}}},
          {"web", {{"on", c.web.on}, {"port", c.web.port}, {"outside", c.web.outside}, {"tailscale", c.web.tailscale}, {"password", c.web.password}}},
          {"revision", c.revision}};
}

Config from_json(const json& j) {
  Config c;
  const auto list = [&](const char* k) { return j.value(k, json::array()); };
  c.advanced = j.value("advanced", false), c.probe = j.value("probe", true), c.dns = j.value("dns", "");
  c.boot = j.value("boot", false), c.tailnet = j.value("tailnet", false), c.revision = j.value("revision", int64_t{0});
  const json o = j.value("out", json::object());
  c.out.port = o.value("port", ""), c.out.fixed = o.value("fixed", false), c.out.address = o.value("address", ""), c.out.gateway = o.value("gateway", "");
  c.out.dns = o.value("dns", ""), c.out.nat = o.value("nat", true), c.out.main = o.value("main", true), c.out.ssh = o.value("ssh", true);
  c.out.backup = o.value("backup", ""), c.out.wifi_name = o.value("wifi_name", ""), c.out.wifi_password = o.value("wifi_password", "");
  for (const auto& n : list("networks")) {
    Network x;
    x.id = n.value("id", 0), x.name = n.value("name", ""), x.address = n.value("address", ""), x.ports = n.value("ports", std::vector<std::string>{});
    x.dhcp = n.value("dhcp", true), x.first = n.value("first", ""), x.last = n.value("last", ""), x.lease = n.value("lease", 3600);
    x.internet = n.value("internet", true), x.reach = n.value("reach", false), x.open = n.value("open", false), x.no_gateway = n.value("no_gateway", false);
    x.limit = n.value("limit", 0), x.limit_up = n.value("limit_up", 0), x.guest = n.value("guest", false), x.away = n.value("away", "");
    c.networks.push_back(x);
  }
  for (const auto& h : list("hotspots")) c.hotspots.push_back({h.value("port", ""), h.value("name", ""), h.value("password", ""), h.value("five", false), h.value("channel", 0), h.value("hidden", false)});
  c.vlans = j.value("vlans", std::vector<std::string>{});
  for (const auto& m : list("machines")) c.machines.push_back({m.value("mac", ""), m.value("name", ""), m.value("ip", ""), m.value("blocked", false)});
  for (const auto& f : list("forwards")) c.forwards.push_back({f.value("name", ""), f.value("udp", false), f.value("port", 0), f.value("ip", ""), f.value("to", 0)});
  for (const auto& m : list("maps")) c.maps.push_back({m.value("outside", ""), m.value("inside", "")});
  for (const auto& r : list("routes")) c.routes.push_back({r.value("to", ""), r.value("via", "")});
  for (const auto& n : list("names")) c.names.push_back({n.value("name", ""), n.value("ip", "")});
  const json d = j.value("dyn", json::object());
  c.dyn.protocol = d.value("protocol", "off"), c.dyn.announce = d.value("announce", true), c.dyn.inside = d.value("inside", false), c.dyn.area = d.value("area", "0.0.0.0"), c.dyn.key = d.value("key", "");
  c.dyn.hello = d.value("hello", 10), c.dyn.dead = d.value("dead", 40), c.dyn.own_as = d.value("own_as", int64_t{65001}), c.dyn.peer_as = d.value("peer_as", int64_t{65000}), c.dyn.peer = d.value("peer", "");
  const json r = j.value("remote", json::object());
  c.remote.hours = r.value("hours", 8), c.remote.keep = r.value("keep", false);
  for (const auto& s : r.value("shares", json::array())) c.remote.shares.push_back({s.value("net", 0), s.value("ip", ""), s.value("port", 0), s.value("udp", false), s.value("at", 0)});
  const json w = j.value("web", json::object());
  c.web.on = w.value("on", false), c.web.port = w.value("port", 80), c.web.outside = w.value("outside", false), c.web.tailscale = w.value("tailscale", false), c.web.password = w.value("password", "");
  return c;
}

Range range_of(const Network& n) {
  Range r;
  uint32_t own = 0;
  int p = 24;
  if (ip_from_text(n.first, r.first) && ip_from_text(n.last, r.last)) return r;
  if (!address_from_text(n.address, own, p)) return r;
  if (p <= 24) return {(own & 0xFFFFFF00u) | 100, (own & 0xFFFFFF00u) | 199};
  return {(own & mask_of(p)) + 1, (own | ~mask_of(p)) - 1};
}

const Network* network_of(const Config& c, uint32_t ip) {
  for (const auto& n : c.networks) {
    uint32_t a = 0;
    int p = 24;
    if (address_from_text(n.address, a, p) && ((a ^ ip) & mask_of(p)) == 0) return &n;
  }
  return nullptr;
}

std::string check(Config& c) {
  std::set<std::string> used;
  std::set<int> ids;
  uint32_t a = 0, b = 0;
  int p = 24, q = 24;

  // The outside.
  Outside& o = c.out;
  uint32_t oip = 0;
  int op = 0;  // 0: not known
  for (std::string* s : {&o.address, &o.gateway, &o.dns}) *s = trim(*s);
  if (!o.port.empty()) {
    if (!good_key(o.port)) return "The internet port is not known";
    used.insert(o.port);
  }
  if (!o.backup.empty()) {
    if (!good_key(o.backup)) return "The backup port is not known";
    if (o.port.empty()) return "Choose the internet port before its backup";
    if (!used.insert(o.backup).second) return "The backup must be another port than the internet side";
  }
  if (!is_wifi_key(o.port) && !is_wifi_key(o.backup)) o.wifi_name.clear(), o.wifi_password.clear();
  if (o.wifi_name.size() > 32 || !plain(o.wifi_name)) return "A Wi-Fi name has up to 32 characters";
  if (o.wifi_name.empty()) o.wifi_password.clear();
  if (!o.wifi_password.empty() && (o.wifi_password.size() < 8 || o.wifi_password.size() > 63 || !plain(o.wifi_password))) return "The Wi-Fi password has 8 to 63 characters";
  if (o.fixed && is_wifi_key(o.port)) o.fixed = false;
  if (o.fixed) {
    if (!address_from_text(o.address, oip, op) || op < 1 || op > 30) return "The address on the internet side must look like 10.0.0.5/24";
    if (oip == (oip & mask_of(op)) || oip == (oip | ~mask_of(op))) return o.address + " is the address of the whole network, not of one machine";
    o.address = ip_to_text(oip) + "/" + std::to_string(op);
    if (!o.gateway.empty() && (!ip_from_text(o.gateway, a) || ((a ^ oip) & mask_of(op)) != 0 || a == oip)) return "The router on the internet side must be in " + net_text(oip, op);
    if (!o.dns.empty() && !ip_from_text(o.dns, a)) return "The name server must be an address, like 9.9.9.9";
  }

  // Name servers: up to three addresses.
  std::string servers;
  int count = 0;
  std::string rest = c.dns;
  std::replace(rest.begin(), rest.end(), ',', ' ');
  for (size_t at = 0; at < rest.size();) {
    const size_t end = std::min(rest.find(' ', at), rest.size());
    const std::string s = rest.substr(at, end - at);
    at = end + 1;
    if (s.empty()) continue;
    if (!ip_from_text(s, a) || ++count > 3) return "Type one to three name servers, like 9.9.9.9";
    servers += (servers.empty() ? "" : ", ") + s;
  }
  c.dns = servers;

  // The networks.
  if (c.networks.size() > 8) return "Eight networks are the most";
  for (size_t i = 0; i < c.networks.size(); ++i) {
    Network& n = c.networks[i];
    n.name = trim(n.name).substr(0, 24), n.first = trim(n.first), n.last = trim(n.last);
    if (!plain(n.name)) return "The network's name has a character that can't be used";
    if (n.id < 1 || n.id > 9 || !ids.insert(n.id).second) return "Two networks have the same number";
    if (n.name.empty()) n.name = "Network " + std::to_string(n.id);
    if (!address_from_text(trim(n.address), a, p)) return "The Zero's address in " + n.name + " must look like 192.168.10.1/24";
    if (!good_fixed_address(a, p)) return "Use a private address for " + n.name + ", like 192.168.10.1/24";
    n.address = ip_to_text(a) + "/" + std::to_string(p);
    if (op && overlap(a, p, oip, op)) return n.name + " and the internet side use the same addresses. Change one of them";
    for (size_t k = 0; k < i; ++k) {
      address_from_text(c.networks[k].address, b, q);
      if (overlap(a, p, b, q)) return n.name + " and " + c.networks[k].name + " use the same addresses. Change one of them";
    }
    for (const auto& k : n.ports) {
      if (!good_key(k)) return "A port of " + n.name + " is not known";
      if (!used.insert(k).second) return "A port can only have one job";
    }
    if (n.first.empty() != n.last.empty()) return "Type the first and the last address, or neither";
    if (!n.first.empty()) {
      uint32_t f = 0, l = 0;
      if (!ip_from_text(n.first, f) || !ip_from_text(n.last, l)) return "An address must look like 192.168.10.100";
      if (f > l) return "The first address must be below the last";
      if (((f ^ a) & mask_of(p)) || ((l ^ a) & mask_of(p))) return "First and last must be in " + net_text(a, p);
    }
    n.lease = std::clamp(n.lease, 120, 7 * 86400);
    if (n.guest) n.reach = false;
    if (n.limit < 0 || n.limit > 1000 || n.limit_up < 0 || n.limit_up > 1000) return "The limit is between 1 and 1000 Mbit/s, or 0 for none";
  }

  // Hotspots: Wi-Fi ports that belong to a network.
  for (auto& h : c.hotspots) {
    if (!is_wifi_key(h.port) || !good_key(h.port)) return "The hotspot needs a Wi-Fi port";
    if (h.name.empty() || h.name.size() > 32 || !plain(h.name)) return "The hotspot's name has 1 to 32 characters";
    if (h.password.size() < 8 || h.password.size() > 63 || !plain(h.password)) return "The hotspot's password has 8 to 63 characters";
    if (std::any_of(h.password.begin(), h.password.end(), [](unsigned char x) { return x > 126; })) return "Use only English letters, digits and signs in the hotspot's password";
    static const std::set<int> two{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, five{0, 36, 40, 44, 48, 149, 153, 157, 161};
    if (!(h.five ? five : two).count(h.channel)) return h.five ? "On 5 GHz use channel 36, 40, 44 or 48, or 149 to 161" : "On 2.4 GHz use channel 1 to 11";
  }
  for (const auto& n : c.networks) {
    for (const auto& k : n.ports) {
      if (is_wifi_key(k) && std::none_of(c.hotspots.begin(), c.hotspots.end(), [&](const Hotspot& h) { return h.port == k; })) return "Give the hotspot on " + k + " a name and a password";
    }
  }
  std::sort(c.vlans.begin(), c.vlans.end());
  c.vlans.erase(std::unique(c.vlans.begin(), c.vlans.end()), c.vlans.end());
  for (const auto& v : c.vlans) if (!good_key(v) || split_key(v).vlan == 0) return "A VLAN number is between 1 and 4094";
  if (c.vlans.size() > 32) return "That is too many VLANs";

  // Machines.
  std::set<std::string> macs, ips;
  for (auto& m : c.machines) {
    const std::string mac = mac_from_text(m.mac);
    if (mac.empty()) return "A hardware address looks like 00:1b:1b:12:34:56";
    m.mac = mac, m.name = trim(m.name).substr(0, 40), m.ip = trim(m.ip);
    if (!plain(m.name)) return "The machine's name has a character that can't be used";
    if (!macs.insert(mac).second) return "This machine is already in the list";
    if (m.ip.empty()) continue;
    if (!ip_from_text(m.ip, a)) return "An address must look like 192.168.10.20";
    const Network* n = network_of(c, a);
    if (!n) return m.ip + (m.name.empty() ? "" : " (" + m.name + ")") + " is in none of your networks";
    address_from_text(n->address, b, q);
    if (a == b) return m.ip + " is the Zero's own address";
    if (a == (b & mask_of(q)) || a == (b | ~mask_of(q))) return m.ip + " can't be given to a machine";
    if (!ips.insert(m.ip).second) return m.ip + " is already given to another machine";
  }
  if (c.machines.size() > 500) return "That is too many machines";

  std::set<std::pair<bool, int>> taken;
  for (auto& f : c.forwards) {
    f.name = trim(f.name).substr(0, 24), f.ip = trim(f.ip);
    if (!plain(f.name)) return "The name has a character that can't be used";
    if (f.port < 1 || f.port > 65535) return "A port is between 1 and 65535";
    if (f.to == 0) f.to = f.port;
    if (f.to < 1 || f.to > 65535) return "A port is between 1 and 65535";
    if (!ip_from_text(f.ip, a) || !network_of(c, a)) return "The machine must be in one of your networks";
    if (!taken.insert({f.udp, f.port}).second) return "Port " + std::to_string(f.port) + " is already forwarded";
    if (!f.udp && f.port == 22 && o.ssh) return "Port 22 is the Zero's own SSH. Use another one, like 2222";
    if (!f.udp && c.web.on && c.web.outside && f.port == c.web.port) return "The Zero's web page already uses port " + std::to_string(f.port) + " there";
  }
  if (c.forwards.size() > 200) return "That is too many port forwards";

  for (size_t i = 0; i < c.maps.size(); ++i) {
    Mapping& m = c.maps[i];
    const auto parse = [](const std::string& s, uint32_t& ip, int& prefix) {
      const std::string t = trim(s);
      if (!address_from_text(t.find('/') == std::string::npos ? t + "/32" : t, ip, prefix) || prefix < 16) return false;
      ip &= mask_of(prefix);
      return true;
    };
    if (!parse(m.outside, a, p) || !parse(m.inside, b, q)) return "Type one address, like 10.0.0.50, or a whole network, like 10.0.50.0/24";
    if (p != q) return "Both sides must have the same size, like /24 and /24";
    const std::string size = p == 32 ? "" : "/" + std::to_string(p);
    m.outside = ip_to_text(a) + size, m.inside = ip_to_text(b) + size;
    const Network* n = network_of(c, b);
    uint32_t own = 0;
    int np = 0;
    if (n) address_from_text(n->address, own, np);
    if (!n || p < np) return m.inside + " is not in one of your networks";
    if (network_of(c, a)) return m.outside + " is already used by one of your networks";
    if (op && p < 32 && overlap(a, p, oip, op) && p < 27) return m.outside + " lies in the network on the internet side. There, map at most 32 addresses at once, or use other ones";
    if (op && p == 32 && a == oip) return m.outside + " is the Zero's own address there";
    for (size_t k = 0; k < i; ++k) {
      uint32_t x = 0, y = 0;
      int xp = 0, yp = 0;
      parse(c.maps[k].outside, x, xp), parse(c.maps[k].inside, y, yp);
      if (overlap(a, p, x, xp) || overlap(b, q, y, yp)) return m.outside + " or " + m.inside + " is already mapped";
    }
  }
  if (c.maps.size() > 64) return "That is too many mappings";

  // Access from home. Other addresses for a network must be free everywhere.
  for (auto& n : c.networks) {
    n.away = trim(n.away);
    if (n.away.empty()) continue;
    address_from_text(n.address, b, q);
    if (n.away.find('/') == std::string::npos) n.away += "/" + std::to_string(q);
    if (!address_from_text(n.away, a, p) || p != q) return "The addresses from home need the size of " + n.name + ", like 10.77." + std::to_string(n.id) + ".0/" + std::to_string(q);
    a &= mask_of(p), n.away = net_text(a, p);
    if (!good_fixed_address(a + 1, p)) return "Use private addresses from home, like 10.77." + std::to_string(n.id) + ".0/" + std::to_string(q);
    if (op && overlap(a, p, oip, op)) return n.away + " is already used on the internet side";
    for (const auto& x : c.networks) {
      if (address_from_text(x.address, b, q) && overlap(a, p, b, q)) return n.away + " is already used by " + x.name;
      if (&x != &n && !x.away.empty() && address_from_text(x.away, b, q) && overlap(a, p, b, q)) return n.away + " already stands for " + x.name;
    }
    for (const auto& m : c.maps) if (address_from_text(m.outside.find('/') == std::string::npos ? m.outside + "/32" : m.outside, b, q) && overlap(a, p, b, q)) return n.away + " is already used by a 1:1 mapping";
  }
  std::vector<Share> shares;
  std::set<std::tuple<int, std::string, int, bool>> same;
  std::set<std::pair<bool, int>> doors;
  for (Share s : c.remote.shares) {
    s.ip = trim(s.ip);
    if (s.net) {
      // The share of a network that is gone goes too.
      if (std::none_of(c.networks.begin(), c.networks.end(), [&](const Network& n) { return n.id == s.net; })) continue;
      s = {s.net, "", 0, false, 0};
    } else {
      const Network* n = ip_from_text(s.ip, a) ? network_of(c, a) : nullptr;
      if (!n) return s.ip.empty() ? "Type the machine's address" : "Shared for access from home: " + s.ip + " is in none of your networks";
      address_from_text(n->address, b, q);
      if (a == b || a == (b & mask_of(q)) || a == (b | ~mask_of(q))) return s.ip + " is not a machine";
      if (s.port < 0 || s.port > 65535 || s.at < 0 || s.at > 65535) return "A port is between 1 and 65535";
      if (!s.port) s.udp = false, s.at = 0;
      else if (!s.at) s.at = s.port;
      if (!s.udp && s.at == 22) return "Port 22 is the Zero's own SSH. Use another one at the Zero, like 2222";
      if (!s.udp && c.web.on && s.at == c.web.port) return "The Zero's web page uses port " + std::to_string(s.at) + ". Use another one at the Zero, like 8" + std::to_string(100 + s.at % 900);
      if (s.udp && s.at == 41641) return "Tailscale itself uses that port";
    }
    if (!same.insert({s.net, s.ip, s.port, s.udp}).second) return "This is already shared";
    if (s.port && !doors.insert({s.udp, s.at}).second) return "Port " + std::to_string(s.at) + " at the Zero already leads somewhere";
    shares.push_back(s);
  }
  c.remote.shares = shares;
  if (shares.size() > 50) return "That is too much to share";
  if (c.remote.hours < 0 || c.remote.hours > 24 * 30) return "Access from home stays open for 30 days at most, or until you switch it off";
  if (!c.boot) c.remote.keep = false;  // comes back only together with the router

  for (auto& r : c.routes) {
    if (!address_from_text(trim(r.to), a, p) || p < 1) return "The network must look like 10.20.0.0/16";
    r.to = net_text(a, p), r.via = trim(r.via);
    if (!ip_from_text(r.via, b)) return "The next router must be an address, like 192.168.10.2";
  }
  if (c.routes.size() > 200) return "That is too many routes";
  for (auto& n : c.names) {
    n.name = lower(trim(n.name)), n.ip = trim(n.ip);
    if (!host_name(n.name)) return "A name looks like nas.home";
    if (!ip_from_text(n.ip, a)) return "The address must look like 192.168.10.20";
  }
  if (c.names.size() > 500) return "That is too many names";

  Dynamic& d = c.dyn;
  d.area = trim(d.area), d.key = trim(d.key), d.peer = trim(d.peer);
  if (d.protocol != "ospf" && d.protocol != "rip" && d.protocol != "bgp") d.protocol = "off";
  if (d.area.find('.') == std::string::npos && !d.area.empty() && d.area.size() < 10 && d.area.find_first_not_of("0123456789") == std::string::npos) d.area = ip_to_text(static_cast<uint32_t>(std::stoul(d.area)));
  if (!ip_from_text(d.area, a)) return "The OSPF area is a number, like 0";
  if (d.key.size() > 16 || !std::all_of(d.key.begin(), d.key.end(), [](unsigned char x) { return x > 32 && x < 127 && x != '!' && x != '#'; })) return "The key has up to 16 letters and digits";
  if (d.hello < 1 || d.hello > 3600 || d.dead <= d.hello || d.dead > 65535) return "Hello is at least 1 second, and dead is longer than hello";
  if (d.protocol == "bgp") {
    if (!ip_from_text(d.peer, a)) return "Type the BGP neighbour's address";
    for (const int64_t as : {d.own_as, d.peer_as}) if (as < 1 || as > 4294967294) return "An AS number is between 1 and 4294967294";
  }
  if (c.web.port < 1 || c.web.port > 65535 || c.web.port == 22 || c.web.port == 53) return "Use another port for the web page, like 80 or 8080";
  if (c.web.on && c.web.password.empty()) return "Set a password for the web page first";
  return "";
}

std::string quick_setup(Config& c, const json& how, const std::vector<std::string>& in_use) {
  Config n = c;
  const std::string from = how.value("from", "");
  const auto to = how.value("to", std::vector<std::string>{});
  if (from.empty()) return "Choose where the internet comes from";
  if (to.empty()) return "Choose at least one port for your machines";
  if (std::find(to.begin(), to.end(), from) != to.end()) return "The internet and your machines need different ports";
  if (n.out.port != from) n.out.port = from, n.out.fixed = false, n.out.wifi_name.clear(), n.out.wifi_password.clear();
  if (how.contains("wifi_name")) n.out.wifi_name = how.value("wifi_name", ""), n.out.wifi_password = how.value("wifi_password", "");
  if (n.out.backup == from || std::find(to.begin(), to.end(), n.out.backup) != to.end()) n.out.backup.clear();
  n.out.nat = true;

  if (n.networks.empty()) {
    const auto taken = [&](uint32_t net) {
      return std::any_of(in_use.begin(), in_use.end(), [&](const std::string& s) {
        uint32_t a = 0;
        int p = 24;
        return address_from_text(s, a, p) && overlap(a, p, net, 24);
      });
    };
    Network x;
    uint32_t third = 10;
    while (third < 250 && taken(192u << 24 | 168u << 16 | third << 8)) ++third;
    x.name = "Home", x.address = "192.168." + std::to_string(third) + ".1/24";
    n.networks.push_back(x);
  }
  const auto moved = [&](const std::string& k) { return k == from || std::find(to.begin(), to.end(), k) != to.end(); };
  for (auto& x : n.networks) x.ports.erase(std::remove_if(x.ports.begin(), x.ports.end(), moved), x.ports.end());
  Network& home = n.networks[0];
  home.ports = to, home.dhcp = home.internet = true, home.no_gateway = false;
  if (how.contains("hotspot")) {
    const json h = how["hotspot"];
    for (const auto& k : to) {
      if (!is_wifi_key(k)) continue;
      n.hotspots.erase(std::remove_if(n.hotspots.begin(), n.hotspots.end(), [&](const Hotspot& s) { return s.port == k; }), n.hotspots.end());
      n.hotspots.push_back({k, h.value("name", ""), h.value("password", ""), h.value("five", false), 0, false});
    }
  }
  if (const std::string e = check(n); !e.empty()) return e;
  // Networks that lost their last port are only in the way, unless something still refers to them.
  Config small = n;
  small.networks.erase(std::remove_if(small.networks.begin() + 1, small.networks.end(), [](const Network& x) { return x.ports.empty(); }), small.networks.end());
  c = check(small).empty() ? small : n;
  return "";
}

}  // namespace zerorouter
