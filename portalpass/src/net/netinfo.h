#pragma once

#include <string>
#include <vector>

namespace portalpass::net {

// What the system says about the current connection. Read only.
struct NetInfo {
  bool manager = false;     // NetworkManager answered
  bool connected = false;
  bool wifi = false;
  std::string interface;    // "wlan0"
  std::string connection;   // NetworkManager's name for it
  std::string ssid;
  std::string security;     // "WPA2", "WPA2 802.1X", "" for an open network
  int signal = 0;
  std::string mac;
  std::string ip;           // "10.1.2.3/24"
  std::string gateway;
  std::vector<std::string> dns;         // from the network (DHCP)
  std::string portal_api;               // DHCP option 114 (RFC 8910)
  std::vector<std::string> system_dns;  // /etc/resolv.conf
  bool tailscale = false;               // its interface is up
  bool tailscale_dns = false;           // it answers all lookups
  std::string default_interface;        // the route other programs use
  std::string failed;                   // why a connection attempt failed, when known

  std::string address() const { return ip.substr(0, ip.find('/')); }
  bool enterprise() const { return security.find("802.1X") != std::string::npos; }
};

NetInfo read_netinfo();
// Restarts the connection (a new address, a new access check). Returns "" or why it failed.
std::string reconnect(const NetInfo& n);

// Runs a program without a shell. Returns its exit code (-1: could not start, -2: too slow).
int run_program(const std::vector<std::string>& args, std::string& out, int timeout_ms = 5000);

// Splits one "nmcli -t" line at ':' and removes the escapes.
std::vector<std::string> split_terse(const std::string& line);
void parse_device_show(const std::string& text, NetInfo& n);

}  // namespace portalpass::net
