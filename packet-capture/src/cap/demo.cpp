#include "cap/demo.h"

#include <cstring>
#include <functional>
#include <string>

namespace packetzero::cap::demo {

namespace {

using Bytes = std::vector<uint8_t>;

struct Host {
  uint8_t mac[6];
  uint8_t ip[4];
};

const Host kMe{{0x2c, 0xcf, 0x67, 0x12, 0x34, 0x56}, {192, 168, 1, 42}};
const Host kRouter{{0xa4, 0x2b, 0xb0, 0xe1, 0x07, 0x9c}, {192, 168, 1, 1}};
const Host kNas{{0x00, 0x11, 0x32, 0x8a, 0x5d, 0x10}, {192, 168, 1, 20}};
const Host kPhone{{0x6e, 0x3a, 0x91, 0x0c, 0x44, 0xd2}, {192, 168, 1, 77}};
const uint8_t kBcast[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
const uint8_t kGithub[4] = {140, 82, 121, 6};
const uint8_t kCloudflare[4] = {1, 1, 1, 1};
const uint8_t kNtp[4] = {162, 159, 200, 1};
const uint8_t kGoogle[4] = {142, 250, 74, 110};
const uint8_t kTelnet[4] = {192, 168, 1, 30};

void put16(Bytes& b, uint16_t v) {
  b.push_back(static_cast<uint8_t>(v >> 8));
  b.push_back(static_cast<uint8_t>(v));
}
void put32(Bytes& b, uint32_t v) {
  put16(b, static_cast<uint16_t>(v >> 16));
  put16(b, static_cast<uint16_t>(v));
}
void put(Bytes& b, const uint8_t* p, size_t n) { b.insert(b.end(), p, p + n); }
void put(Bytes& b, const std::string& s) { b.insert(b.end(), s.begin(), s.end()); }

uint16_t csum(const uint8_t* p, size_t n, uint32_t sum = 0) {
  for (size_t i = 0; i + 1 < n; i += 2) sum += static_cast<uint32_t>(p[i] << 8 | p[i + 1]);
  if (n & 1) sum += static_cast<uint32_t>(p[n - 1] << 8);
  while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
  return static_cast<uint16_t>(~sum);
}

Bytes eth(const uint8_t* dst, const uint8_t* src, uint16_t type, const Bytes& payload) {
  Bytes b;
  put(b, dst, 6);
  put(b, src, 6);
  put16(b, type);
  put(b, payload.data(), payload.size());
  while (b.size() < 60) b.push_back(0);  // minimum frame size
  return b;
}

uint16_t g_ip_id = 0x1c46;

Bytes ipv4(const uint8_t* src, const uint8_t* dst, uint8_t proto, const Bytes& payload, uint8_t ttl = 64) {
  Bytes b;
  b.push_back(0x45);
  b.push_back(0);
  put16(b, static_cast<uint16_t>(20 + payload.size()));
  put16(b, g_ip_id++);
  put16(b, 0x4000);
  b.push_back(ttl);
  b.push_back(proto);
  put16(b, 0);
  put(b, src, 4);
  put(b, dst, 4);
  const uint16_t c = csum(b.data(), 20);
  b[10] = static_cast<uint8_t>(c >> 8);
  b[11] = static_cast<uint8_t>(c);
  put(b, payload.data(), payload.size());
  return b;
}

Bytes udp(uint16_t sp, uint16_t dp, const Bytes& payload) {
  Bytes b;
  put16(b, sp);
  put16(b, dp);
  put16(b, static_cast<uint16_t>(8 + payload.size()));
  put16(b, 0);
  put(b, payload.data(), payload.size());
  return b;
}

enum : uint8_t { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };

Bytes tcp(uint16_t sp, uint16_t dp, uint32_t seq, uint32_t ack, uint8_t flags, const Bytes& payload, uint16_t win = 64240) {
  Bytes b;
  put16(b, sp);
  put16(b, dp);
  put32(b, seq);
  put32(b, ack);
  const bool syn = flags & SYN;
  b.push_back(syn ? 0x80 : 0x50);  // 32 or 20 byte header
  b.push_back(flags);
  put16(b, win);
  put16(b, 0);
  put16(b, 0);
  if (syn) {
    const uint8_t opts[] = {2, 4, 0x05, 0xb4, 4, 2, 8, 10, 0, 0x2f, 0x1e, 0x55, 0, 0, 0, 0, 1, 3, 3, 7};
    put(b, opts, sizeof opts);
  }
  put(b, payload.data(), payload.size());
  return b;
}

Bytes dns_name(const std::string& name) {
  Bytes b;
  size_t s = 0;
  while (s <= name.size()) {
    size_t e = name.find('.', s);
    if (e == std::string::npos) e = name.size();
    b.push_back(static_cast<uint8_t>(e - s));
    put(b, name.substr(s, e - s));
    s = e + 1;
  }
  b.push_back(0);
  return b;
}

Bytes dns_query(uint16_t id, const std::string& name, uint16_t type, bool mdns = false) {
  Bytes b;
  put16(b, id);
  put16(b, mdns ? 0x0000 : 0x0100);
  put16(b, 1);
  put16(b, 0);
  put16(b, 0);
  put16(b, 0);
  Bytes n = dns_name(name);
  put(b, n.data(), n.size());
  put16(b, type);
  put16(b, 1);
  return b;
}

Bytes dns_answer(uint16_t id, const std::string& name, uint16_t type, const std::string& cname,
                 const std::vector<std::vector<uint8_t>>& addrs) {
  Bytes b;
  put16(b, id);
  put16(b, 0x8180);
  put16(b, 1);
  put16(b, static_cast<uint16_t>(addrs.size() + (cname.empty() ? 0 : 1)));
  put16(b, 0);
  put16(b, 0);
  Bytes n = dns_name(name);
  put(b, n.data(), n.size());
  put16(b, type);
  put16(b, 1);
  if (!cname.empty()) {
    put16(b, 0xc00c);
    put16(b, 5);
    put16(b, 1);
    put32(b, 60);
    Bytes c = dns_name(cname);
    put16(b, static_cast<uint16_t>(c.size()));
    put(b, c.data(), c.size());
  }
  for (const auto& a : addrs) {
    put16(b, 0xc00c);
    put16(b, type);
    put16(b, 1);
    put32(b, 300);
    put16(b, static_cast<uint16_t>(a.size()));
    put(b, a.data(), a.size());
  }
  return b;
}

Bytes tls_client_hello(const std::string& sni) {
  Bytes ext;
  // server_name
  put16(ext, 0);
  put16(ext, static_cast<uint16_t>(sni.size() + 5));
  put16(ext, static_cast<uint16_t>(sni.size() + 3));
  ext.push_back(0);
  put16(ext, static_cast<uint16_t>(sni.size()));
  put(ext, sni);
  // supported_versions: TLS 1.3, 1.2
  const uint8_t sv[] = {0x00, 0x2b, 0x00, 0x05, 0x04, 0x03, 0x04, 0x03, 0x03};
  put(ext, sv, sizeof sv);
  Bytes body;
  put16(body, 0x0303);
  for (int i = 0; i < 32; ++i) body.push_back(static_cast<uint8_t>(i * 37 + 11));
  body.push_back(32);
  for (int i = 0; i < 32; ++i) body.push_back(static_cast<uint8_t>(i * 13 + 5));
  const uint8_t suites[] = {0x00, 0x06, 0x13, 0x01, 0x13, 0x02, 0x13, 0x03};
  put(body, suites, sizeof suites);
  body.push_back(1);
  body.push_back(0);
  put16(body, static_cast<uint16_t>(ext.size()));
  put(body, ext.data(), ext.size());
  Bytes hs;
  hs.push_back(1);
  hs.push_back(0);
  put16(hs, static_cast<uint16_t>(body.size()));
  put(hs, body.data(), body.size());
  Bytes rec;
  rec.push_back(0x16);
  put16(rec, 0x0301);
  put16(rec, static_cast<uint16_t>(hs.size()));
  put(rec, hs.data(), hs.size());
  return rec;
}

Bytes tls_record(uint8_t type, uint8_t hs_type, size_t len) {
  Bytes rec;
  rec.push_back(type);
  put16(rec, 0x0303);
  put16(rec, static_cast<uint16_t>(len));
  if (type == 0x16) {
    rec.push_back(hs_type);
    rec.push_back(0);
    put16(rec, static_cast<uint16_t>(len - 4));
    len -= 4;
  }
  for (size_t i = 0; i < len; ++i) rec.push_back(static_cast<uint8_t>((i * 151 + 7) & 0xff));
  return rec;
}

Bytes arp(uint16_t op, const Host& s, const uint8_t* tmac, const uint8_t* tip) {
  Bytes b;
  put16(b, 1);
  put16(b, 0x0800);
  b.push_back(6);
  b.push_back(4);
  put16(b, op);
  put(b, s.mac, 6);
  put(b, s.ip, 4);
  put(b, tmac, 6);
  put(b, tip, 4);
  return b;
}

Bytes dhcp(uint8_t op, uint8_t type, uint32_t xid, const uint8_t* yiaddr, const uint8_t* mac) {
  Bytes b;
  b.push_back(op);
  b.push_back(1);
  b.push_back(6);
  b.push_back(0);
  put32(b, xid);
  put16(b, 0);
  put16(b, 0x8000);
  const uint8_t zero[4] = {0, 0, 0, 0};
  put(b, zero, 4);
  put(b, yiaddr ? yiaddr : zero, 4);
  put(b, zero, 4);
  put(b, zero, 4);
  put(b, mac, 6);
  b.resize(b.size() + 10 + 64 + 128, 0);
  put32(b, 0x63825363);
  b.push_back(53);
  b.push_back(1);
  b.push_back(type);
  if (op == 1) {
    b.push_back(12);
    const std::string host = "cardputer-zero";
    b.push_back(static_cast<uint8_t>(host.size()));
    put(b, host);
    b.push_back(50);
    b.push_back(4);
    put(b, kMe.ip, 4);
  } else {
    b.push_back(54);
    b.push_back(4);
    put(b, kRouter.ip, 4);
    b.push_back(51);
    b.push_back(4);
    put32(b, 86400);
    b.push_back(1);
    b.push_back(4);
    const uint8_t mask[4] = {255, 255, 255, 0};
    put(b, mask, 4);
    b.push_back(3);
    b.push_back(4);
    put(b, kRouter.ip, 4);
    b.push_back(6);
    b.push_back(4);
    put(b, kRouter.ip, 4);
  }
  b.push_back(255);
  return b;
}

Bytes icmp_echo(uint8_t type, uint16_t id, uint16_t seq) {
  Bytes b;
  b.push_back(type);
  b.push_back(0);
  put16(b, 0);
  put16(b, id);
  put16(b, seq);
  for (int i = 0; i < 48; ++i) b.push_back(static_cast<uint8_t>(0x10 + i));
  const uint16_t c = csum(b.data(), b.size());
  b[2] = static_cast<uint8_t>(c >> 8);
  b[3] = static_cast<uint8_t>(c);
  return b;
}

Bytes lldp() {
  Bytes b;
  const auto tlv = [&b](uint8_t t, const Bytes& v) {
    put16(b, static_cast<uint16_t>(t << 9 | v.size()));
    put(b, v.data(), v.size());
  };
  Bytes chassis{4, 0x74, 0xac, 0xb9, 0x31, 0x22, 0x01};
  tlv(1, chassis);
  Bytes port{5};
  put(port, std::string("Port 7"));
  tlv(2, port);
  tlv(3, Bytes{0, 120});
  Bytes name;
  put(name, std::string("switch-office"));
  tlv(5, name);
  tlv(0, Bytes{});
  return b;
}

Bytes ns6() {
  // IPv6 Neighbor Solicitation from fe80::2ecf:67ff:fe12:3456 for fe80::1
  const uint8_t src[16] = {0xfe, 0x80, 0, 0, 0, 0, 0, 0, 0x2e, 0xcf, 0x67, 0xff, 0xfe, 0x12, 0x34, 0x56};
  const uint8_t dst[16] = {0xff, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0xff, 0, 0, 1};
  const uint8_t target[16] = {0xfe, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
  Bytes icmp{135, 0, 0, 0, 0, 0, 0, 0};
  put(icmp, target, 16);
  Bytes opt{1, 1};
  put(opt, kMe.mac, 6);
  put(icmp, opt.data(), opt.size());
  Bytes b{0x60, 0, 0, 0};
  put16(b, static_cast<uint16_t>(icmp.size()));
  b.push_back(58);
  b.push_back(255);
  put(b, src, 16);
  put(b, dst, 16);
  put(b, icmp.data(), icmp.size());
  return b;
}

std::vector<uint8_t> v4(const uint8_t* p) { return {p[0], p[1], p[2], p[3]}; }

}  // namespace

Frame frame(uint64_t i) {
  constexpr int kSteps = 34;
  const uint64_t cycle = i / kSteps;
  const int step = static_cast<int>(i % kSteps);
  const uint16_t eport = static_cast<uint16_t>(50000 + (cycle * 7) % 9000);
  const uint16_t hport = static_cast<uint16_t>(41000 + (cycle * 5) % 9000);
  const uint16_t dns_id = static_cast<uint16_t>(0x2f10 + cycle * 3);
  const uint32_t cs = 0x5a3c1000u + static_cast<uint32_t>(cycle) * 7919u;  // client sequence
  const uint32_t ss = 0x9b2e4000u + static_cast<uint32_t>(cycle) * 104729u;
  const uint32_t ch_len = static_cast<uint32_t>(tls_client_hello("api.github.com").size());
  const uint8_t* M = kMe.mac;
  const uint8_t* R = kRouter.mac;
  Frame f;
  // Short gaps inside an exchange, longer between them.
  static const uint32_t kGaps[kSteps] = {180000, 900,   60000, 14000, 70000, 22000, 300,   900,   23000, 400,
                                         1800,   2000,  90000, 15000, 120000, 11000, 80000, 600,   700,   900,
                                         2100,   150000, 160000, 140000, 6000, 170000, 21000, 90000, 2000, 110000,
                                         130000, 70000, 900,   190000};
  f.gap_us = kGaps[step];
  switch (step) {
    case 0: {
      const uint8_t unknown[6] = {0, 0, 0, 0, 0, 0};
      f.data = eth(kBcast, M, 0x0806, arp(1, kMe, unknown, kRouter.ip));
      break;
    }
    case 1: f.data = eth(M, R, 0x0806, arp(2, kRouter, kMe.mac, kMe.ip)); break;
    case 2: f.data = eth(R, M, 0x0800, ipv4(kMe.ip, kRouter.ip, 17, udp(hport, 53, dns_query(dns_id, "api.github.com", 1)))); break;
    case 3:
      f.data = eth(M, R, 0x0800,
                   ipv4(kRouter.ip, kMe.ip, 17,
                        udp(53, hport, dns_answer(dns_id, "api.github.com", 1, "", {v4(kGithub)}))));
      break;
    case 4: f.data = eth(R, M, 0x0800, ipv4(kMe.ip, kGithub, 6, tcp(eport, 443, cs, 0, SYN, {}))); break;
    case 5: f.data = eth(M, R, 0x0800, ipv4(kGithub, kMe.ip, 6, tcp(443, eport, ss, cs + 1, SYN | ACK, {}, 65535), 54)); break;
    case 6: f.data = eth(R, M, 0x0800, ipv4(kMe.ip, kGithub, 6, tcp(eport, 443, cs + 1, ss + 1, ACK, {}))); break;
    case 7:
      f.data = eth(R, M, 0x0800,
                   ipv4(kMe.ip, kGithub, 6, tcp(eport, 443, cs + 1, ss + 1, PSH | ACK, tls_client_hello("api.github.com"))));
      break;
    case 8: f.data = eth(M, R, 0x0800, ipv4(kGithub, kMe.ip, 6, tcp(443, eport, ss + 1, cs + 1 + ch_len, ACK, {}, 501), 54)); break;
    case 9: {
      Bytes sh = tls_record(0x16, 2, 122);
      Bytes ccs = tls_record(0x14, 0, 1);
      Bytes app = tls_record(0x17, 0, 180);
      sh.insert(sh.end(), ccs.begin(), ccs.end());
      sh.insert(sh.end(), app.begin(), app.end());
      f.data = eth(M, R, 0x0800, ipv4(kGithub, kMe.ip, 6, tcp(443, eport, ss + 1, cs + 1 + ch_len, PSH | ACK, sh, 501), 54));
      break;
    }
    case 10:
      f.data = eth(R, M, 0x0800,
                   ipv4(kMe.ip, kGithub, 6, tcp(eport, 443, cs + 1 + ch_len, ss + 330, PSH | ACK, tls_record(0x17, 0, 220))));
      break;
    case 11:
      f.data = eth(M, R, 0x0800,
                   ipv4(kGithub, kMe.ip, 6, tcp(443, eport, ss + 330, cs + 226 + ch_len, PSH | ACK, tls_record(0x17, 0, 640), 501), 54));
      break;
    case 12: f.data = eth(R, M, 0x0800, ipv4(kMe.ip, kCloudflare, 1, icmp_echo(8, 0x0042, static_cast<uint16_t>(cycle + 1)))); break;
    case 13: f.data = eth(M, R, 0x0800, ipv4(kCloudflare, kMe.ip, 1, icmp_echo(0, 0x0042, static_cast<uint16_t>(cycle + 1)), 57)); break;
    case 14: {
      const uint8_t mdns_ip[4] = {224, 0, 0, 251};
      const uint8_t mdns_mac[6] = {0x01, 0x00, 0x5e, 0x00, 0x00, 0xfb};
      f.data = eth(mdns_mac, kPhone.mac, 0x0800,
                   ipv4(kPhone.ip, mdns_ip, 17, udp(5353, 5353, dns_query(0, "_googlecast._tcp.local", 12, true)), 255));
      break;
    }
    case 15: {
      const uint8_t ssdp_ip[4] = {239, 255, 255, 250};
      const uint8_t ssdp_mac[6] = {0x01, 0x00, 0x5e, 0x7f, 0xff, 0xfa};
      Bytes msg;
      put(msg, std::string("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\n"
                           "ST: urn:dial-multiscreen-org:service:dial:1\r\n\r\n"));
      f.data = eth(ssdp_mac, kPhone.mac, 0x0800, ipv4(kPhone.ip, ssdp_ip, 17, udp(54321, 1900, msg), 4));
      break;
    }
    case 16: f.data = eth(kNas.mac, M, 0x0800, ipv4(kMe.ip, kNas.ip, 6, tcp(hport, 8080, cs, 0, SYN, {}))); break;
    case 17: f.data = eth(M, kNas.mac, 0x0800, ipv4(kNas.ip, kMe.ip, 6, tcp(8080, hport, ss, cs + 1, SYN | ACK, {}, 65160))); break;
    case 18: f.data = eth(kNas.mac, M, 0x0800, ipv4(kMe.ip, kNas.ip, 6, tcp(hport, 8080, cs + 1, ss + 1, ACK, {}))); break;
    case 19: {
      Bytes req;
      put(req, std::string("GET /api/status HTTP/1.1\r\nHost: 192.168.1.20:8080\r\nUser-Agent: PacketZero-demo\r\n"
                           "Accept: application/json\r\n\r\n"));
      f.data = eth(kNas.mac, M, 0x0800, ipv4(kMe.ip, kNas.ip, 6, tcp(hport, 8080, cs + 1, ss + 1, PSH | ACK, req)));
      break;
    }
    case 20: {
      Bytes resp;
      put(resp, std::string("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 42\r\n\r\n"
                            "{\"uptime\":86400,\"disks\":\"ok\",\"temp\":41.5}"));
      f.data = eth(M, kNas.mac, 0x0800, ipv4(kNas.ip, kMe.ip, 6, tcp(8080, hport, ss + 1, cs + 103, PSH | ACK, resp, 509)));
      break;
    }
    case 21: {
      Bytes ntp(48, 0);
      ntp[0] = 0x23;  // v4 client
      f.data = eth(R, M, 0x0800, ipv4(kMe.ip, kNtp, 17, udp(hport, 123, ntp)));
      break;
    }
    case 22: {
      Bytes ntp(48, 0);
      ntp[0] = 0x24;  // v4 server
      ntp[1] = 3;
      f.data = eth(M, R, 0x0800, ipv4(kNtp, kMe.ip, 17, udp(123, hport, ntp), 56));
      break;
    }
    case 23: {
      Bytes q{0xc3, 0, 0, 0, 1, 8, 0x8a, 0x1f, 0x3c, 0x55, 0x02, 0x9e, 0x71, 0x04, 0};
      q.resize(1200, 0);
      f.data = eth(R, M, 0x0800, ipv4(kMe.ip, kGoogle, 17, udp(eport, 443, q)));
      break;
    }
    case 24: f.data = eth(R, M, 0x0800, ipv4(kMe.ip, kTelnet, 6, tcp(static_cast<uint16_t>(eport + 1), 23, cs, 0, SYN, {}))); break;
    case 25: f.data = eth(M, R, 0x0800, ipv4(kTelnet, kMe.ip, 6, tcp(23, static_cast<uint16_t>(eport + 1), 0, cs + 1, RST | ACK, {}, 0))); break;
    case 26: {
      const uint8_t mac6[6] = {0x33, 0x33, 0xff, 0x00, 0x00, 0x01};
      f.data = eth(mac6, M, 0x86DD, ns6());
      break;
    }
    case 27: {
      if (cycle % 2 == 0) {
        const uint8_t lldp_mac[6] = {0x01, 0x80, 0xc2, 0x00, 0x00, 0x0e};
        const uint8_t sw[6] = {0x74, 0xac, 0xb9, 0x31, 0x22, 0x07};
        f.data = eth(lldp_mac, sw, 0x88CC, lldp());
      } else {
        f.data = eth(R, M, 0x0800, ipv4(kMe.ip, kRouter.ip, 17, udp(hport, 53, dns_query(dns_id + 1, "github.com", 28))));
      }
      break;
    }
    case 28: {
      const uint8_t zero[4] = {0, 0, 0, 0};
      const uint8_t bc[4] = {255, 255, 255, 255};
      f.data = eth(kBcast, M, 0x0800, ipv4(zero, bc, 17, udp(68, 67, dhcp(1, 3, 0x3903f326u + static_cast<uint32_t>(cycle), nullptr, M))));
      break;
    }
    case 29: f.data = eth(M, R, 0x0800, ipv4(kRouter.ip, kMe.ip, 17, udp(67, 68, dhcp(2, 5, 0x3903f326u + static_cast<uint32_t>(cycle), kMe.ip, M)))); break;
    case 30: {
      // A DNS query for a local name (the next frame is an ICMP port unreachable from the NAS).
      f.data = eth(R, M, 0x0800, ipv4(kMe.ip, kRouter.ip, 17, udp(hport, 53, dns_query(dns_id + 2, "printer.lan", 1))));
      break;
    }
    case 31: {
      Bytes inner = ipv4(kMe.ip, kNas.ip, 17, udp(hport, 161, Bytes(12, 0)));
      inner.resize(28);
      Bytes icmp{3, 3, 0, 0, 0, 0, 0, 0};
      icmp.insert(icmp.end(), inner.begin(), inner.end());
      f.data = eth(M, kNas.mac, 0x0800, ipv4(kNas.ip, kMe.ip, 1, icmp));
      break;
    }
    case 32: f.data = eth(R, M, 0x0800, ipv4(kMe.ip, kGithub, 6, tcp(eport, 443, cs + 226 + ch_len, ss + 975, FIN | ACK, {}))); break;
    default: f.data = eth(M, R, 0x0800, ipv4(kGithub, kMe.ip, 6, tcp(443, eport, ss + 975, cs + 227 + ch_len, FIN | ACK, {}, 501), 54)); break;
  }
  return f;
}

}  // namespace packetzero::cap::demo
