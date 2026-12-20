#pragma once

#include <memory>
#include <string>

#include "cap/packets.h"

struct bpf_program;

namespace packetzero::cap {

// Turns what the person typed into a pcap (BPF) filter expression. Accepts plain BPF
// ("tcp port 443 and host 10.0.0.2") plus Wireshark-style shortcuts:
//   protocol names: dns, http, tls (https), dhcp, ntp, ssh, quic, mdns, ssdp, lldp, stp, eapol, ipv4, ipv6, icmpv6
//   field tests:    ip.addr==A, ip.src==A, ip.dst==A, ipv6.addr==A, eth.addr==M, tcp.port==N, udp.port==N,
//                   tcp.srcport==N, tcp.dstport==N, udp.srcport==N, udp.dstport==N, frame.len>N
//   operators:      && || ! as well as and or not
std::string to_bpf(const std::string& expr);

// A compiled filter, used both as a capture filter (pcap_setfilter) and as a display filter
// (pcap_offline_filter on stored packets).
class Filter {
 public:
  Filter();
  ~Filter();
  Filter(const Filter&) = delete;
  Filter& operator=(const Filter&) = delete;

  // Empty `expr` clears the filter (everything matches). On error returns false and sets `error`.
  bool compile(const std::string& expr, int linktype, std::string& error);
  bool empty() const { return expr_.empty(); }
  const std::string& expr() const { return expr_; }
  const std::string& bpf() const { return bpf_; }
  bool match(const Packet& p) const;
  const bpf_program* program() const;

 private:
  std::string expr_, bpf_;
  std::unique_ptr<bpf_program> prog_;
  bool have_ = false;
};

}  // namespace packetzero::cap
