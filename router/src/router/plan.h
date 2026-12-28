// Turns the settings into what the system's own programs understand: nftables rules, dnsmasq's and FRRouting's
// settings, and NetworkManager profiles. Only texts are made here, so the tests can look at them.
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "router/config.h"

namespace zerorouter {

// What is there now.
struct Live {
  std::map<std::string, std::string> ports;  // hardware address or Wi-Fi name -> "eth0"
  uint32_t out_ip = 0;                       // the Zero's address on the outside port, 0: none yet
  int out_prefix = 24;
  std::string standby;                       // the other port to the outside (main or backup), not in use now
  std::vector<std::string> dns;              // name servers of the outside
  std::set<int> dhcp_paused;                 // networks where somebody else hands out addresses
  bool forwarding_before = false;            // the system passed packets on before we did
  bool remote = false;                       // access from home is open
};

inline std::string bridge_of(const Network& n) { return "zr" + std::to_string(n.id); }
// The system's name of a port; "" when it is not plugged in. A VLAN has a name of its own.
std::string iface_of(const std::string& key, const std::map<std::string, std::string>& ports);
std::string vlan_iface(const std::string& key);

std::string nft_rules(const Config& c, const Live& live);
std::string dnsmasq_conf(const Config& c, const Live& live, const std::string& lease_file);

struct FrrText {
  std::string set, undo, mark;  // mark: a line that FRRouting's running settings contain while `set` is in force
};
FrrText frr_conf(const Config& c, const Live& live);

// The commands for NetworkManager, without the leading "nmcli". Everything of ours is called zerorouter-...
struct NmPlan {
  std::vector<std::vector<std::string>> add;
  std::vector<std::string> up;
};
NmPlan nm_plan(const Config& c, const std::map<std::string, std::string>& ports);

// Addresses the Zero must also have outside, for 1:1 mappings inside the outside port's own network.
std::vector<uint32_t> extra_addresses(const Config& c, const Live& live);
// The networks and machines that Tailscale shall lead here, like "192.168.10.0/24" and "192.168.20.11/32".
std::vector<std::string> remote_routes(const Config& c);
// The address that a machine has from home.
std::string address_from_home(const Config& c, const std::string& ip);
std::string host_label(const std::string& name);  // "PLC line 1" -> "plc-line-1"

}  // namespace zerorouter
