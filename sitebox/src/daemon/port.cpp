#include "daemon/port.h"

#include <arpa/inet.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/if_packet.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <netinet/if_ether.h>
#include <poll.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/random.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "core/log.h"
#include "net/env.h"
#include "net/ip.h"

namespace sitebox {
namespace {
constexpr int64_t kAgainMs = 10000;

constexpr int64_t kSearchMs = 6000;  // some servers first look for three seconds whether an address is free
enum Kind : int32_t { kHold, kSearch, kClock };

struct Order {
  int32_t kind;
  char iface[IFNAMSIZ];
  uint32_t ip;  // 0: take the address away
  int32_t prefix;
  int64_t time;
};
struct Report {
  int32_t kind;
  char iface[IFNAMSIZ];
  uint32_t ip;      // kSearch: the server found
  int32_t error;    // errno, or 0
  uint8_t mac[6];   // with EADDRINUSE: who has the address
};

int64_t steady_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Removes the helper's rights from this process. What stays is port 53.
bool drop_rights() {
  __user_cap_header_struct h{_LINUX_CAPABILITY_VERSION_3, 0};
  __user_cap_data_struct d[2]{};
  if (syscall(SYS_capget, &h, d) != 0) return false;
  for (const unsigned c : {static_cast<unsigned>(CAP_NET_ADMIN), static_cast<unsigned>(CAP_NET_RAW), static_cast<unsigned>(CAP_SYS_TIME)}) {
    prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_LOWER, c, 0, 0);
    d[0].effective &= ~(1u << c), d[0].permitted &= ~(1u << c), d[0].inheritable &= ~(1u << c);
  }
  return syscall(SYS_capset, &h, d) == 0;
}

// ---------- the helper process ----------

struct Request {
  nlmsghdr h{};
  char body[256]{};
  void attr(unsigned short type, const void* data, size_t n) {
    auto* a = reinterpret_cast<rtattr*>(reinterpret_cast<char*>(this) + NLMSG_ALIGN(h.nlmsg_len));
    a->rta_type = type;
    a->rta_len = static_cast<unsigned short>(RTA_LENGTH(n));
    std::memcpy(RTA_DATA(a), data, n);
    h.nlmsg_len = static_cast<uint32_t>(NLMSG_ALIGN(h.nlmsg_len) + RTA_ALIGN(a->rta_len));
  }
};

int change_address(bool add, unsigned index, uint32_t ip, int prefix) {
  Request r;
  r.h.nlmsg_type = add ? RTM_NEWADDR : RTM_DELADDR;
  r.h.nlmsg_flags = static_cast<uint16_t>(NLM_F_REQUEST | NLM_F_ACK | (add ? NLM_F_CREATE | NLM_F_EXCL : 0));
  r.h.nlmsg_len = NLMSG_LENGTH(sizeof(ifaddrmsg));
  auto* m = reinterpret_cast<ifaddrmsg*>(NLMSG_DATA(&r.h));
  m->ifa_family = AF_INET;
  m->ifa_prefixlen = static_cast<uint8_t>(prefix);
  m->ifa_index = index;
  const uint32_t n = htonl(ip), bc = htonl(ip | (0xFFFFFFFFu >> prefix));
  r.attr(IFA_LOCAL, &n, 4);
  r.attr(IFA_ADDRESS, &n, 4);
  if (add) r.attr(IFA_BROADCAST, &bc, 4);
  const int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
  if (fd < 0) return errno;
  int result = EIO;
  alignas(nlmsghdr) char buf[4096];
  if (send(fd, &r, r.h.nlmsg_len, 0) != static_cast<ssize_t>(r.h.nlmsg_len)) result = errno;
  else if (recv(fd, buf, sizeof(buf), 0) >= static_cast<ssize_t>(NLMSG_LENGTH(sizeof(nlmsgerr))) && reinterpret_cast<nlmsghdr*>(buf)->nlmsg_type == NLMSG_ERROR)
    result = -reinterpret_cast<const nlmsgerr*>(NLMSG_DATA(reinterpret_cast<nlmsghdr*>(buf)))->error;
  close(fd);
  return result;
}

// Is the address free (RFC 5227)? Asks three times, 0.6 s together. Then tells everybody that it is ours.
class Arp {
 public:
  explicit Arp(unsigned index) : fd_(socket(AF_PACKET, SOCK_DGRAM | SOCK_CLOEXEC, htons(ETH_P_ARP))) {
    to_.sll_family = AF_PACKET, to_.sll_protocol = htons(ETH_P_ARP), to_.sll_ifindex = static_cast<int>(index), to_.sll_halen = 6;
    std::memset(to_.sll_addr, 0xFF, 6);
    sockaddr_ll own{};
    socklen_t len = sizeof(own);
    ready_ = fd_ >= 0 && bind(fd_, reinterpret_cast<const sockaddr*>(&to_), sizeof(to_)) == 0 && getsockname(fd_, reinterpret_cast<sockaddr*>(&own), &len) == 0;
    std::memcpy(mac_, own.sll_addr, 6);
  }
  ~Arp() { if (fd_ >= 0) close(fd_); }
  Arp(const Arp&) = delete;
  Arp& operator=(const Arp&) = delete;

