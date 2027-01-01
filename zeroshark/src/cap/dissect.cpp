#include "cap/dissect.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

namespace zeroshark::cap {

namespace {

const char* const kNames[] = {"Unknown", "Frame", "Ethernet", "802.1Q", "SLL", "Radiotap", "802.11", "LLC", "ARP",
                              "IPv4", "IPv6", "ICMP", "ICMPv6", "IGMP", "TCP", "UDP", "DNS", "MDNS", "LLMNR", "DHCP",
                              "DHCPv6", "NTP", "SSDP", "HTTP", "TLS", "QUIC", "SSH", "NBNS", "SNMP", "Syslog", "STP",
                              "LLDP", "EAPOL", "GRE", "Modbus/TCP", "PN-RT", "PN-DCP", "PN-PTCP",
                              "PNIO-AL", "PNIO", "OPC UA", "Data"};
static_assert(sizeof(kNames) / sizeof(kNames[0]) == static_cast<size_t>(Proto::Count), "names");
const char* const kFilterNames[] = {"", "frame", "eth", "vlan", "sll", "radiotap", "wlan", "llc", "arp", "ip", "ipv6",
                                    "icmp", "icmpv6", "igmp", "tcp", "udp", "dns", "mdns", "llmnr", "dhcp", "dhcpv6",
                                    "ntp", "ssdp", "http", "tls", "quic", "ssh", "nbns", "snmp", "syslog", "stp", "lldp",
                                    "eapol", "gre", "mbtcp", "pn_rt", "pn_dcp", "pn_ptcp", "pn_alarm", "pn_cm", "opcua",
                                    "data"};
static_assert(sizeof(kFilterNames) / sizeof(kFilterNames[0]) == static_cast<size_t>(Proto::Count), "filter names");

std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string fmt(const char* f, ...) {
  char buf[256];
  va_list ap;
  va_start(ap, f);
  vsnprintf(buf, sizeof buf, f, ap);
  va_end(ap);
  return buf;
}

// Printable text, with control characters dropped (for HTTP lines, SSH banners, SNI, names).
std::string printable(const uint8_t* p, size_t n, size_t max = 120) {
  std::string s;
  for (size_t i = 0; i < n && s.size() < max; ++i) {
    const uint8_t c = p[i];
    if (c >= 32 && c < 127) s += static_cast<char>(c);
    else if (c == '\t') s += ' ';
    else s += '.';
  }
  return s;
}

const char* ether_type_name(uint16_t t) {
  switch (t) {
    case 0x0800: return "IPv4";
    case 0x0806: return "ARP";
    case 0x86DD: return "IPv6";
    case 0x8100: return "802.1Q";
    case 0x88A8: return "802.1ad";
    case 0x88CC: return "LLDP";
    case 0x888E: return "EAPOL";
    case 0x8863: return "PPPoE discovery";
    case 0x8864: return "PPPoE session";
    case 0x8847: return "MPLS";
    case 0x88F7: return "PTP";
    case 0x893A: return "IEEE 1905.1";
    default: return nullptr;
  }
}

const char* ip_proto_name(uint8_t p) {
  switch (p) {
    case 1: return "ICMP";
    case 2: return "IGMP";
    case 6: return "TCP";
    case 17: return "UDP";
    case 41: return "IPv6";
    case 47: return "GRE";
    case 50: return "ESP";
    case 51: return "AH";
    case 58: return "ICMPv6";
    case 89: return "OSPF";
    case 103: return "PIM";
    case 112: return "VRRP";
    case 132: return "SCTP";
    default: return nullptr;
  }
}

const char* dns_type_name(uint16_t t) {
  switch (t) {
    case 1: return "A";
    case 2: return "NS";
    case 5: return "CNAME";
    case 6: return "SOA";
    case 12: return "PTR";
    case 13: return "HINFO";
    case 15: return "MX";
    case 16: return "TXT";
    case 28: return "AAAA";
    case 33: return "SRV";
    case 41: return "OPT";
    case 47: return "NSEC";
    case 64: return "SVCB";
    case 65: return "HTTPS";
    case 255: return "ANY";
    default: return nullptr;
  }
}

class Decoder {
 public:
  Decoder(const uint8_t* d, size_t cap, size_t len, Dissection& r, bool f, bool v)
      : d_(d), cap_(cap), len_(len), r_(r), f_(f), v_(v) {}

  void run(int linktype) {
    push(Proto::Frame);
    num("frame.len", static_cast<int64_t>(len_));
    num("frame.cap_len", static_cast<int64_t>(cap_));
    bytes("frame", 0, cap_);
    if (f_) {
      layer(fmt("Frame: %zu bytes on wire, %zu bytes captured", len_, cap_), 0, static_cast<uint32_t>(cap_));
      if (cap_ < len_) field("[Packet truncated by the capture length]", 0, 0);
    }
    switch (linktype) {
      case link::kEthernet: ethernet(0); break;
      case link::kLinuxSll: sll(0); break;
      case link::kLinuxSll2: sll2(0); break;
      case link::kRaw:
      case link::kRawDlt:
      case 14:
        raw_ip(0);
        break;
      case link::kIPv4: ipv4(0); break;
      case link::kIPv6: ipv6(0); break;
      case link::kNull:
      case link::kLoop: null_loop(0); break;
      case link::kRadiotap: radiotap(0); break;
      case link::kIeee80211: wlan(0, cap_); break;
      default:
        r_.info = fmt("Link type %d (not decoded)", linktype);
        data(0, cap_);
        break;
    }
    if (r_.info.empty()) r_.info = fmt("%s", proto_name(r_.top));
  }

 private:
  bool have(size_t o, size_t n) const { return o <= cap_ && n <= cap_ - o; }
  uint8_t u8(size_t o) const { return o < cap_ ? d_[o] : 0; }
  uint16_t be16(size_t o) const { return have(o, 2) ? static_cast<uint16_t>(d_[o] << 8 | d_[o + 1]) : 0; }
  uint32_t be32(size_t o) const {
    return have(o, 4) ? (uint32_t(d_[o]) << 24 | uint32_t(d_[o + 1]) << 16 | uint32_t(d_[o + 2]) << 8 | d_[o + 3]) : 0;
  }
  uint16_t le16(size_t o) const { return have(o, 2) ? static_cast<uint16_t>(d_[o] | d_[o + 1] << 8) : 0; }

  void push(Proto p) {
    r_.stack.push_back(p);
    if (p != Proto::Data) r_.top = p;
  }
  void layer(std::string text, size_t off, size_t len) {
    if (f_) r_.fields.push_back({0, std::move(text), static_cast<uint32_t>(std::min(off, cap_)), static_cast<uint32_t>(clamp_len(off, len))});
  }
  void field(std::string text, size_t off, size_t len, int depth = 1) {
    if (f_) r_.fields.push_back({depth, std::move(text), static_cast<uint32_t>(std::min(off, cap_)), static_cast<uint32_t>(clamp_len(off, len))});
  }
  size_t clamp_len(size_t off, size_t len) const { return off >= cap_ ? 0 : std::min(len, cap_ - off); }
  void truncated(size_t off) { field("[Truncated]", off, 0); }

  // Named values for display filters.
  void num(const char* name, int64_t n, size_t off = 0, size_t len = 0) {
    if (!v_) return;
    Value x;
    x.name = name;
    x.num = n;
    x.is_num = true;
    x.text = std::to_string(n);
    x.off = static_cast<uint32_t>(std::min(off, cap_));
    x.len = static_cast<uint32_t>(clamp_len(off, len));
    r_.values.push_back(std::move(x));
  }
  void str(const char* name, std::string t, size_t off = 0, size_t len = 0) {
    if (!v_) return;
    Value x;
    x.name = name;
    x.text = std::move(t);
    x.off = static_cast<uint32_t>(std::min(off, cap_));
    x.len = static_cast<uint32_t>(clamp_len(off, len));
    r_.values.push_back(std::move(x));
  }
  void bytes(const char* name, size_t off, size_t len) {
    if (!v_) return;
    Value x;
    x.name = name;
    x.off = static_cast<uint32_t>(std::min(off, cap_));
    x.len = static_cast<uint32_t>(clamp_len(off, len));
    r_.values.push_back(std::move(x));
  }

