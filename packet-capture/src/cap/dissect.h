#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace packetzero::cap {

// Protocols the decoder knows. The order is also the order of the per-protocol statistics.
enum class Proto : uint8_t {
  Unknown,
  Frame,
  Ethernet,
  Vlan,
  LinuxSll,
  Radiotap,
  Wlan,
  Llc,
  Arp,
  IPv4,
  IPv6,
  Icmp,
  Icmpv6,
  Igmp,
  Tcp,
  Udp,
  Dns,
  Mdns,
  Llmnr,
  Dhcp,
  Dhcpv6,
  Ntp,
  Ssdp,
  Http,
  Tls,
  Quic,
  Ssh,
  NetbiosNs,
  Snmp,
  Syslog,
  Stp,
  Lldp,
  Eapol,
  Gre,
  Data,
  Count
};

const char* proto_name(Proto p);  // "TCP", "DNS", ...

// Wireshark's default colouring rules, in the same order of precedence.
struct Coloring {
  uint32_t bg;
  uint32_t fg;
  const char* rule;  // "TCP RST", "HTTP", ...
};

// One line of the packet details tree. Byte ranges point into the frame (for the hex view).
struct Field {
  int depth = 0;  // 0: a protocol layer, 1+: fields inside it
  std::string text;
  uint32_t off = 0;
  uint32_t len = 0;
};

struct Dissection {
  // Packet list columns.
  std::string src, dst;  // addresses (IP when there is one, else MAC)
  std::string info;
  Proto top = Proto::Unknown;  // the highest layer decoded
  // Layer stack, outermost first ("Ethernet, IPv4, TCP, TLS"), for statistics.
  std::vector<Proto> stack;
  // For conversations and endpoints.
  std::string net_src, net_dst;  // IP addresses ("" when there is no IP layer)
  uint16_t sport = 0, dport = 0;
  Proto l4 = Proto::Unknown;
  // Flags used by the colouring rules.
  bool tcp_syn = false, tcp_fin = false, tcp_rst = false, bad = false;
  bool broadcast = false;
  bool icmp_error = false;
  bool routing = false;  // OSPF, RIP, ...
  // The details tree (only when asked for: it costs time on every packet).
  std::vector<Field> fields;
};

// DLT_ link types we decode (pcap's numbers).
namespace link {
constexpr int kNull = 0;
constexpr int kEthernet = 1;
constexpr int kRaw = 101;   // LINKTYPE_RAW (pcap maps DLT_RAW 12/14 to it)
constexpr int kRawDlt = 12;
constexpr int kLoop = 108;
constexpr int kIeee80211 = 105;
constexpr int kLinuxSll = 113;
constexpr int kRadiotap = 127;
constexpr int kIPv4 = 228;
constexpr int kIPv6 = 229;
constexpr int kLinuxSll2 = 276;
}  // namespace link

// Decodes one frame. `caplen` bytes are present, the frame was `len` bytes on the wire.
// Never reads past caplen; a truncated or malformed packet decodes as far as it can.
Dissection dissect(const uint8_t* data, size_t caplen, size_t len, int linktype, bool with_fields);

Coloring coloring(const Dissection& d);

std::string mac_str(const uint8_t* p);
std::string ipv4_str(const uint8_t* p);
std::string ipv6_str(const uint8_t* p);  // RFC 5952 short form

}  // namespace packetzero::cap
