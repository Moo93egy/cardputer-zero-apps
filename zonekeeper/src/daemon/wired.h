// The fixed address of a wired port. Setting an address takes the right CAP_NET_ADMIN, which a program that reads
// questions from the network should not have. So a small second process holds that right: it is split off before
// anything else happens, reads only fixed-size orders from the server over a pipe of its own, and checks each one.
// It takes the addresses away again when the server ends.
#pragma once

#include <cstdint>
#include <map>
#include <string>

#include "dns/loop.h"

namespace zonekeeper {

class Wired {
 public:
  // Splits off the helper and gives up its rights in this process. Call it first in main(). False: could not.
  bool start();
  void attach(dns::Loop& loop);
  // Ask for an address on a port (ip 0: take ours away). Never waits. Returns what went wrong the last time, or "".
  std::string hold(const std::string& iface, uint32_t ip, int prefix);

 private:
  struct Port {
    uint32_t ip = 0;
    bool asked = false;  // no reply yet
    int64_t again = 0;   // after an error
    std::string error;
  };
  void on_reply();
  int fd_ = -1;
  std::map<std::string, Port> ports_;
};

}  // namespace zonekeeper
