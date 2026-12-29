// What the router needs to know about the device, and what it may do to it. The demo and the tests give their own answers.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "net/ip.h"

namespace zerorouter::net {

struct Port {
  std::string key;    // hardware address, or a name for Wi-Fi (see router/config.h)
  std::string iface;  // "eth0"
  std::string model;  // "USB 10/100/1000 LAN"
  bool wifi = false;
  bool built_in = false;
  bool cable = false;
  int speed = 0;        // Mbit/s
  int64_t changes = 0;  // goes up each time a cable is plugged in or out
  std::string driver = "";  // "r8152"
};
// A USB Wi-Fi that is plugged in, but that Linux made no port of.
struct Asleep {
  std::string name;     // "UB91"
  bool driver = false;  // there is a driver, so it is the dongle that did not start
};
struct Address {
  uint32_t ip = 0;
  int prefix = 24;
};
struct Neighbour {
  std::string mac, iface;
};
struct Counters {
  uint64_t in = 0, out = 0;
};
struct Search {
  std::string error;    // the search was not possible
  uint32_t server = 0;  // 0: nobody answered
};

// A program that runs beside us and is started again when it ends.
class Child {
 public:
  ~Child() { stop(); }
  // `fd` (or -1) becomes its descriptor 3. `plain`: it gets none of our rights.
  bool start(const std::vector<std::string>& argv, int fd = -1, bool plain = false);
  void stop();
  bool running();

 private:
  int pid_ = 0;
};

// Finds them. A dongle gets ten seconds to start before it counts.
class AsleepSearch {
 public:
  AsleepSearch(std::string usb, std::string modules) : usb_(std::move(usb)), modules_(std::move(modules)) {}
  std::vector<Asleep> step(int64_t now_ms);

 private:
  struct Seen {
    std::string id, name;
    bool driver = false, wifi = false;
    int64_t since = 0, last = 0;
  };
  std::string usb_, modules_;
  std::map<std::string, Seen> seen_;  // by the place on the bus
  int64_t next_ = 0;
};

struct Env {
  std::function<std::vector<Port>()> ports;
  std::function<std::vector<Asleep>()> asleep;
  std::function<Address(const std::string& iface)> address;       // the first one, ip 0: none
  std::function<uint32_t(const std::string& iface)> gateway;      // of the default route there, 0: none
  std::function<std::map<uint32_t, Neighbour>()> neighbours;
  std::function<Counters(const std::string& iface)> counters;
  // Runs a program to its end, 8 seconds at most. Returns its exit code; -1: it could not run.
  std::function<int(const std::vector<std::string>& argv, const std::string& in, std::string& out)> run;
  std::function<std::string(const std::string& path)> read;
  std::function<bool(const std::string& path, const std::string& text)> write;
  // Asks on the port, as a new machine would, whether somebody hands out addresses. Takes some seconds.
  std::function<void(const std::string& iface, std::function<void(Search)>)> search_dhcp;
  std::function<std::set<uint32_t>(const std::string& iface, const std::vector<uint32_t>&)> taken;  // who else has them (ARP)
  // Opens a connection to a well-known address over this interface. The answer is the time it took in ms, or -1.
  std::function<void(const std::string& iface, std::function<void(int)>)> probe;
  std::function<bool(const std::string& iface, const std::string& mac)> wake;  // Wake on LAN
  // Asks the Tailscale program of this device. Returns the HTTP status, 0: it is not there.
  std::function<int(const std::string& method, const std::string& path, const std::string& body, std::string& out)> tailscale;
  std::function<int64_t()> now_ms;  // steady
  std::function<int64_t()> unix_time;
  bool real = true;  // false: no programs and no sockets (demo, unit tests)
};

class Loop;
Env system_env(Loop& loop);
std::map<uint32_t, Neighbour> parse_arp(const std::string& text);
uint32_t parse_gateway(const std::string& text, const std::string& iface);  // /proc/net/route

}  // namespace zerorouter::net
