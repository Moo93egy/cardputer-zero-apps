#pragma once

#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace portalpass::net {

// Name lookups that ask the Wi-Fi's own name servers directly, over the Wi-Fi interface. The system's
// resolver may belong to a VPN (Tailscale writes 100.100.100.100 into /etc/resolv.conf), which cannot answer
// before the sign-in, or does not know the portal's private host names.
class Dns {
 public:
  void configure(std::vector<std::string> servers, std::string interface);
  struct Answer {
    std::string ip;     // empty: failed
    std::string error;  // "no such name", "no answer from the name server"
    std::string server;
  };
  Answer lookup(const std::string& host);
  void forget();
  const std::vector<std::string>& servers() const { return servers_; }
  const std::string& interface() const { return interface_; }

 private:
  std::vector<std::string> servers_;
  std::string interface_;
  std::mutex mutex_;
  std::map<std::string, std::pair<std::string, long long>> cache_;
};

namespace dns {
std::string query(uint16_t id, const std::string& host);
// 1: address in `ip`; 0: valid answer without an address (rcode in `rcode`); -1: not our answer.
int parse(const std::string& packet, uint16_t id, std::string& ip, int& rcode);
}  // namespace dns

// Binds a socket to an interface (works without root on Linux 5.7+). False when refused.
bool bind_to_interface(int fd, const std::string& interface);

}  // namespace portalpass::net