  bool taken(uint32_t ip, uint8_t* who) {
    for (int i = 0; ready_ && i < 3; ++i) {
      say(0, ip);
      const int64_t until = steady_ms() + 200;
      for (int64_t left = 200; left > 0; left = until - steady_ms()) {
        pollfd p{fd_, POLLIN, 0};
        if (poll(&p, 1, static_cast<int>(left)) <= 0) break;
        ether_arp a{};
        if (recv(fd_, &a, sizeof(a), 0) < static_cast<ssize_t>(sizeof(a)) || a.arp_pro != htons(ETH_P_IP) || a.arp_pln != 4 || a.arp_hln != 6) continue;
        const uint32_t n = htonl(ip);
        if (std::memcmp(a.arp_spa, &n, 4) != 0 || std::memcmp(a.arp_sha, mac_, 6) == 0) continue;
        std::memcpy(who, a.arp_sha, 6);
        return true;
      }
    }
    return false;
  }
  void say(uint32_t from, uint32_t ip) {
    ether_arp a{};
    a.arp_hrd = htons(ARPHRD_ETHER), a.arp_pro = htons(ETH_P_IP), a.arp_hln = 6, a.arp_pln = 4, a.arp_op = htons(ARPOP_REQUEST);
    const uint32_t s = htonl(from), t = htonl(ip);
    std::memcpy(a.arp_sha, mac_, 6), std::memcpy(a.arp_spa, &s, 4), std::memcpy(a.arp_tpa, &t, 4);
    if (ready_) (void)!sendto(fd_, &a, sizeof(a), 0, reinterpret_cast<const sockaddr*>(&to_), sizeof(to_));
  }

