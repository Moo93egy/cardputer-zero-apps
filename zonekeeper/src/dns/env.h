// What the server needs to know about the device's networks. Tests and the demo give their own answers.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace zonekeeper::dns {

struct Interface {
  std::string name;      // "wlan0"
  bool wifi = false;
  uint32_t address = 0;  // host byte order
  int prefix = 24;
  uint32_t gateway = 0;  // 0: none, for example a direct cable
  bool cable = true;     // false: a wired port that kept its address without a cable

  uint32_t mask() const { return prefix <= 0 ? 0 : 0xFFFFFFFFu << (32 - prefix); }
  bool contains(uint32_t ip) const { return ((ip ^ address) & mask()) == 0; }
  bool operator==(const Interface& o) const { return name == o.name && address == o.address && prefix == o.prefix && gateway == o.gateway; }
};

// A wired port that is on no network now, so there is nothing to answer on yet.
struct IdlePort {
  std::string name;   // "eth0"
  std::string state;  // "no cable", "no address"
};

struct Env {
  std::function<std::vector<Interface>()> interfaces;              // Wi-Fi and Ethernet with an IPv4 address
  std::function<std::vector<IdlePort>()> idle_ports;               // may be empty
  std::function<std::map<uint32_t, std::string>()> neighbours;     // address -> hardware address
  std::function<std::vector<uint32_t>()> network_servers;          // name servers the network announced
  // Gives a wired port an address, or takes ours away (ip 0). Doesn't wait; returns the last problem.
  std::function<std::string(const std::string& iface, uint32_t ip, int prefix)> hold_address;
  std::function<int64_t()> now_ms;                                 // steady
  std::function<int64_t()> unix_time;
  uint16_t port = 53;
  bool sockets = true;                                             // false: no network traffic (demo, unit tests)
};

Env system_env();
bool is_wired_port(const std::string& name);  // real Ethernet hardware
// Exposed for tests.
std::map<uint32_t, std::string> parse_arp(const std::string& text);
uint32_t parse_default_gateway(const std::string& route_text, const std::string& iface);
std::vector<uint32_t> parse_resolv_conf(const std::string& text);

}  // namespace zonekeeper::dns