  void data(size_t o, size_t n) {
    n = clamp_len(o, n);
    if (n == 0) return;
    push(Proto::Data);
    bytes("data", o, n);
    bytes("data.data", o, n);
    num("data.len", static_cast<int64_t>(n));
    layer(fmt("Data (%zu bytes)", n), o, n);
    if (f_) field(printable(d_ + o, std::min<size_t>(n, 48)), o, n);
  }

  // ---------- link layers ----------

  void ethernet(size_t o) {
    if (!have(o, 14)) {
      push(Proto::Ethernet);
      layer("Ethernet II (truncated)", o, cap_ - std::min(o, cap_));
      return;
    }
    push(Proto::Ethernet);
    const std::string dst = mac_str(d_ + o), src = mac_str(d_ + o + 6);
    r_.src = src;
    r_.dst = dst;
    r_.broadcast = (d_[o] & 1) != 0;
    uint16_t type = be16(o + 12);
    str("eth.dst", dst, o, 6);
    str("eth.src", src, o + 6, 6);
    str("eth.addr", dst, o, 6);
    str("eth.addr", src, o + 6, 6);
    num("eth.type", type, o + 12, 2);
    layer("Ethernet II, Src: " + src + ", Dst: " + dst, o, 14);
    field("Destination: " + dst + (dst == "ff:ff:ff:ff:ff:ff" ? " (Broadcast)" : (d_[o] & 1) ? " (Multicast)" : ""), o, 6);
    field("Source: " + src, o + 6, 6);
    if (type <= 1500) {
      field(fmt("Length: %u", type), o + 12, 2);
      llc(o + 14, type);
      return;
    }
    const char* tn = ether_type_name(type);
    field(fmt("Type: %s (0x%04x)", tn ? tn : "Unknown", type), o + 12, 2);
    ether_payload(o + 14, type);
  }

  void ether_payload(size_t o, uint16_t type) {
    switch (type) {
      case 0x0800: ipv4(o); break;
      case 0x86DD: ipv6(o); break;
      case 0x0806: arp(o); break;
      case 0x8100:
      case 0x88A8: vlan(o); break;
      case 0x88CC: lldp(o); break;
      case 0x888E: eapol(o); break;
      case 0x8892: profinet(o); break;
      default: {
        const char* tn = ether_type_name(type);
        r_.info = tn ? fmt("%s", tn) : fmt("Ethertype 0x%04x", type);
        data(o, cap_ - std::min(o, cap_));
      }
    }
  }

  void vlan(size_t o) {
    push(Proto::Vlan);
    if (!have(o, 4)) return truncated(o);
    const uint16_t tci = be16(o), type = be16(o + 2);
    layer(fmt("802.1Q Virtual LAN, PRI: %u, ID: %u", tci >> 13, tci & 0x0fff), o, 4);
    num("vlan.id", tci & 0x0fff, o, 2);
    num("vlan.priority", tci >> 13, o, 1);
    num("vlan.etype", type, o + 2, 2);
    field(fmt("Priority: %u", tci >> 13), o, 2);
    field(fmt("ID: %u", tci & 0x0fff), o, 2);
    const char* tn = ether_type_name(type);
    field(fmt("Type: %s (0x%04x)", tn ? tn : "Unknown", type), o + 2, 2);
    ether_payload(o + 4, type);
  }

  void sll(size_t o) {
    push(Proto::LinuxSll);
    if (!have(o, 16)) return truncated(o);
    const uint16_t ptype = be16(o), alen = be16(o + 4), proto = be16(o + 14);
    static const char* const kPt[] = {"Unicast to us", "Broadcast", "Multicast", "Unicast to another host", "Sent by us"};
    layer("Linux cooked capture v1", o, 16);
    field(fmt("Packet type: %s (%u)", ptype < 5 ? kPt[ptype] : "?", ptype), o, 2);
    if (alen == 6) {
      r_.src = mac_str(d_ + o + 6);
      field("Source: " + r_.src, o + 6, 6);
    }
    field(fmt("Protocol: 0x%04x", proto), o + 14, 2);
    ether_payload(o + 16, proto);
  }

  void sll2(size_t o) {
    push(Proto::LinuxSll);
    if (!have(o, 20)) return truncated(o);
    const uint16_t proto = be16(o);
    const uint32_t ifindex = be32(o + 4);
    const uint8_t alen = u8(o + 11);
    layer("Linux cooked capture v2", o, 20);
    field(fmt("Protocol: 0x%04x", proto), o, 2);
    field(fmt("Interface index: %u", ifindex), o + 4, 4);
    if (alen == 6) {
      r_.src = mac_str(d_ + o + 12);
      field("Source: " + r_.src, o + 12, 6);
    }
    ether_payload(o + 20, proto);
  }

  void null_loop(size_t o) {
    if (!have(o, 4)) return;
    uint32_t fam = le16(o) | (uint32_t(le16(o + 2)) << 16);
    if (fam > 0xffff) fam = be32(o);
    layer(fmt("Null/Loopback, family %u", fam), o, 4);
    if (fam == 2) ipv4(o + 4);
    else if (fam == 10 || fam == 24 || fam == 28 || fam == 30) ipv6(o + 4);
    else data(o + 4, cap_ - std::min(o + 4, cap_));
  }

  void raw_ip(size_t o) {
    const uint8_t v = u8(o) >> 4;
    if (v == 4) ipv4(o);
    else if (v == 6) ipv6(o);
    else data(o, cap_);
  }

  void llc(size_t o, size_t n) {
    push(Proto::Llc);
    if (!have(o, 3)) return truncated(o);
    const uint8_t dsap = u8(o), ssap = u8(o + 1), ctl = u8(o + 2);
    layer(fmt("Logical-Link Control, DSAP 0x%02x, SSAP 0x%02x", dsap, ssap), o, 3);
    if (dsap == 0x42 && ssap == 0x42) return stp(o + 3);
    if (dsap == 0xAA && ssap == 0xAA && ctl == 0x03 && have(o, 8)) {
      const uint16_t type = be16(o + 6);
      field(fmt("SNAP type: 0x%04x", type), o + 3, 5);
      return ether_payload(o + 8, type);
    }
    data(o + 3, n > 3 ? n - 3 : 0);
  }

  void stp(size_t o) {
    push(Proto::Stp);
    if (!have(o, 35)) {
      r_.info = "Spanning Tree";
      return truncated(o);
    }
    const uint8_t type = u8(o + 3);
    const uint16_t root_pri = be16(o + 5);
    const std::string root = mac_str(d_ + o + 7);
    const uint32_t cost = be32(o + 13);
    layer("Spanning Tree Protocol", o, 35);
    field(fmt("Protocol version: %u", u8(o + 2)), o + 2, 1);
    field(fmt("BPDU type: 0x%02x (%s)", type, type == 0x02 ? "RST/MST" : type == 0 ? "Configuration" : "TCN"), o + 3, 1);
    field(fmt("Root identifier: %u / %s", root_pri, root.c_str()), o + 5, 8);
    field(fmt("Root path cost: %u", cost), o + 13, 4);
    r_.info = fmt("Conf. Root = %u/%s  Cost = %u", root_pri, root.c_str(), cost);
  }

  void lldp(size_t o) {
    push(Proto::Lldp);
    layer("Link Layer Discovery Protocol", o, cap_ - std::min(o, cap_));
    std::string chassis, port, name;
    size_t p = o;
    for (int guard = 0; guard < 64 && have(p, 2); ++guard) {
      const uint16_t h = be16(p);
      const uint8_t t = h >> 9;
      const uint16_t l = h & 0x1ff;
      if (t == 0 || !have(p + 2, l)) break;
      const uint8_t* v = d_ + p + 2;
      std::string txt;
      if ((t == 1 || t == 2) && l > 1) txt = (v[0] == 4 && l == 7) ? mac_str(v + 1) : printable(v + 1, l - 1, 60);
      else if (t == 5 || t == 4 || t == 6) txt = printable(v, l, 60);
      if (t == 1) chassis = txt, field("Chassis Id: " + txt, p, l + 2u);
      else if (t == 2) port = txt, field("Port Id: " + txt, p, l + 2u);
      else if (t == 3) field(fmt("Time to live: %u s", be16(p + 2)), p, l + 2u);
      else if (t == 4) field("Port description: " + txt, p, l + 2u);
      else if (t == 5) name = txt, field("System name: " + txt, p, l + 2u);
      else if (t == 6) field("System description: " + txt, p, l + 2u);
      else field(fmt("TLV type %u, %u bytes", t, l), p, l + 2u);
      p += 2 + l;
    }
    r_.info = (name.empty() ? chassis : name) + (port.empty() ? "" : " port " + port);
  }

