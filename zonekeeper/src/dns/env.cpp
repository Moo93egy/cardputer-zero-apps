#include "dns/env.h"

#include <dirent.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>

#include "dns/wire.h"

namespace zonekeeper::dns {
namespace {
std::string read_file(const std::string& path) {
  std::ifstream f(path);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}
uint32_t from_hex_le(const std::string& s) { return ntohl(static_cast<uint32_t>(std::strtoul(s.c_str(), nullptr, 16))); }

// Real Wi-Fi and Ethernet hardware. VPNs (Tailscale), containers and bridges have no device behind them.
// ZONEKEEPER_IFACES names interfaces to use instead, for the test lab.
bool is_hardware(const std::string& name) {
  if (const char* e = std::getenv("ZONEKEEPER_IFACES")) return ("," + std::string(e) + ",").find("," + name + ",") != std::string::npos;
  return access(("/sys/class/net/" + name + "/device").c_str(), F_OK) == 0;
}

bool is_wifi(const std::string& name) {
  return access(("/sys/class/net/" + name + "/wireless").c_str(), F_OK) == 0 || access(("/sys/class/net/" + name + "/phy80211").c_str(), F_OK) == 0;
}

// Reading "carrier" fails while the port is switched off.
bool has_cable(const std::string& name) { return std::atoi(read_file("/sys/class/net/" + name + "/carrier").c_str()) == 1; }

std::vector<Interface> read_interfaces() {
  std::vector<Interface> out;
  ifaddrs* list = nullptr;
  if (getifaddrs(&list) != 0) return out;
  const std::string routes = read_file("/proc/net/route");
  for (const ifaddrs* a = list; a; a = a->ifa_next) {
    if (!a->ifa_addr || !a->ifa_netmask || a->ifa_addr->sa_family != AF_INET || !(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK)) continue;
    const std::string name = a->ifa_name;
    if (!is_hardware(name)) continue;
    Interface i;
    i.name = name;
    i.wifi = is_wifi(name);
    i.cable = i.wifi || has_cable(name);
    i.address = ntohl(reinterpret_cast<const sockaddr_in*>(a->ifa_addr)->sin_addr.s_addr);
    i.prefix = __builtin_popcount(reinterpret_cast<const sockaddr_in*>(a->ifa_netmask)->sin_addr.s_addr);
    i.gateway = parse_default_gateway(routes, name);
    if (i.gateway && !i.contains(i.gateway)) i.gateway = 0;
    if (i.prefix < 32) out.push_back(i);
  }
  freeifaddrs(list);
  return out;
}

std::vector<IdlePort> read_idle_ports() {
  std::vector<IdlePort> out;
  const auto live = read_interfaces();
  DIR* d = opendir("/sys/class/net");
  if (!d) return out;
  while (const dirent* e = readdir(d)) {
    const std::string name = e->d_name;
    if (name[0] == '.' || !is_wired_port(name) || std::any_of(live.begin(), live.end(), [&](const Interface& i) { return i.name == name; })) continue;
    out.push_back({name, has_cable(name) ? "no address" : "no cable"});
  }
  closedir(d);
  std::sort(out.begin(), out.end(), [](const IdlePort& a, const IdlePort& b) { return a.name < b.name; });
  return out;
}
}  // namespace

bool is_wired_port(const std::string& name) {
  return is_hardware(name) && !is_wifi(name) && std::atoi(read_file("/sys/class/net/" + name + "/type").c_str()) == 1;  // 1: Ethernet
}

std::map<uint32_t, std::string> parse_arp(const std::string& text) {
  std::map<uint32_t, std::string> out;
  std::stringstream ss(text);
  std::string line;
  std::getline(ss, line);
  while (std::getline(ss, line)) {
    std::stringstream l(line);
    std::string ip, type, flags, mac;
    uint32_t v = 0;
    if (!(l >> ip >> type >> flags >> mac) || !ip_from_text(ip, v)) continue;
    if (!(std::strtoul(flags.c_str(), nullptr, 16) & 2) || mac == "00:00:00:00:00:00") continue;
    out[v] = lower(mac);
  }
  return out;
}

uint32_t parse_default_gateway(const std::string& text, const std::string& iface) {
  std::stringstream ss(text);
  std::string line;
  while (std::getline(ss, line)) {
    std::stringstream l(line);
    std::string name, dest, gw, flags;
    if (l >> name >> dest >> gw >> flags && name == iface && dest == "00000000" && gw != "00000000") return from_hex_le(gw);
  }
  return 0;
}

std::vector<uint32_t> parse_resolv_conf(const std::string& text) {
  std::vector<uint32_t> out;
  std::stringstream ss(text);
  std::string line;
  while (std::getline(ss, line)) {
    std::stringstream l(line);
    std::string key, value;
    uint32_t ip = 0;
    // 127.x is a local helper; 100.100.100.100 is Tailscale's own, which knows nothing about this network.
    if (l >> key >> value && key == "nameserver" && ip_from_text(value, ip) && ip >> 24 != 127 && ip != 0x64646464u) out.push_back(ip);
  }
  return out;
}

Env system_env() {
  Env e;
  e.interfaces = read_interfaces;
  e.idle_ports = read_idle_ports;
  e.neighbours = [] { return parse_arp(read_file("/proc/net/arp")); };
  e.network_servers = [] {
    if (const char* f = std::getenv("ZONEKEEPER_RESOLV_CONF")) return parse_resolv_conf(read_file(f));
    // NetworkManager and systemd-resolved keep the network's own list, also while Tailscale owns /etc/resolv.conf.
    for (const char* f : {"/run/NetworkManager/no-stub-resolv.conf", "/run/NetworkManager/resolv.conf", "/run/systemd/resolve/resolv.conf", "/etc/resolv.conf"}) {
      auto v = parse_resolv_conf(read_file(f));
      if (!v.empty()) return v;
    }
    return std::vector<uint32_t>{};
  };
  e.now_ms = [] { return static_cast<int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); };
  e.unix_time = [] { return static_cast<int64_t>(std::time(nullptr)); };
  if (const char* p = std::getenv("ZONEKEEPER_PORT")) e.port = static_cast<uint16_t>(std::atoi(p));
  return e;
}

}  // namespace zonekeeper::dns