 private:
  int fd_;
  bool ready_ = false;
  sockaddr_ll to_{};
  uint8_t mac_[6]{};
};

// Asks for an address as a new machine would (DHCP DISCOVER) and listens for an offer. It never takes one.
class DhcpSearch {
 public:
  ~DhcpSearch() { stop(); }
  int fd() const { return fd_; }
  int start(const std::string& iface) {
    stop();
    iface_ = iface;
    const unsigned index = if_nametoindex(iface.c_str());
    if (index == 0) return ENODEV;
    fd_ = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd_ < 0) return errno;
    // Only IPv4, UDP, to port 68: the rest of a busy cable stays in the kernel.
    static sock_filter code[] = {{0x28, 0, 0, 12}, {0x15, 0, 8, 0x0800}, {0x30, 0, 0, 23}, {0x15, 0, 6, 17}, {0x28, 0, 0, 20}, {0x45, 4, 0, 0x1FFF},
                                 {0xB1, 0, 0, 14}, {0x48, 0, 0, 16}, {0x15, 0, 1, 68}, {0x06, 0, 0, 0xFFFF}, {0x06, 0, 0, 0}};
    const sock_fprog program{sizeof(code) / sizeof(code[0]), code};
    to_ = {};
    to_.sll_family = AF_PACKET, to_.sll_protocol = htons(ETH_P_IP), to_.sll_ifindex = static_cast<int>(index), to_.sll_halen = 6;
    std::memset(to_.sll_addr, 0xFF, 6);
    sockaddr_ll own{};
    socklen_t len = sizeof(own);
    if (setsockopt(fd_, SOL_SOCKET, SO_ATTACH_FILTER, &program, sizeof(program)) != 0 || bind(fd_, reinterpret_cast<const sockaddr*>(&to_), sizeof(to_)) != 0 ||
        getsockname(fd_, reinterpret_cast<sockaddr*>(&own), &len) != 0 || getrandom(&xid_, sizeof(xid_), 0) != sizeof(xid_)) {
      const int e = errno;
      stop();
      return e ? e : EIO;
    }
    std::memcpy(mac_, own.sll_addr, 6);
    asked_ = 0, began_ = steady_ms();
    return 0;
  }
  void stop() {
    if (fd_ >= 0) close(fd_);
    fd_ = -1;
  }
  int wait() const { return fd_ < 0 ? -1 : 200; }
  const std::string& iface() const { return iface_; }
  // True: it is over, and `server` is who answered, or 0.
  bool step(uint32_t& server) {
    server = 0;
    const int64_t now = steady_ms();
    if (asked_ < 3 && now - began_ >= asked_ * 2000) ask(), ++asked_;
    uint8_t f[2048];
    for (ssize_t n; (n = recv(fd_, f, sizeof(f), 0)) > 0;) {
      const size_t size = static_cast<size_t>(n), ip = 14, udp = ip + (f[ip] & 15) * 4u, bootp = udp + 8;
      if (size < bootp + 240 || f[bootp] != 2 || std::memcmp(f + bootp + 4, &xid_, 4) != 0) continue;
      server = net::get32(f + ip + 12);
      for (size_t at = bootp + 240; at + 1 < size && f[at] != 255; at += f[at] ? 2u + f[at + 1] : 1u)
        if (f[at] == 54 && f[at + 1] == 4 && at + 6 <= size) server = net::get32(f + at + 2);
      return true;
    }
    return now - began_ >= kSearchMs;
  }

 private:
  void ask() {
    std::string b;
    b += "\1\1\6", b += '\0';
    b.append(reinterpret_cast<const char*>(&xid_), 4);
    net::put16(b, 0), net::put16(b, 0x8000);  // answer to everybody, since we take no address
    b.append(16, '\0');
    b.append(reinterpret_cast<const char*>(mac_), 6);
    b.append(10 + 64 + 128, '\0');
    net::put32(b, 0x63825363);
    b += "\x35\x01\x01\x37\x03\x01\x03\x06\xFF";
    if (b.size() < 300) b.resize(300, '\0');
    std::string h;  // IPv4
    h += '\x45', h += '\0';
    net::put16(h, static_cast<uint32_t>(28 + b.size())), net::put32(h, 0);
    h += '\x40', h += '\x11';
    net::put16(h, 0), net::put32(h, 0), net::put32(h, 0xFFFFFFFF);
    uint32_t sum = 0;
    for (size_t i = 0; i < h.size(); i += 2) sum += net::get16(reinterpret_cast<const uint8_t*>(h.data()) + i);
    sum = (sum & 0xFFFF) + (sum >> 16), sum = ~((sum & 0xFFFF) + (sum >> 16)) & 0xFFFF;
    h[10] = static_cast<char>(sum >> 8), h[11] = static_cast<char>(sum);
    std::string p(6, '\xFF');
    p.append(reinterpret_cast<const char*>(mac_), 6);
    net::put16(p, 0x0800);
    p += h;
    net::put16(p, 68), net::put16(p, 67), net::put16(p, static_cast<uint32_t>(8 + b.size())), net::put16(p, 0);
    p += b;
    (void)!sendto(fd_, p.data(), p.size(), 0, reinterpret_cast<const sockaddr*>(&to_), sizeof(to_));
  }
  int fd_ = -1, asked_ = 0;
  int64_t began_ = 0;
  uint32_t xid_ = 0;
  sockaddr_ll to_{};
  uint8_t mac_[6]{};
  std::string iface_;
};