  void eapol(size_t o) {
    push(Proto::Eapol);
    if (!have(o, 4)) return truncated(o);
    static const char* const kT[] = {"EAP Packet", "Start", "Logoff", "Key", "ASF Alert"};
    const uint8_t t = u8(o + 1);
    layer("802.1X Authentication", o, 4u + be16(o + 2));
    field(fmt("Version: %u", u8(o)), o, 1);
    field(fmt("Type: %s (%u)", t < 5 ? kT[t] : "?", t), o + 1, 1);
    r_.info = t == 3 ? "Key (4-way handshake)" : (t < 5 ? kT[t] : "EAPOL");
  }

  // ---------- 802.11 ----------

  void radiotap(size_t o) {
    push(Proto::Radiotap);
    if (!have(o, 8)) return truncated(o);
    const uint16_t hlen = le16(o + 2);
    layer(fmt("Radiotap Header, length %u", hlen), o, hlen);
    if (!have(o, hlen)) return truncated(o);
    wlan(o + hlen, cap_ - (o + hlen));
  }

  void wlan(size_t o, size_t n) {
    push(Proto::Wlan);
    if (!have(o, 10)) return truncated(o);
    const uint8_t fc0 = u8(o), fc1 = u8(o + 1);
    const int type = (fc0 >> 2) & 3, sub = fc0 >> 4;
    static const char* const kMgmt[] = {"Association Request", "Association Response", "Reassociation Request",
                                        "Reassociation Response", "Probe Request", "Probe Response", "Timing Advert",
                                        "Reserved", "Beacon frame", "ATIM", "Disassociate", "Authentication",
                                        "Deauthentication", "Action", "Action No Ack", "Reserved"};
    static const char* const kCtl[] = {"?", "?", "Trigger", "TACK", "Beamforming Report", "VHT NDP", "Extension",
                                       "Wrapper", "Block Ack Req", "Block Ack", "PS-Poll", "RTS", "CTS", "ACK",
                                       "CF-End", "CF-End+Ack"};
    std::string what = type == 0 ? kMgmt[sub] : type == 1 ? kCtl[sub] : (sub & 8) ? "QoS Data" : "Data";
    if (type == 2 && (sub & 4)) what += " (Null)";
    layer("IEEE 802.11 " + what, o, n);
    field(fmt("Frame control: 0x%02x%02x, type %d, subtype %d", fc0, fc1, type, sub), o, 2);
    r_.info = what;
    if (type == 1) {
      r_.dst = mac_str(d_ + o + 4);
      field("Receiver address: " + r_.dst, o + 4, 6);
      if (have(o, 16) && sub != 12 && sub != 13) r_.src = mac_str(d_ + o + 10);
      return;
    }
    if (!have(o, 24)) return truncated(o);
    r_.dst = mac_str(d_ + o + 4);
    r_.src = mac_str(d_ + o + 10);
    field("Receiver address: " + r_.dst, o + 4, 6);
    field("Transmitter address: " + r_.src, o + 10, 6);
    field("BSS Id: " + mac_str(d_ + o + 16), o + 16, 6);
    size_t h = 24;
    if (type == 2 && (fc1 & 3) == 3) h += 6;
    if (type == 2 && (sub & 8)) h += 2;
    if (fc1 & 0x40) {
      field("[Protected frame]", o, 2);
      return;
    }
    if (type == 0 && (sub == 8 || sub == 5 || sub == 4)) {
      size_t p = o + h + (sub == 4 ? 0 : 12);
      if (have(p, 2) && u8(p) == 0) {
        const uint8_t l = u8(p + 1);
        if (have(p + 2, l)) {
          const std::string ssid = l ? printable(d_ + p + 2, l, 32) : "<hidden>";
          field("SSID: " + ssid, p, l + 2u);
          r_.info += ", SSID=" + ssid;
        }
      }
      return;
    }
    if (type == 2 && !(sub & 4) && have(o + h, 8)) llc(o + h, n > h ? n - h : 0);
  }

  // ---------- ARP ----------

  void arp(size_t o) {
    push(Proto::Arp);
    if (!have(o, 28)) {
      r_.info = "ARP (truncated)";
      return truncated(o);
    }
    const uint16_t op = be16(o + 6);
    const std::string sha = mac_str(d_ + o + 8), spa = ipv4_str(d_ + o + 14), tha = mac_str(d_ + o + 18),
                      tpa = ipv4_str(d_ + o + 24);
    layer(fmt("Address Resolution Protocol (%s)", op == 1 ? "request" : op == 2 ? "reply" : "?"), o, 28);
    num("arp.opcode", op, o + 6, 2);
    str("arp.src.hw_mac", sha, o + 8, 6);
    str("arp.src.proto_ipv4", spa, o + 14, 4);
    str("arp.dst.hw_mac", tha, o + 18, 6);
    str("arp.dst.proto_ipv4", tpa, o + 24, 4);
    field(fmt("Opcode: %s (%u)", op == 1 ? "request" : op == 2 ? "reply" : "?", op), o + 6, 2);
    field("Sender MAC address: " + sha, o + 8, 6);
    field("Sender IP address: " + spa, o + 14, 4);
    field("Target MAC address: " + tha, o + 18, 6);
    field("Target IP address: " + tpa, o + 24, 4);
    if (op == 1) r_.info = spa == tpa ? "Gratuitous ARP for " + spa : "Who has " + tpa + "? Tell " + spa;
    else if (op == 2) r_.info = spa + " is at " + sha;
    else r_.info = fmt("ARP opcode %u", op);
  }

  // ---------- IP ----------

  void ipv4(size_t o) {
    push(Proto::IPv4);
    if (!have(o, 20)) return truncated(o);
    const uint8_t ihl = (u8(o) & 0x0f) * 4;
    const uint16_t total = be16(o + 2), id = be16(o + 4), frag = be16(o + 6);
    const uint8_t ttl = u8(o + 8), proto = u8(o + 9);
    const std::string src = ipv4_str(d_ + o + 12), dst = ipv4_str(d_ + o + 16);
    r_.src = r_.net_src = src;
    r_.dst = r_.net_dst = dst;
    if (dst == "255.255.255.255" || (u8(o + 16) & 0xF0) == 0xE0) r_.broadcast = true;
    layer("Internet Protocol Version 4, Src: " + src + ", Dst: " + dst, o, ihl);
    str("ip.src", src, o + 12, 4);
    str("ip.dst", dst, o + 16, 4);
    str("ip.addr", src, o + 12, 4);
    str("ip.addr", dst, o + 16, 4);
    num("ip.ttl", ttl, o + 8, 1);
    num("ip.proto", proto, o + 9, 1);
    num("ip.len", total, o + 2, 2);
    num("ip.id", id, o + 4, 2);
    num("ip.dsfield.dscp", u8(o + 1) >> 2, o + 1, 1);
    num("ip.flags.df", (frag & 0x4000) ? 1 : 0, o + 6, 1);
    num("ip.flags.mf", (frag & 0x2000) ? 1 : 0, o + 6, 1);
    field(fmt("Header length: %u bytes", ihl), o, 1);
    field(fmt("DSCP: %u, ECN: %u", u8(o + 1) >> 2, u8(o + 1) & 3), o + 1, 1);
    field(fmt("Total length: %u", total), o + 2, 2);
    field(fmt("Identification: 0x%04x (%u)", id, id), o + 4, 2);
    field(fmt("Flags: %s%s, Fragment offset: %u", frag & 0x4000 ? "DF " : "", frag & 0x2000 ? "MF" : "",
              (frag & 0x1fff) * 8u),
          o + 6, 2);
    field(fmt("Time to live: %u", ttl), o + 8, 1);
    const char* pn = ip_proto_name(proto);
    field(fmt("Protocol: %s (%u)", pn ? pn : "Unknown", proto), o + 9, 1);
    field(fmt("Header checksum: 0x%04x", be16(o + 10)), o + 10, 2);
    field("Source address: " + src, o + 12, 4);
    field("Destination address: " + dst, o + 16, 4);
    if (ihl < 20) {
      r_.bad = true;
      field("[Bad header length]", o, 1);
      return;
    }
    size_t end = o + std::max<size_t>(total, ihl);
    if (total < ihl) end = cap_;
    end = std::min(end, cap_);
    if (frag & 0x1fff) {
      r_.info = fmt("Fragmented IP protocol (proto=%s %u, off=%u, ID=%04x)", pn ? pn : "?", proto, (frag & 0x1fff) * 8u, id);
      data(o + ihl, end - std::min(end, o + ihl));
      return;
    }
    if (proto == 89 || proto == 112 || proto == 103) r_.routing = true;
    transport(proto, o + ihl, end, false);
  }

