#include <arpa/inet.h>
#include <linux/if_packet.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

#include "profinet/engines.h"
#include "profinet/runtime.h"

namespace fieldrack::profinet {

namespace {

// A raw socket for one exchange.
struct Port {
  int fd = -1;
  net::Interface i;
  ~Port() { if (fd >= 0) close(fd); }

  std::string open(const std::string& wanted) {
    const std::string name = net::resolve(wanted);
    if (name.empty() || !net::find(name, i)) return "This device has no Ethernet port";
    if (i.kind == net::Interface::Kind::Wifi) return "PROFINET needs the Ethernet port, not Wi-Fi";
    if (i.kind != net::Interface::Kind::Loopback && !i.carrier) return "No cable in " + name;
    fd = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, htons(kEtherType));
    if (fd < 0) return errno == EPERM ? "No permission for raw Ethernet" : std::string("Raw socket: ") + strerror(errno);
    sockaddr_ll a{};
    a.sll_family = AF_PACKET;
    a.sll_protocol = htons(kEtherType);
    a.sll_ifindex = i.index;
    if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) return name + ": " + strerror(errno);
    return "";
  }
  bool send(const Bytes& f) const { return ::send(fd, f.data(), f.size(), 0) == static_cast<ssize_t>(f.size()); }
  // Calls `take` with each DCP answer until the time is up or it returns true.
  template <typename F>
  bool listen(int ms, uint32_t xid, F take) const {
    const int64_t end = now_us() + ms * 1000;
    uint8_t buf[2048];
    for (int64_t left; (left = end - now_us()) > 0;) {
      pollfd p{fd, POLLIN, 0};
      if (poll(&p, 1, static_cast<int>(left / 1000) + 1) <= 0) continue;
      const ssize_t n = recv(fd, buf, sizeof buf, 0);
      Frame f;
      Dcp d;
      if (n > 0 && parse_frame(buf, static_cast<size_t>(n), f) && f.id >= 0xfefc && f.id <= 0xfeff && parse_dcp(f, d) && d.type != 0 && d.xid == xid && take(f, d)) return true;
    }
    return false;
  }
};

}  // namespace

std::string discover(const std::string& iface, std::vector<Station>& found) {
  found.clear();
  Port p;
  if (const std::string e = p.open(iface); !e.empty()) return e;
  const uint32_t xid = static_cast<uint32_t>(now_us()) | 1;
  if (!p.send(make_frame(kDcpMulticast, p.i.mac, kDcpIdentify, make_dcp(identify_all(xid))))) return std::string("Sending failed: ") + strerror(errno);
  p.listen(2500, xid, [&](const Frame& f, const Dcp& d) {
    const Station s = station_from(f, d);
    if (std::none_of(found.begin(), found.end(), [&](const Station& o) { return o.mac == s.mac && o.name == s.name; })) found.push_back(s);
    return false;
  });
  std::sort(found.begin(), found.end(), [](const Station& a, const Station& b) { return a.name != b.name ? a.name < b.name : a.mac < b.mac; });
  return "";
}

std::string configure(const std::string& iface, const Mac& to, Dcp request) {
  Port p;
  if (const std::string e = p.open(iface); !e.empty()) return e;
  for (int i = 0; i < 2; ++i) {
    request.xid = static_cast<uint32_t>(now_us()) | 1;
    if (!p.send(make_frame(to, p.i.mac, kDcpGetSet, make_dcp(request)))) return std::string("Sending failed: ") + strerror(errno);
    std::string result;
    if (p.listen(1500, request.xid, [&](const Frame& f, const Dcp& d) { return f.src == to && d.service == 4 ? (result = set_result(d), true) : false; })) return result;
  }
  return "The station didn't answer";
}

}  // namespace fieldrack::profinet
