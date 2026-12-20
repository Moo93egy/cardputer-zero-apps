#pragma once

#include <cstdint>
#include <vector>

namespace packetzero::cap::demo {

// Built-in sample traffic of a small home network (Ethernet frames): ARP, DNS, a TLS session with
// its TCP handshake, HTTP, ICMP, mDNS, SSDP, DHCP, NTP, QUIC, IPv6 neighbour discovery, LLDP, a
// refused connection. Frame `i` (0, 1, 2, ...) and the time to wait before it.
struct Frame {
  std::vector<uint8_t> data;
  uint32_t gap_us = 0;
};
Frame frame(uint64_t i);

}  // namespace packetzero::cap::demo