  void ipv6(size_t o) {
    push(Proto::IPv6);
    if (!have(o, 40)) return truncated(o);
    const uint16_t plen = be16(o + 4);
    uint8_t next = u8(o + 6);
    const uint8_t hop = u8(o + 7);
    const std::string src = ipv6_str(d_ + o + 8), dst = ipv6_str(d_ + o + 24);
    r_.src = r_.net_src = src;
    r_.dst = r_.net_dst = dst;
    if (u8(o + 24) == 0xff) r_.broadcast = true;
    layer("Internet Protocol Version 6, Src: " + src + ", Dst: " + dst, o, 40);
    str("ipv6.src", src, o + 8, 16);
    str("ipv6.dst", dst, o + 24, 16);
    str("ipv6.addr", src, o + 8, 16);
    str("ipv6.addr", dst, o + 24, 16);
    num("ipv6.hlim", hop, o + 7, 1);
    num("ipv6.nxt", next, o + 6, 1);
    field(fmt("Traffic class: 0x%02x, Flow label: 0x%05x", (be16(o) >> 4) & 0xff, be32(o) & 0xfffff), o, 4);
    field(fmt("Payload length: %u", plen), o + 4, 2);
    const char* pn = ip_proto_name(next);
    field(fmt("Next header: %s (%u)", pn ? pn : "Unknown", next), o + 6, 1);
    field(fmt("Hop limit: %u", hop), o + 7, 1);
    field("Source address: " + src, o + 8, 16);
    field("Destination address: " + dst, o + 24, 16);
    size_t p = o + 40;
    const size_t end = std::min(cap_, o + 40 + plen);
    for (int guard = 0; guard < 8; ++guard) {
      if (next == 0 || next == 43 || next == 60) {
        if (!have(p, 2)) return truncated(p);
        const size_t l = (u8(p + 1) + 1u) * 8u;
        field(fmt("%s extension header, %zu bytes", next == 0 ? "Hop-by-hop" : next == 43 ? "Routing" : "Destination",
                  l),
              p, l);
        next = u8(p);
        p += l;
      } else if (next == 44) {
        if (!have(p, 8)) return truncated(p);
        const uint16_t off = be16(p + 2) & 0xfff8;
        field(fmt("Fragment header, offset %u", off), p, 8);
        next = u8(p);
        p += 8;
        if (off) {
          r_.info = "IPv6 fragment";
          return data(p, end - std::min(end, p));
        }
      } else {
        break;
      }
    }
    transport(next, p, end, true);
  }

  void transport(uint8_t proto, size_t o, size_t end, bool v6) {
    switch (proto) {
      case 6: tcp(o, end); break;
      case 17: udp(o, end); break;
      case 1: icmp(o, end); break;
      case 58: icmpv6(o, end); break;
      case 2: igmp(o, end); break;
      case 47: gre(o, end); break;
      case 4: ipv4(o); break;
      case 41: ipv6(o); break;
      default: {
        const char* pn = ip_proto_name(proto);
        r_.info = pn ? fmt("%s", pn) : fmt("IP protocol %u", proto);
        (void)v6;
        data(o, end - std::min(end, o));
      }
    }
  }

  void gre(size_t o, size_t end) {
    push(Proto::Gre);
    if (!have(o, 4)) return truncated(o);
    const uint16_t flags = be16(o), type = be16(o + 2);
    size_t h = 4 + ((flags & 0x8000) ? 4 : 0) + ((flags & 0x2000) ? 4 : 0) + ((flags & 0x1000) ? 4 : 0);
    layer(fmt("Generic Routing Encapsulation (0x%04x)", type), o, h);
    r_.info = fmt("GRE, type 0x%04x", type);
    if (type == 0x6558) ethernet(o + h);
    else if (type == 0x0800 || type == 0x86DD) ether_payload(o + h, type);
    else data(o + h, end - std::min(end, o + h));
  }

  void icmp(size_t o, size_t end) {
    push(Proto::Icmp);
    r_.l4 = Proto::Icmp;
    if (!have(o, 4)) return truncated(o);
    const uint8_t type = u8(o), code = u8(o + 1);
    num("icmp.type", type, o, 1);
    num("icmp.code", code, o + 1, 1);
    std::string what;
    switch (type) {
      case 0: what = "Echo (ping) reply"; break;
      case 8: what = "Echo (ping) request"; break;
      case 3: {
        static const char* const kUnr[] = {"Network unreachable", "Host unreachable", "Protocol unreachable",
                                           "Port unreachable", "Fragmentation needed", "Source route failed"};
        what = std::string("Destination unreachable (") + (code < 6 ? kUnr[code] : "?") + ")";
        r_.icmp_error = true;
        break;
      }
      case 5: what = "Redirect"; r_.icmp_error = true; break;
      case 11: what = "Time-to-live exceeded"; r_.icmp_error = true; break;
      case 12: what = "Parameter problem"; r_.icmp_error = true; break;
      case 13: what = "Timestamp request"; break;
      case 14: what = "Timestamp reply"; break;
      case 9: what = "Router advertisement"; break;
      case 10: what = "Router solicitation"; break;
      default: what = fmt("Type %u", type);
    }
    layer("Internet Control Message Protocol", o, end - std::min(end, o));
    field(fmt("Type: %u (%s)", type, what.c_str()), o, 1);
    field(fmt("Code: %u", code), o + 1, 1);
    field(fmt("Checksum: 0x%04x", be16(o + 2)), o + 2, 2);
    if ((type == 0 || type == 8) && have(o, 8)) {
      const uint16_t id = be16(o + 4), seq = be16(o + 6);
      field(fmt("Identifier: 0x%04x (%u)", id, id), o + 4, 2);
      field(fmt("Sequence number: %u", seq), o + 6, 2);
      r_.info = fmt("%s  id=0x%04x, seq=%u", what.c_str(), id, seq);
      return;
    }
    r_.info = what;
  }

  void icmpv6(size_t o, size_t end) {
    push(Proto::Icmpv6);
    r_.l4 = Proto::Icmpv6;
    if (!have(o, 4)) return truncated(o);
    const uint8_t type = u8(o), code = u8(o + 1);
    std::string what;
    switch (type) {
      case 1: what = "Destination Unreachable"; r_.icmp_error = true; break;
      case 2: what = "Packet Too Big"; r_.icmp_error = true; break;
      case 3: what = "Time Exceeded"; r_.icmp_error = true; break;
      case 4: what = "Parameter Problem"; r_.icmp_error = true; break;
      case 128: what = "Echo (ping) request"; break;
      case 129: what = "Echo (ping) reply"; break;
      case 130: what = "Multicast Listener Query"; break;
      case 131: what = "Multicast Listener Report"; break;
      case 133: what = "Router Solicitation"; break;
      case 134: what = "Router Advertisement"; break;
      case 135: what = "Neighbor Solicitation"; break;
      case 136: what = "Neighbor Advertisement"; break;
      case 137: what = "Redirect"; break;
      case 143: what = "Multicast Listener Report Message v2"; break;
      default: what = fmt("Type %u", type);
    }
    layer("Internet Control Message Protocol v6", o, end - std::min(end, o));
    field(fmt("Type: %s (%u)", what.c_str(), type), o, 1);
    field(fmt("Code: %u", code), o + 1, 1);
    field(fmt("Checksum: 0x%04x", be16(o + 2)), o + 2, 2);
    if ((type == 135 || type == 136) && have(o, 24)) {
      const std::string target = ipv6_str(d_ + o + 8);
      field("Target Address: " + target, o + 8, 16);
      what += " for " + target;
    }
    if ((type == 128 || type == 129) && have(o, 8)) what += fmt(" id=0x%04x, seq=%u", be16(o + 4), be16(o + 6));
    r_.info = what;
  }

