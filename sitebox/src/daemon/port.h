// What the server needs special rights for: the fixed address of the Ethernet port, the search for another DHCP
// server, and setting the clock. A program that reads questions from the network should not have these rights. So a
// small second process holds them: it is split off before anything else happens, reads only fixed-size orders from the
// server over a pipe of its own, and checks each one. It takes the addresses away again when the server ends.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>

#include "net/env.h"
#include "net/loop.h"

namespace sitebox {

class PortHelper {
 public:
  // Splits off the helper and gives up its rights in this process. Call it first in main(). False: could not.
  bool start();
  void attach(net::Loop& loop);
  // Ask for an address on a port (ip 0: take ours away). Never waits. Returns what went wrong the last time, or "".
  std::string hold(const std::string& iface, uint32_t ip, int prefix);
  // One at a time; a new one replaces the one before.
  void search(const std::string& iface, std::function<void(net::Search)> done);
  void set_clock(int64_t unix_time, std::function<void(std::string)> done);

 private:
  struct Port {
    uint32_t ip = 0;
    bool asked = false;  // no reply yet
    int64_t again = 0;   // after an error
    std::string error;
  };
  void on_reply();
  int fd_ = -1;
  std::function<void(net::Search)> searched_;
  std::function<void(std::string)> clock_set_;
  std::map<std::string, Port> ports_;
};

}  // namespace sitebox
