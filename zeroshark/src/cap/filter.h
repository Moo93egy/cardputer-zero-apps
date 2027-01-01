#pragma once

#include <memory>
#include <string>

#include "cap/packets.h"

struct bpf_program;

namespace zeroshark::cap {

// Turns what the person typed into a pcap (BPF) filter expression. Accepts plain BPF
// ("tcp port 443 and host 10.0.0.2") plus Wireshark-style shortcuts:
//   protocol names: dns, http, tls (https), dhcp, ntp, ssh, quic, mdns, ssdp, lldp, stp, eapol, ipv4, ipv6, icmpv6
//   field tests:    ip.addr==A, ip.src==A, ip.dst==A, ipv6.addr==A, eth.addr==M, tcp.port==N, udp.port==N,
//                   tcp.srcport==N, tcp.dstport==N, udp.srcport==N, udp.dstport==N, frame.len>N
//   operators:      && || ! as well as and or not
std::string to_bpf(const std::string& expr);

// Display filters can also test decoded fields and packet contents, in Wireshark's syntax:
//   modbus.func_code == 3, pn_dcp.name contains "plc", opcua.ServiceResult != 0,
//   frame contains "GET", tcp.payload contains 01:02:03, http.request.method == "POST",
//   dns.qry.name matches "goo+gle", tcp.port in {502 4840}, ip.addr == 10.0.0.0/8
// Those are checked by decoding each packet (FieldExpr); everything else still goes to BPF.
struct FieldExpr;

// A compiled filter, used both as a capture filter (pcap_setfilter) and as a display filter
// (pcap_offline_filter, or the field tests, on stored packets).
class Filter {
 public:
  enum class Kind { Capture, Display };

  Filter();
  ~Filter();
  Filter(const Filter&) = delete;
  Filter& operator=(const Filter&) = delete;

  // Empty `expr` clears the filter (everything matches). On error returns false and sets `error`.
  // A capture filter must be BPF (the kernel runs it); a display filter may also use fields.
  bool compile(const std::string& expr, int linktype, std::string& error, Kind kind = Kind::Capture);
  bool empty() const { return expr_.empty(); }
  const std::string& expr() const { return expr_; }
  const std::string& bpf() const { return bpf_; }
  // True when the filter tests decoded fields (slower: every packet is decoded again).
  bool uses_fields() const { return fields_ != nullptr; }
  bool match(const Packet& p) const;
  const bpf_program* program() const;

 private:
  std::string expr_, bpf_;
  std::unique_ptr<bpf_program> prog_;
  bool have_ = false;
  std::shared_ptr<const FieldExpr> fields_;
  int linktype_ = 1;
};

// Parses a display filter in the field syntax. Returns nullptr and sets `error` when it is not one.
std::shared_ptr<const FieldExpr> parse_field_filter(const std::string& expr, std::string& error);
// Tests a packet, decoded with values, against a parsed field filter. `frame` is its bytes.
bool match_fields(const FieldExpr& e, const Dissection& d, uint64_t number, const uint8_t* frame, size_t caplen);

}  // namespace zeroshark::cap