  void igmp(size_t o, size_t end) {
    push(Proto::Igmp);
    if (!have(o, 8)) return truncated(o);
    const uint8_t type = u8(o);
    std::string what = type == 0x11   ? "Membership Query"
                       : type == 0x16 ? "Membership Report v2"
                       : type == 0x17 ? "Leave Group"
                       : type == 0x22 ? "Membership Report v3"
                                      : fmt("Type 0x%02x", type);
    layer("Internet Group Management Protocol", o, end - std::min(end, o));
    field(fmt("Type: %s (0x%02x)", what.c_str(), type), o, 1);
    if (type != 0x22) {
      field("Group address: " + ipv4_str(d_ + o + 4), o + 4, 4);
      what += " / Join group " + ipv4_str(d_ + o + 4);
    }
    r_.info = what;
  }

  // ---------- TCP / UDP ----------

  void tcp(size_t o, size_t end) {
    push(Proto::Tcp);
    r_.l4 = Proto::Tcp;
    if (!have(o, 20)) {
      r_.info = "TCP (truncated)";
      return truncated(o);
    }
    const uint16_t sp = be16(o), dp = be16(o + 2);
    const uint32_t seq = be32(o + 4), ack = be32(o + 8);
    const uint8_t hl = (u8(o + 12) >> 4) * 4;
    const uint16_t flags = be16(o + 12) & 0x01ff;
    const uint16_t win = be16(o + 14);
    r_.sport = sp;
    r_.dport = dp;
    r_.tcp_seq = seq;
    num("tcp.srcport", sp, o, 2);
    num("tcp.dstport", dp, o + 2, 2);
    num("tcp.port", sp, o, 2);
    num("tcp.port", dp, o + 2, 2);
    num("tcp.seq_raw", seq, o + 4, 4);
    num("tcp.ack_raw", ack, o + 8, 4);
    num("tcp.window_size_value", win, o + 14, 2);
    num("tcp.flags", flags, o + 12, 2);
    num("tcp.flags.syn", (flags & 0x02) ? 1 : 0, o + 13, 1);
    num("tcp.flags.ack", (flags & 0x10) ? 1 : 0, o + 13, 1);
    num("tcp.flags.fin", (flags & 0x01) ? 1 : 0, o + 13, 1);
    num("tcp.flags.reset", (flags & 0x04) ? 1 : 0, o + 13, 1);
    num("tcp.flags.push", (flags & 0x08) ? 1 : 0, o + 13, 1);
    r_.tcp_syn = flags & 0x02;
    r_.tcp_fin = flags & 0x01;
    r_.tcp_rst = flags & 0x04;
    std::string fl;
    static const char* const kF[] = {"FIN", "SYN", "RST", "PSH", "ACK", "URG", "ECE", "CWR", "AE"};
    for (int i = 8; i >= 0; --i)
      if (flags & (1 << i)) fl += (fl.empty() ? "" : ", ") + std::string(kF[i]);
    const size_t payload = hl >= 20 && end > o + hl ? end - (o + hl) : 0;
    layer(fmt("Transmission Control Protocol, Src Port: %u, Dst Port: %u, Seq: %u, Len: %zu", sp, dp, seq, payload), o,
          hl);
    field(fmt("Source port: %u", sp), o, 2);
    field(fmt("Destination port: %u", dp), o + 2, 2);
    field(fmt("Sequence number: %u", seq), o + 4, 4);
    field(fmt("Acknowledgment number: %u", ack), o + 8, 4);
    field(fmt("Header length: %u bytes", hl), o + 12, 1);
    field(fmt("Flags: 0x%03x (%s)", flags, fl.c_str()), o + 12, 2);
    field(fmt("Window: %u", win), o + 14, 2);
    field(fmt("Checksum: 0x%04x", be16(o + 16)), o + 16, 2);
    if (hl < 20) {
      r_.bad = true;
      field("[Bad header length]", o + 12, 1);
      r_.info = fmt("%u > %u [%s] Bogus TCP header length", sp, dp, fl.c_str());
      return;
    }
    std::string opts;
    for (size_t p = o + 20; p < o + hl && have(p, 1);) {
      const uint8_t k = u8(p);
      if (k == 0) break;
      if (k == 1) {
        ++p;
        continue;
      }
      const uint8_t l = u8(p + 1);
      if (l < 2 || !have(p, l)) break;
      if (k == 2 && l == 4) opts += fmt(" MSS=%u", be16(p + 2)), field(fmt("Option: Maximum segment size: %u", be16(p + 2)), p, l, 2);
      else if (k == 3 && l == 3) opts += fmt(" WS=%u", 1u << std::min<unsigned>(u8(p + 2), 14u)), field(fmt("Option: Window scale: %u", u8(p + 2)), p, l, 2);
      else if (k == 4) opts += " SACK_PERM", field("Option: SACK permitted", p, l, 2);
      else if (k == 8 && l == 10) opts += fmt(" TSval=%u TSecr=%u", be32(p + 2), be32(p + 6)), field(fmt("Option: Timestamps: TSval %u, TSecr %u", be32(p + 2), be32(p + 6)), p, l, 2);
      else if (k == 5) field("Option: SACK", p, l, 2);
      else field(fmt("Option: kind %u, %u bytes", k, l), p, l, 2);
      p += l;
    }
    r_.info = fmt("%u \xE2\x86\x92 %u [%s] Seq=%u", sp, dp, fl.c_str(), seq);
    if (flags & 0x10) r_.info += fmt(" Ack=%u", ack);
    r_.info += fmt(" Win=%u Len=%zu", win, payload);
    if (r_.tcp_syn) r_.info += opts;
    num("tcp.len", static_cast<int64_t>(payload));
    if (payload == 0) return;
    r_.payload_off = static_cast<uint32_t>(o + hl);
    r_.payload_len = static_cast<uint32_t>(payload);
    bytes("tcp.payload", o + hl, payload);
    app_tcp(o + hl, payload, sp, dp);
  }

  void udp(size_t o, size_t end) {
    push(Proto::Udp);
    r_.l4 = Proto::Udp;
    if (!have(o, 8)) {
      r_.info = "UDP (truncated)";
      return truncated(o);
    }
    const uint16_t sp = be16(o), dp = be16(o + 2), ulen = be16(o + 4);
    r_.sport = sp;
    r_.dport = dp;
    num("udp.srcport", sp, o, 2);
    num("udp.dstport", dp, o + 2, 2);
    num("udp.port", sp, o, 2);
    num("udp.port", dp, o + 2, 2);
    num("udp.length", ulen, o + 4, 2);
    layer(fmt("User Datagram Protocol, Src Port: %u, Dst Port: %u", sp, dp), o, 8);
    field(fmt("Source port: %u", sp), o, 2);
    field(fmt("Destination port: %u", dp), o + 2, 2);
    field(fmt("Length: %u", ulen), o + 4, 2);
    field(fmt("Checksum: 0x%04x", be16(o + 6)), o + 6, 2);
    size_t pl = ulen >= 8 ? ulen - 8u : 0;
    if (end > o + 8) pl = std::min(pl ? pl : end - (o + 8), end - (o + 8));
    else pl = 0;
    r_.info = fmt("%u \xE2\x86\x92 %u Len=%zu", sp, dp, pl);
    if (pl == 0) return;
    r_.payload_off = static_cast<uint32_t>(o + 8);
    r_.payload_len = static_cast<uint32_t>(clamp_len(o + 8, pl));
    bytes("udp.payload", o + 8, pl);
    app_udp(o + 8, pl, sp, dp);
  }