int set_time(int64_t unix_time) {
  if (unix_time < 1767225600 || unix_time > 4102444800) return EINVAL;
  const timespec t{static_cast<time_t>(unix_time), 0};
  return clock_settime(CLOCK_REALTIME, &t) == 0 ? 0 : errno;
}

[[noreturn]] void helper(int fd) {
  // Ends when the server does, not before: the addresses have to go first.
  std::signal(SIGTERM, SIG_IGN);
  std::signal(SIGINT, SIG_IGN);
  std::signal(SIGPIPE, SIG_IGN);
  prctl(PR_SET_NAME, "sitebox-port");
  struct Held {
    uint32_t ip = 0;
    int prefix = 0;
  };
  std::map<std::string, Held> held;
  const auto release = [&](const std::string& name) {
    Held& h = held[name];
    if (const unsigned index = h.ip ? if_nametoindex(name.c_str()) : 0) {
      if (change_address(false, index, h.ip, h.prefix) == 0) log::info("took %s off %s", net::ip_to_text(h.ip).c_str(), name.c_str());
    }
    h = {};
  };
  Order o{};
  DhcpSearch searching;
  const auto found = [&](int error, uint32_t server) {
    Report r{};
    r.kind = kSearch, r.ip = server, r.error = error;
    std::memcpy(r.iface, searching.iface().data(), std::min<size_t>(searching.iface().size(), IFNAMSIZ - 1));
    (void)!send(fd, &r, sizeof(r), 0);
  };
  while (true) {
    pollfd p[2] = {{fd, POLLIN, 0}, {searching.fd(), POLLIN, 0}};
    if (poll(p, 2, searching.wait()) < 0 && errno != EINTR) break;
    if (uint32_t server = 0; searching.fd() >= 0 && searching.step(server)) searching.stop(), found(0, server);
    if (!p[0].revents) continue;
    const ssize_t n = recv(fd, &o, sizeof(o), 0);
    if (n < 0 && errno == EINTR) continue;
    if (n != static_cast<ssize_t>(sizeof(o))) break;
    o.iface[IFNAMSIZ - 1] = 0;
    const std::string name = o.iface;
    Report r{};
    r.kind = o.kind;
    std::memcpy(r.iface, o.iface, IFNAMSIZ);
    if (o.kind == kSearch) {
      if (name.find('/') != std::string::npos || !net::is_wired_port(name)) found(EINVAL, 0);
      else if (const int e = searching.start(name)) found(e, 0);
      continue;
    }
    if (o.kind == kClock) {
      r.error = set_time(o.time);
      (void)!send(fd, &r, sizeof(r), 0);
      continue;
    }
    r.ip = o.ip;
    if (o.ip == 0) release(name);
    else if (name.find('/') != std::string::npos || !net::is_wired_port(name) || !net::good_fixed_address(o.ip, o.prefix)) r.error = EINVAL;
    else {
      if (held[name].ip && (held[name].ip != o.ip || held[name].prefix != o.prefix)) release(name);
      const unsigned index = if_nametoindex(name.c_str());
      Arp arp(index);
      if (index == 0) r.error = ENODEV;
      else if (arp.taken(o.ip, r.mac)) r.error = EADDRINUSE;
      else {
        r.error = change_address(true, index, o.ip, o.prefix);
        if (r.error == 0) {
          held[name] = {o.ip, o.prefix};
          log::info("set %s/%d on %s", net::ip_to_text(o.ip).c_str(), o.prefix, name.c_str());
          arp.say(o.ip, o.ip);
        } else if (r.error == EEXIST) r.error = 0;  // somebody else set it, so it stays when we end
      }
    }
    (void)!send(fd, &r, sizeof(r), 0);
  }
  for (const auto& [name, h] : std::map<std::string, Held>(held)) release(name);
  _exit(0);
}
}  // namespace

