// What the server needs to know about the device's networks, and what it may do to them. Tests and the demo give
// their own answers.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "net/ip.h"

namespace sitebox::net {

struct Interface {
  std::string name;  // "wlan0"
  bool wifi = false;
  uint32_t address = 0;  // host byte order
  int prefix = 24;

  bool contains(uint32_t ip) const { return ((ip ^ address) & mask_of(prefix)) == 0; }
};

struct WiredPort {
  std::string name;  // "eth0"
  bool cable = false;
  int64_t changes = 0;  // goes up each time a cable is plugged in or out
};

struct Clock {
  int64_t checked = 0;  // when the Zero's clock was last set from the internet, since it was switched on; 0: not yet
};

// The answer of a search for another DHCP server.
struct Search {
  std::string error;    // the search was not possible
  uint32_t server = 0;  // 0: nobody answered
};

struct Env {
  std::function<std::vector<Interface>()> interfaces;           // Wi-Fi and Ethernet with an IPv4 address
  std::function<std::vector<WiredPort>()> wired_ports;          // by name
  std::function<std::map<uint32_t, std::string>()> neighbours;  // address -> hardware address
  // Gives a wired port an address, or takes ours away (ip 0). Doesn't wait; returns the last problem.
  std::function<std::string(const std::string& iface, uint32_t ip, int prefix)> hold_address;
  // Asks on the port, as a new machine would, whether somebody hands out addresses. Takes some seconds.
  std::function<void(const std::string& iface, std::function<void(Search)>)> search_dhcp;
  std::function<void(int64_t unix_time, std::function<void(std::string error)>)> set_clock;
  std::function<Clock()> clock;
  std::function<int64_t()> now_ms;     // steady
  std::function<int64_t()> unix_time;
  bool sockets = true;                 // false: no network traffic (demo, unit tests)
};

Env system_env();
bool is_wired_port(const std::string& name);  // real Ethernet hardware
std::map<uint32_t, std::string> parse_arp(const std::string& text);  // for tests

}  // namespace sitebox::net