  static bool either(uint16_t a, uint16_t b, uint16_t p) { return a == p || b == p; }

  void app_udp(size_t o, size_t n, uint16_t sp, uint16_t dp) {
    if (either(sp, dp, 53)) return dns(o, n, Proto::Dns, false);
    if (either(sp, dp, 5353)) return dns(o, n, Proto::Mdns, false);
    if (either(sp, dp, 5355)) return dns(o, n, Proto::Llmnr, false);
    if (either(sp, dp, 67) || either(sp, dp, 68)) return dhcp(o, n);
    if (either(sp, dp, 546) || either(sp, dp, 547)) return dhcpv6(o, n);
    if (either(sp, dp, 123)) return ntp(o, n);
    if (either(sp, dp, 1900)) return text_proto(o, n, Proto::Ssdp, "Simple Service Discovery Protocol");
    if (either(sp, dp, 137)) return nbns(o, n);
    if (either(sp, dp, 161) || either(sp, dp, 162)) return simple(o, n, Proto::Snmp, "Simple Network Management Protocol");
    if (either(sp, dp, 514)) return syslog(o, n);
    if (either(sp, dp, 443) && have(o, 1)) return quic(o, n);
    if (either(sp, dp, 34964)) return pn_cm(o, n);
    data(o, n);
  }

  void app_tcp(size_t o, size_t n, uint16_t sp, uint16_t dp) {
    if (!have(o, 1)) return;
    const uint8_t c0 = u8(o);
    if (c0 >= 0x14 && c0 <= 0x17 && u8(o + 1) == 0x03 && u8(o + 2) <= 0x04) return tls(o, n);
    if (looks_http(o, n)) return text_proto(o, n, Proto::Http, "Hypertext Transfer Protocol");
    if (either(sp, dp, 22) && have(o, 4) && std::memcmp(d_ + o, "SSH-", 4) == 0) {
      push(Proto::Ssh);
      const std::string banner = line_at(o, n);
      layer("SSH Protocol", o, n);
      field("Protocol: " + banner, o, banner.size());
      r_.info = "Server: " + banner;
      if (dp == 22) r_.info = "Client: " + banner;
      return;
    }
    if (either(sp, dp, 22)) {
      push(Proto::Ssh);
      layer(fmt("SSH Protocol, encrypted packet (len=%zu)", n), o, n);
      r_.info = fmt("%s: Encrypted packet (len=%zu)", dp == 22 ? "Client" : "Server", n);
      return;
    }
    if (either(sp, dp, 53) && n > 2) return dns(o + 2, n - 2, Proto::Dns, true);
    if (either(sp, dp, 502)) return modbus(o, n, dp == 502);
    if (either(sp, dp, 4840) || looks_opcua(o, n)) return opcua(o, n);
    data(o, n);
  }

  std::string line_at(size_t o, size_t n) const {
    size_t e = o;
    const size_t lim = std::min(cap_, o + n);
    while (e < lim && d_[e] != '\r' && d_[e] != '\n') ++e;
    return printable(d_ + o, e - o, 160);
  }

  bool looks_http(size_t o, size_t n) const {
    static const char* const kStarts[] = {"GET ", "POST ", "PUT ", "HEAD ", "DELETE ", "OPTIONS ", "PATCH ",
                                          "CONNECT ", "HTTP/1.", "NOTIFY ", "M-SEARCH ", "SUBSCRIBE "};
    for (const char* s : kStarts) {
      const size_t l = std::strlen(s);
      if (n >= l && have(o, l) && std::memcmp(d_ + o, s, l) == 0) return true;
    }
    return false;
  }

  void text_proto(size_t o, size_t n, Proto p, const char* name) {
    push(p);
    layer(name, o, n);
    const size_t lim = std::min(cap_, o + n);
    size_t s = o;
    for (int lines = 0; s < lim && lines < 24; ++lines) {
      size_t e = s;
      while (e < lim && d_[e] != '\n') ++e;
      size_t te = e;
      if (te > s && d_[te - 1] == '\r') --te;
      if (te == s) {
        if (e + 1 < lim) field(fmt("[Body: %zu bytes]", lim - (e + 1)), e + 1, lim - (e + 1));
        break;
      }
      field(printable(d_ + s, te - s, 100), s, e + 1 - s);
      if (v_ && p == Proto::Http) http_values(s, te, lines == 0);
      s = e + 1;
    }
    r_.info = line_at(o, n);
  }