bool PortHelper::start() {
  int pair[2];
  if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0) return false;
  const pid_t pid = fork();
  if (pid < 0) return false;
  if (pid == 0) {
    // Nothing else of the server's: not its control socket either.
    for (int i = 3; i < 256; ++i) if (i != pair[1]) close(i);
    helper(pair[1]);
  }
  close(pair[1]);
  fd_ = pair[0];
  return drop_rights();
}

void PortHelper::attach(net::Loop& loop) { loop.add(fd_, EPOLLIN, [this](uint32_t) { on_reply(); }); }

std::string PortHelper::hold(const std::string& iface, uint32_t ip, int prefix) {
  Port& p = ports_[iface];
  if (ip == 0 && p.ip == 0) return "";
  if (p.ip != ip) p = {ip, false, 0, ""};
  if (p.asked || steady_ms() < p.again) return p.error;
  Order o{};
  if (iface.size() >= sizeof(o.iface)) return "There is no port " + iface;
  std::memcpy(o.iface, iface.data(), iface.size());
  o.ip = ip, o.prefix = prefix;
  if (send(fd_, &o, sizeof(o), MSG_NOSIGNAL | MSG_DONTWAIT) != static_cast<ssize_t>(sizeof(o))) return "The address can't be set. Restart the Zero";
  p.asked = ip != 0;
  return p.error;
}

void PortHelper::search(const std::string& iface, std::function<void(net::Search)> done) {
  Order o{};
  o.kind = kSearch;
  if (iface.size() < sizeof(o.iface)) std::memcpy(o.iface, iface.data(), iface.size());
  if (send(fd_, &o, sizeof(o), MSG_NOSIGNAL | MSG_DONTWAIT) == static_cast<ssize_t>(sizeof(o))) searched_ = std::move(done);
  else done({"Can't look for another DHCP server. Restart the Zero", 0});
}

void PortHelper::set_clock(int64_t t, std::function<void(std::string)> done) {
  Order o{};
  o.kind = kClock, o.time = t;
  if (!clock_set_ && send(fd_, &o, sizeof(o), MSG_NOSIGNAL | MSG_DONTWAIT) == static_cast<ssize_t>(sizeof(o))) clock_set_ = std::move(done);
  else done("The clock can't be set now");
}

void PortHelper::on_reply() {
  Report r{};
  if (recv(fd_, &r, sizeof(r), MSG_DONTWAIT) != static_cast<ssize_t>(sizeof(r))) return;
  if (r.kind == kSearch) {
    if (const auto done = std::move(searched_)) searched_ = nullptr, done({r.error ? std::string("Can't look for another DHCP server: ") + std::strerror(r.error) : "", r.ip});
    return;
  }
  if (r.kind == kClock) {
    if (const auto done = std::move(clock_set_)) clock_set_ = nullptr, done(r.error ? std::string("The clock can't be set: ") + std::strerror(r.error) : "");
    return;
  }
  const auto it = ports_.find(r.iface);
  if (it == ports_.end() || r.ip == 0 || it->second.ip != r.ip) return;
  Port& p = it->second;
  p.asked = false;
  p.error.clear();
  if (r.error == 0) return;
  p.again = steady_ms() + kAgainMs;
  char mac[20];
  std::snprintf(mac, sizeof(mac), "%02x:%02x:%02x:%02x:%02x:%02x", r.mac[0], r.mac[1], r.mac[2], r.mac[3], r.mac[4], r.mac[5]);
  p.error = r.error == EADDRINUSE ? "Another machine has this address: " + std::string(mac) : r.error == EPERM ? "No permission to set the address" : std::strerror(r.error);
  log::warn("%s %s: %s", r.iface, net::ip_to_text(r.ip).c_str(), p.error.c_str());
}

}  // namespace sitebox
