#include "net/env.h"

#include <dirent.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>

namespace sitebox::net {
namespace {
std::string read_file(const std::string& path) {
  std::ifstream f(path);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}

// Real Wi-Fi and Ethernet hardware. VPNs (Tailscale), containers and bridges have no device behind them.
// SITEBOX_IFACES names interfaces to use instead, for the test lab.
bool is_hardware(const std::string& name) {
  if (const char* e = std::getenv("SITEBOX_IFACES")) return ("," + std::string(e) + ",").find("," + name + ",") != std::string::npos;
  return access(("/sys/class/net/" + name + "/device").c_str(), F_OK) == 0;
}

bool is_wifi(const std::string& name) {
  return access(("/sys/class/net/" + name + "/wireless").c_str(), F_OK) == 0 || access(("/sys/class/net/" + name + "/phy80211").c_str(), F_OK) == 0;
}

std::vector<Interface> read_interfaces() {
  std::vector<Interface> out;
  ifaddrs* list = nullptr;
  if (getifaddrs(&list) != 0) return out;
  for (const ifaddrs* a = list; a; a = a->ifa_next) {
    if (!a->ifa_addr || !a->ifa_netmask || a->ifa_addr->sa_family != AF_INET || !(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK)) continue;
    if (!is_hardware(a->ifa_name)) continue;
    Interface i;
    i.name = a->ifa_name;
    i.wifi = is_wifi(i.name);
    i.address = ntohl(reinterpret_cast<const sockaddr_in*>(a->ifa_addr)->sin_addr.s_addr);
    i.prefix = __builtin_popcount(reinterpret_cast<const sockaddr_in*>(a->ifa_netmask)->sin_addr.s_addr);
    if (i.prefix < 32) out.push_back(i);
  }
  freeifaddrs(list);
  return out;
}

std::vector<WiredPort> read_wired_ports() {
  std::vector<WiredPort> out;
  DIR* d = opendir("/sys/class/net");
  if (!d) return out;
  while (const dirent* e = readdir(d)) {
    const std::string name = e->d_name, dir = "/sys/class/net/" + name;
    if (name[0] == '.' || !is_wired_port(name)) continue;
    // Reading "carrier" fails while the port is switched off.
    out.push_back({name, std::atoi(read_file(dir + "/carrier").c_str()) == 1, std::atoll(read_file(dir + "/carrier_changes").c_str())});
  }
  closedir(d);
  std::sort(out.begin(), out.end(), [](const WiredPort& a, const WiredPort& b) { return a.name < b.name; });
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

Env system_env() {
  Env e;
  e.interfaces = read_interfaces;
  e.wired_ports = read_wired_ports;
  e.neighbours = [] { return parse_arp(read_file("/proc/net/arp")); };
  e.clock = [] {
    // systemd-timesyncd touches this file each time it has set the clock. It is gone after a restart.
    struct stat s{};
    return Clock{stat("/run/systemd/timesync/synchronized", &s) == 0 ? static_cast<int64_t>(s.st_mtime) : 0};
  };
  e.now_ms = [] { return static_cast<int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); };
  e.unix_time = [] { return static_cast<int64_t>(std::time(nullptr)); };
  return e;
}

}  // namespace sitebox::net