  // Display filter values for one HTTP header line.
  void http_values(size_t s, size_t e, bool first) {
    const std::string line(reinterpret_cast<const char*>(d_ + s), e - s);
    if (first) {
      if (line.rfind("HTTP/", 0) == 0) {
        num("http.response", 1);
        const size_t sp = line.find(' ');
        if (sp != std::string::npos) num("http.response.code", std::atoi(line.c_str() + sp + 1), s + sp + 1, 3);
      } else {
        num("http.request", 1);
        const size_t a = line.find(' '), b = a == std::string::npos ? a : line.find(' ', a + 1);
        str("http.request.method", line.substr(0, a), s, a == std::string::npos ? e - s : a);
        if (b != std::string::npos) str("http.request.uri", line.substr(a + 1, b - a - 1), s + a + 1, b - a - 1);
      }
      return;
    }
    const size_t colon = line.find(':');
    if (colon == std::string::npos) return;
    std::string key = line.substr(0, colon);
    for (auto& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    size_t vs = colon + 1;
    while (vs < line.size() && line[vs] == ' ') ++vs;
    const std::string val = line.substr(vs);
    if (key == "host") str("http.host", val, s + vs, val.size());
    else if (key == "user-agent") str("http.user_agent", val, s + vs, val.size());
    else if (key == "content-type") str("http.content_type", val, s + vs, val.size());
    else if (key == "server") str("http.server", val, s + vs, val.size());
    else if (key == "location") str("http.location", val, s + vs, val.size());
    else if (key == "cookie") str("http.cookie", val, s + vs, val.size());
  }

  void simple(size_t o, size_t n, Proto p, const char* name) {
    push(p);
    layer(name, o, n);
    r_.info = name;
  }

  void syslog(size_t o, size_t n) {
    push(Proto::Syslog);
    layer("Syslog message", o, n);
    const std::string line = line_at(o, n);
    field("Message: " + line, o, n);
    r_.info = line;
  }

  // ---------- DNS ----------

  // Reads a (possibly compressed) DNS name. Returns the offset after it at its first place.
  size_t dns_name(size_t msg, size_t p, std::string& out) const {
    out.clear();
    size_t after = 0;
    for (int jumps = 0, labels = 0; have(p, 1) && labels < 64; ++labels) {
      const uint8_t l = u8(p);
      if (l == 0) {
        if (!after) after = p + 1;
        break;
      }
      if ((l & 0xC0) == 0xC0) {
        if (!have(p, 2) || ++jumps > 16) break;
        if (!after) after = p + 2;
        p = msg + ((l & 0x3f) << 8 | u8(p + 1));
        continue;
      }
      if (!have(p + 1, l)) break;
      if (!out.empty()) out += '.';
      out += printable(d_ + p + 1, l, 64);
      p += 1 + l;
    }
    if (out.empty()) out = "<Root>";
    return after ? after : cap_;
  }

  void dns(size_t o, size_t n, Proto p, bool tcp) {
    push(p);
    (void)tcp;
    const char* title = p == Proto::Mdns ? "Multicast Domain Name System" : p == Proto::Llmnr ? "Link-local Multicast Name Resolution" : "Domain Name System";
    if (!have(o, 12)) {
      layer(std::string(title) + " (truncated)", o, n);
      r_.info = "Malformed DNS";
      return;
    }
    const uint16_t id = be16(o), flags = be16(o + 2), qd = be16(o + 4), an = be16(o + 6), ns = be16(o + 8), ar = be16(o + 10);
    const bool resp = flags & 0x8000;
    const uint8_t rcode = flags & 0xf;
    num("dns.id", id, o, 2);
    num("dns.flags.response", resp ? 1 : 0, o + 2, 1);
    num("dns.flags.rcode", rcode, o + 3, 1);
    layer(std::string(title) + (resp ? " (response)" : " (query)"), o, n);
    field(fmt("Transaction ID: 0x%04x", id), o, 2);
    field(fmt("Flags: 0x%04x %s%s", flags, resp ? "Standard query response" : "Standard query",
              rcode ? fmt(", error %u", rcode).c_str() : ""),
          o + 2, 2);
    field(fmt("Questions: %u, Answers: %u, Authority: %u, Additional: %u", qd, an, ns, ar), o + 4, 8);
    std::string info = fmt("%s 0x%04x", resp ? "Standard query response" : "Standard query", id);
    if (rcode == 3) info += " No such name";
    else if (rcode == 2) info += " Server failure";
    else if (rcode == 5) info += " Refused";
    size_t q = o + 12;
    std::string name;
    for (int i = 0; i < qd && i < 8 && have(q, 1); ++i) {
      const size_t s = q;
      q = dns_name(o, q, name);
      if (!have(q, 4)) break;
      const uint16_t t = be16(q);
      const char* tn = dns_type_name(t);
      const std::string ts = tn ? tn : fmt("TYPE%u", t);
      field("Query: " + name + ": type " + ts, s, q + 4 - s);
      str("dns.qry.name", name, s, q - s);
      num("dns.qry.type", t, q, 2);
      info += " " + ts + " " + name;
      q += 4;
    }
    const int rr_total = an + ns + ar;
    for (int i = 0; i < rr_total && i < 24 && have(q, 1); ++i) {
      const size_t s = q;
      q = dns_name(o, q, name);
      if (!have(q, 10)) break;
      const uint16_t t = be16(q), rdlen = be16(q + 8);
      const uint32_t ttl = be32(q + 4);
      const size_t rd = q + 10;
      if (!have(rd, rdlen)) break;
      const char* tn = dns_type_name(t);
      std::string val;
      if (t == 1 && rdlen == 4) val = ipv4_str(d_ + rd);
      else if (t == 28 && rdlen == 16) val = ipv6_str(d_ + rd);
      else if (t == 5 || t == 12 || t == 2) dns_name(o, rd, val);
      else if (t == 15 && rdlen > 2) dns_name(o, rd + 2, val);
      else if (t == 16 && rdlen > 1) val = "\"" + printable(d_ + rd + 1, std::min<size_t>(u8(rd), rdlen - 1u), 60) + "\"";
      if (t == 41) {
        field(fmt("OPT pseudo-record: UDP payload size %u", be16(q + 2)), s, rd + rdlen - s);
      } else {
        const std::string sect = i < an ? "Answer" : i < an + ns ? "Authority" : "Additional";
        field(fmt("%s: %s: type %s, TTL %u%s%s", sect.c_str(), name.c_str(), tn ? tn : fmt("TYPE%u", t).c_str(), ttl,
                  val.empty() ? "" : ", ", val.c_str()),
              s, rd + rdlen - s);
        if (i < an && i < 4 && !val.empty()) info += std::string(" ") + (tn ? tn : "?") + " " + val;
      }
      q = rd + rdlen;
    }
    r_.info = info;
  }

  // ---------- DHCP ----------

  void dhcp(size_t o, size_t n) {
    push(Proto::Dhcp);
    if (!have(o, 240) || be32(o + 236) != 0x63825363) {
      layer("Bootstrap Protocol", o, n);
      r_.info = "BOOTP";
      return;
    }
    const uint32_t xid = be32(o + 4);
    layer("Dynamic Host Configuration Protocol", o, n);
    field(fmt("Message type: %s", u8(o) == 1 ? "Boot Request (1)" : "Boot Reply (2)"), o, 1);
    field(fmt("Transaction ID: 0x%08x", xid), o + 4, 4);
    field("Client IP address: " + ipv4_str(d_ + o + 12), o + 12, 4);
    field("Your (client) IP address: " + ipv4_str(d_ + o + 16), o + 16, 4);
    field("Client MAC address: " + mac_str(d_ + o + 28), o + 28, 6);
    static const char* const kTypes[] = {"?", "Discover", "Offer", "Request", "Decline", "ACK", "NAK", "Release", "Inform"};
    std::string type = "?", host;
    for (size_t p = o + 240; have(p, 1);) {
      const uint8_t k = u8(p);
      if (k == 255) break;
      if (k == 0) {
        ++p;
        continue;
      }
      if (!have(p, 2)) break;
      const uint8_t l = u8(p + 1);
      if (!have(p + 2, l)) break;
      const uint8_t* v = d_ + p + 2;
      if (k == 53 && l == 1) {
        type = v[0] < 9 ? kTypes[v[0]] : "?";
        field("Option: (53) DHCP Message Type (" + type + ")", p, l + 2u);
      } else if (k == 12) {
        host = printable(v, l, 64);
        field("Option: (12) Host Name: " + host, p, l + 2u);
      } else if (k == 50 && l == 4) {
        field("Option: (50) Requested IP Address: " + ipv4_str(v), p, l + 2u);
      } else if (k == 54 && l == 4) {
        field("Option: (54) DHCP Server Identifier: " + ipv4_str(v), p, l + 2u);
      } else if (k == 1 && l == 4) {
        field("Option: (1) Subnet Mask: " + ipv4_str(v), p, l + 2u);
      } else if (k == 3 && l >= 4) {
        field("Option: (3) Router: " + ipv4_str(v), p, l + 2u);
      } else if (k == 6 && l >= 4) {
        field("Option: (6) Domain Name Server: " + ipv4_str(v), p, l + 2u);
      } else if (k == 51 && l == 4) {
        field(fmt("Option: (51) IP Address Lease Time: %u s", be32(p + 2)), p, l + 2u);
      } else {
        field(fmt("Option: (%u) %u bytes", k, l), p, l + 2u);
      }
      p += 2 + l;
    }
    r_.info = fmt("DHCP %s - Transaction ID 0x%08x", type.c_str(), xid);
    if (!host.empty()) r_.info += " (" + host + ")";
  }

  void dhcpv6(size_t o, size_t n) {
    push(Proto::Dhcpv6);
    static const char* const kT[] = {"?", "Solicit", "Advertise", "Request", "Confirm", "Renew", "Rebind", "Reply",
                                     "Release", "Decline", "Reconfigure", "Information-request", "Relay-forw", "Relay-reply"};
    const uint8_t t = u8(o);
    layer("DHCPv6", o, n);
    field(fmt("Message type: %s (%u)", t < 14 ? kT[t] : "?", t), o, 1);
    r_.info = fmt("%s XID: 0x%06x", t < 14 ? kT[t] : "?", be32(o) & 0xffffff);
  }

  void ntp(size_t o, size_t n) {
    push(Proto::Ntp);
    layer("Network Time Protocol", o, n);
    const uint8_t b = u8(o);
    const int ver = (b >> 3) & 7, mode = b & 7;
    static const char* const kM[] = {"reserved", "symmetric active", "symmetric passive", "client", "server",
                                     "broadcast", "control", "private"};
    field(fmt("Version %d, Mode: %s, Stratum: %u", ver, kM[mode], u8(o + 1)), o, 2);
    r_.info = fmt("NTP Version %d, %s", ver, kM[mode]);
  }

  void nbns(size_t o, size_t n) {
    push(Proto::NetbiosNs);
    layer("NetBIOS Name Service", o, n);
    r_.info = (u8(o + 2) & 0x80) ? "Name query response" : "Name query";
    // The first question name is NetBIOS first-level encoded.
    if (have(o + 12, 33) && u8(o + 12) == 32) {
      std::string name;
      for (int i = 0; i < 15; ++i) {
        const char c = static_cast<char>(((u8(o + 13 + 2 * i) - 'A') << 4) | (u8(o + 14 + 2 * i) - 'A'));
        if (c > 32 && c < 127) name += c;
      }
      r_.info += " NB " + name;
      field("Name: " + name, o + 12, 34);
    }
  }

  // ---------- TLS / QUIC ----------

  void tls(size_t o, size_t n) {
    push(Proto::Tls);
    std::string info;
    const size_t lim = std::min(cap_, o + n);
    size_t p = o;
    bool first = true;
    for (int records = 0; records < 8 && p + 5 <= lim; ++records) {
      const uint8_t ct = u8(p);
      const uint16_t ver = be16(p + 1), rl = be16(p + 3);
      if (ct < 0x14 || ct > 0x17 || (ver >> 8) != 3) break;
      const char* vn = ver == 0x0301 ? "TLSv1.0" : ver == 0x0302 ? "TLSv1.1" : ver == 0x0303 ? "TLSv1.2" : "TLS";
      if (first) layer(fmt("Transport Layer Security (%s)", vn), o, n), first = false;
      const size_t rec_field = r_.fields.size();
      field(fmt("%s Record Layer", vn), p, 5u + rl);
      std::string what;
      if (ct == 0x14) what = "Change Cipher Spec";
      else if (ct == 0x15) what = "Alert";
      else if (ct == 0x17) what = "Application Data";
      else what = handshake(p + 5, rl);
      if (f_ && rec_field < r_.fields.size()) r_.fields[rec_field].text = fmt("%s Record Layer: %s, length %u", vn, what.c_str(), rl);
      if (!info.empty()) info += ", ";
      info += what;
      p += 5 + rl;
    }
    if (first) {
      layer("Transport Layer Security (continuation)", o, n);
      info = "Continuation Data";
    }
    r_.info = info;
  }

  std::string handshake(size_t p, size_t rl) {
    const uint8_t ht = u8(p);
    switch (ht) {
      case 1: {
        std::string sni = client_hello_sni(p, rl);
        field("Handshake Type: Client Hello (1)", p, 1, 2);
        if (!sni.empty()) field("Server Name Indication: " + sni, p, rl, 2);
        if (!sni.empty()) str("tls.handshake.extensions_server_name", sni, p, rl);
        return sni.empty() ? "Client Hello" : "Client Hello (SNI=" + sni + ")";
      }
      case 2: return "Server Hello";
      case 4: return "New Session Ticket";
      case 8: return "Encrypted Extensions";
      case 11: return "Certificate";
      case 12: return "Server Key Exchange";
      case 13: return "Certificate Request";
      case 14: return "Server Hello Done";
      case 15: return "Certificate Verify";
      case 16: return "Client Key Exchange";
      case 20: return "Finished";
      default: return "Encrypted Handshake Message";
    }
  }

  std::string client_hello_sni(size_t p, size_t rl) const {
    const size_t end = std::min(cap_, p + rl);
    size_t q = p + 4 + 2 + 32;  // type, length, version, random
    if (q >= end) return {};
    q += 1 + u8(q);  // session id
    if (q + 2 > end) return {};
    q += 2 + be16(q);  // cipher suites
    if (q + 1 > end) return {};
    q += 1 + u8(q);  // compression
    if (q + 2 > end) return {};
    const size_t ext_end = std::min(end, q + 2 + be16(q));
    q += 2;
    while (q + 4 <= ext_end) {
      const uint16_t et = be16(q), el = be16(q + 2);
      if (et == 0 && q + 4 + el <= ext_end && el >= 5) {
        const uint16_t nl = be16(q + 7);
        if (q + 9 + nl <= ext_end) return printable(d_ + q + 9, nl, 100);
      }
      q += 4 + el;
    }
    return {};
  }

  void quic(size_t o, size_t n) {
    push(Proto::Quic);
    const uint8_t b = u8(o);
    if (b & 0x80) {
      static const char* const kT[] = {"Initial", "0-RTT", "Handshake", "Retry"};
      const uint32_t ver = be32(o + 1);
      layer("QUIC IETF", o, n);
      field(fmt("Long header, packet type: %s, version 0x%08x", kT[(b >> 4) & 3], ver), o, 5);
      r_.info = fmt("%s, version 0x%08x", ver == 0 ? "Version Negotiation" : kT[(b >> 4) & 3], ver);
    } else {
      layer("QUIC IETF", o, n);
      field("Short header (protected payload)", o, 1);
      r_.info = "Protected Payload";
    }
  }

#include "cap/dissect_industrial.inc"

  const uint8_t* d_;
  size_t cap_;
  size_t len_;
  Dissection& r_;
  bool f_;
  bool v_;
};

}  // namespace

const char* proto_filter_name(Proto p) {
  const size_t i = static_cast<size_t>(p);
  return i < static_cast<size_t>(Proto::Count) ? kFilterNames[i] : "";
}

const char* proto_name(Proto p) {
  const auto i = static_cast<size_t>(p);
  return i < static_cast<size_t>(Proto::Count) ? kNames[i] : "?";
}

std::string mac_str(const uint8_t* p) {
  char b[18];
  snprintf(b, sizeof b, "%02x:%02x:%02x:%02x:%02x:%02x", p[0], p[1], p[2], p[3], p[4], p[5]);
  return b;
}

std::string ipv4_str(const uint8_t* p) {
  char b[16];
  snprintf(b, sizeof b, "%u.%u.%u.%u", p[0], p[1], p[2], p[3]);
  return b;
}

std::string ipv6_str(const uint8_t* p) {
  uint16_t w[8];
  for (int i = 0; i < 8; ++i) w[i] = static_cast<uint16_t>(p[2 * i] << 8 | p[2 * i + 1]);
  // Longest run of two or more zero words becomes "::".
  int best = -1, best_len = 0;
  for (int i = 0; i < 8;) {
    if (w[i] != 0) {
      ++i;
      continue;
    }
    int j = i;
    while (j < 8 && w[j] == 0) ++j;
    if (j - i > best_len && j - i >= 2) best = i, best_len = j - i;
    i = j;
  }
  std::string s;
  char b[8];
  for (int i = 0; i < 8; ++i) {
    if (i == best) {
      s += "::";
      i += best_len - 1;
      continue;
    }
    if (!s.empty() && s.back() != ':') s += ':';
    snprintf(b, sizeof b, "%x", w[i]);
    s += b;
  }
  return s;
}

Dissection dissect(const uint8_t* data, size_t caplen, size_t len, int linktype, bool with_fields, bool with_values) {
  Dissection r;
  if (len < caplen) len = caplen;
  Decoder(data, caplen, len, r, with_fields, with_values).run(linktype);
  return r;
}

Coloring coloring(const Dissection& d) {
  // Wireshark's default colorfilters, highest priority first.
  if (d.bad) return {0x12272E, 0xF78787, "Bad TCP"};
  // Not in Wireshark's defaults: industrial problems stand out the same way.
  if (d.pn_problem) return {0x12272E, 0xFFC36B, "PROFINET problem"};
  if (d.opcua_bad) return {0x12272E, 0xFFC36B, "OPC UA error"};
  if (d.top == Proto::Stp) return {0xFFF3D6, 0x12272E, "Spanning Tree"};
  if (d.icmp_error) return {0x12272E, 0xB7F774, "ICMP errors"};
  if (d.top == Proto::Arp) return {0xFAF0D7, 0x12272E, "ARP"};
  if (d.l4 == Proto::Icmp || d.l4 == Proto::Icmpv6 || d.top == Proto::Igmp) return {0xFCE0FF, 0x12272E, "ICMP"};
  if (d.tcp_rst) return {0xA40000, 0xFFFC9C, "TCP RST"};
  if (d.top == Proto::Http || d.top == Proto::Ssdp) return {0xE4FFC7, 0x12272E, "HTTP"};
  if (d.routing || d.top == Proto::Lldp) return {0xFFF3D6, 0x12272E, "Routing"};
  if (d.tcp_syn || d.tcp_fin) return {0xA0A0A0, 0x12272E, "TCP SYN/FIN"};
  if (d.l4 == Proto::Tcp) return {0xE7E6FF, 0x12272E, "TCP"};
  if (d.l4 == Proto::Udp) return {0xDAEEFF, 0x12272E, "UDP"};
  if (d.broadcast) return {0xFFFFFF, 0xBABDB6, "Broadcast"};
  return {0xFFFFFF, 0x12272E, "Other"};
}

}  // namespace zeroshark::cap
