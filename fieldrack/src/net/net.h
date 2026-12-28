#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace fieldrack::net {

using Mac = std::array<uint8_t, 6>;
std::string mac_text(const Mac& m);

struct Address {
  uint32_t ip = 0;  // host byte order
  int prefix = 0;
};

struct Interface {
  enum class Kind { Ethernet, Wifi, Loopback, Other };
  std::string name;
  Kind kind = Kind::Other;
  int index = 0;
  bool up = false, carrier = false;
  int speed_mbps = 0;
  Mac mac{};
  std::vector<Address> addresses;
  std::string label() const;  // "Ethernet, 100 Mb/s", "Ethernet, no cable"
};
std::vector<Interface> interfaces();
bool find(const std::string& name, Interface& out);
// `wanted`, or for "" the Ethernet port (one with a cable first). Empty when there is none.
std::string resolve(const std::string& wanted);

// Asks on the cable (ARP) whether another device has this address. Takes up to half a second.
bool taken(const std::string& iface, uint32_t ip);
// An address in the network of `ip` that nobody answers for, none of `not_these`. 0: none found.
uint32_t free_address(const std::string& iface, uint32_t ip, uint32_t mask, const std::vector<uint32_t>& not_these);

// Adds an address to a port for as long as the object lives. The port's other addresses, the
// Wi-Fi and the default route stay as they are: the route it adds has a low priority, so when two
// ports share a subnet, normal traffic (SSH) keeps using the port it used before. Only Ethernet
// ports are allowed.
class TemporaryAddress {
 public:
  TemporaryAddress() = default;
  ~TemporaryAddress() { remove(); }
  TemporaryAddress(const TemporaryAddress&) = delete;
  TemporaryAddress& operator=(const TemporaryAddress&) = delete;
  std::string add(const std::string& iface, uint32_t ip, int prefix);  // "" or the error
  // Puts it back when something else (NetworkManager) dropped it. Call about once a second.
  void keep();
  void remove();
  bool active() const { return ip_ != 0; }

 private:
  std::string iface_;
  uint32_t ip_ = 0;
  int prefix_ = 0;
};

// Ties a socket to a port, so its traffic can't leave through another one.
std::string bind_to(int fd, const std::string& iface);

}  // namespace fieldrack::net
