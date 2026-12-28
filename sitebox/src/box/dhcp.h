// Hands out addresses (DHCP, RFC 2131, and BOOTP). It only thinks: packets come in and go out through functions.
#pragma once

#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "box/config.h"
#include "net/ip.h"

namespace sitebox {

std::string maker_of(const std::string& mac);  // "Siemens", or ""

class Dhcp {
 public:
  struct Links {  // what the other services can offer to a device that asks for it
    bool time = false, log = false, tftp = false;
  };
  std::function<void(const std::string& packet, uint32_t to)> send;
  std::function<void(uint32_t ip)> poke;                         // makes the system look for a machine at an address
  std::function<std::map<uint32_t, std::string>()> neighbours;   // what it found
  std::function<void()> changed;                                 // the remembered devices changed
  std::function<void()> other_server;                            // a device chose somebody else's offer
  Links links;

  void configure(const Config& c, uint32_t own, int prefix);
  void packet(const uint8_t* p, size_t n, int64_t now, int64_t unix_now);
  void tick(int64_t now, int64_t unix_now);
  bool busy() const { return !waiting_.empty(); }
  void forget(const std::string& mac);
  void drop_waiting() { waiting_.clear(); }

  nlohmann::json devices(int64_t now) const;
  int active(int64_t now) const;
  bool full() const { return full_; }

  nlohmann::json save() const;
  void load(const nlohmann::json& j);

 private:
  struct Entry {
    uint32_t ip = 0;
    int64_t until = 0;    // steady ms; 0: only remembered
    int64_t seen = 0;     // unix
    std::string name, vendor, problem;
    bool bootp = false;
    bool acked = false;   // the device took it; else only offered
  };
  struct Request {
    uint8_t type = 0;  // 0: BOOTP
    uint32_t xid = 0, client = 0, asked = 0, server = 0;
    uint16_t flags = 0;
    std::string chaddr, mac, name, vendor, wants, relay;
    bool has_wants = false;
  };
  struct Waiting {
    Request r;
    uint32_t ip = 0;
    int64_t due = 0;
    int tries = 0;
  };
  bool parse(const uint8_t* p, size_t n, Request& r) const;
  const Device* known(const std::string& mac) const;
  bool usable(uint32_t ip, const std::string& mac, int64_t now) const;
  uint32_t choose(const Request& r, int64_t now) const;
  void offer(const Request& r, int64_t now, int tries);
  void give(const Request& r, uint32_t ip, int64_t now);
  void reply(const Request& r, uint8_t type, uint32_t ip);
  bool in_network(uint32_t ip) const { return ((ip ^ own_) & net::mask_of(prefix_)) == 0; }
  void remember_limit();

  Config config_;
  uint32_t own_ = 0;
  int prefix_ = 24;
  Range range_;
  std::map<std::string, Entry> entries_;        // by hardware address
  std::map<uint32_t, int64_t> taken_;           // found in use by a machine that did not ask us, until
  std::map<uint32_t, int64_t> checked_;         // found free, until
  std::map<std::string, Waiting> waiting_;      // looking whether the address is free
  bool full_ = false;
};

}  // namespace sitebox
