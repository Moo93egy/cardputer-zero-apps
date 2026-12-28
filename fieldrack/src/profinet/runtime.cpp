#include "profinet/runtime.h"

#include <arpa/inet.h>
#include <linux/if_packet.h>
#include <poll.h>
#include <sched.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <ctime>

#include "core/log.h"

namespace fieldrack::profinet {

int64_t now_us() {
  timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<int64_t>(t.tv_sec) * 1000000 + t.tv_nsec / 1000;
}

PiMutex::PiMutex() {
  pthread_mutexattr_t a;
  pthread_mutexattr_init(&a);
  pthread_mutexattr_setprotocol(&a, PTHREAD_PRIO_INHERIT);
  pthread_mutex_init(&m_, &a);
  pthread_mutexattr_destroy(&a);
}

void Cycle::begin(const Iocr& cr, int64_t now) {
  *this = Cycle{};
  period_us = cr.cycle_us();
  ticks = static_cast<uint16_t>(cr.send_clock * cr.reduction);
  start = now;
}

void Cycle::tick(int64_t now) {
  const int64_t lateness = now - due();
  worst_us = std::max(worst_us, lateness);
  if (static_cast<double>(lateness) > period_us / 2) ++late;
  // A long pause: skip the cycles that are over instead of sending a burst.
  uint64_t steps = 1;
  if (static_cast<double>(lateness) >= period_us) {
    const auto over = static_cast<uint64_t>(static_cast<double>(lateness) / period_us);
    missed += over;
    steps += over;
  }
  n += steps;
  counter = static_cast<uint16_t>(counter + ticks * steps);
  ++sent;
}

std::vector<std::string> Cycle::lines() const {
  char a[80], b[80];
  snprintf(a, sizeof a, "Cycle %.3g ms: %llu sent, %llu missed", period_us / 1000, static_cast<unsigned long long>(sent), static_cast<unsigned long long>(missed));
  snprintf(b, sizeof b, "Late: %llu, at worst by %.2f ms", static_cast<unsigned long long>(late), static_cast<double>(worst_us) / 1000);
  return {a, b};
}

void Watch::begin(const Iocr& cr, int64_t now) {
  *this = Watch{};
  ticks = static_cast<uint16_t>(cr.send_clock * cr.reduction);
  limit_us = static_cast<int64_t>(cr.cycle_us() * std::max<int>(cr.hold, 1));
  last = now;
}

bool Watch::frame(uint16_t c, int64_t now) {
  if (received) {
    const uint16_t ahead = static_cast<uint16_t>(c - counter);
    if (ahead == 0 || ahead > 0xF000) return false;
    if (ticks && ahead > ticks) lost += ahead / ticks - 1u;
  }
  counter = c;
  last = now;
  ++received;
  return true;
}

Runtime::~Runtime() { close_all(); }

std::string Runtime::open(const std::string& iface) {
  net::Interface i;
  if (iface.empty()) return "This device has no Ethernet port";
  if (!net::find(iface, i)) return "There is no port " + iface;
  if (i.kind == net::Interface::Kind::Wifi) return "PROFINET needs the Ethernet port, not Wi-Fi";
  iface_ = iface;
  mac_ = i.mac;
  index_ = i.index;
  wake_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  raw_ = socket(AF_PACKET, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, htons(kEtherType));
  if (raw_ < 0)
    return errno == EPERM ? "No permission for raw Ethernet. Reinstall the package, or run: sudo setcap cap_net_admin,cap_net_raw,cap_net_bind_service,cap_sys_nice=ep "
                            "/usr/share/APPLaunch/bin/fieldrack"
                          : std::string("Raw socket: ") + strerror(errno);
  sockaddr_ll a{};
  a.sll_family = AF_PACKET;
  a.sll_protocol = htons(kEtherType);
  a.sll_ifindex = index_;
  if (bind(raw_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) return iface + ": " + strerror(errno);
  if (iface != "lo") {
    packet_mreq m{};
    m.mr_ifindex = index_;
    m.mr_type = PACKET_MR_MULTICAST;
    m.mr_alen = 6;
    memcpy(m.mr_address, kDcpMulticast.data(), 6);
    setsockopt(raw_, SOL_PACKET, PACKET_ADD_MEMBERSHIP, &m, sizeof m);
  }
  const int prio = 6;
  setsockopt(raw_, SOL_SOCKET, SO_PRIORITY, &prio, sizeof prio);
  return "";
}

std::string Runtime::open_rpc(uint32_t ip) {
  for (int* fd : {&rpc_, &call_}) {
    if (*fd >= 0) ::close(*fd);
    *fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (*fd < 0) return std::string("UDP socket: ") + strerror(errno);
    if (const std::string e = net::bind_to(*fd, iface_); !e.empty()) return e;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(ip);
    a.sin_port = htons(fd == &rpc_ ? kRpcPort : 0);
    if (bind(*fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0)
      return errno == EADDRINUSE ? "Another PROFINET program already runs on this device" : std::string("UDP port 34964: ") + strerror(errno);
  }
  return "";
}

void Runtime::close_all() {
  for (int* fd : {&raw_, &rpc_, &call_, &wake_}) {
    if (*fd >= 0) ::close(*fd);
    *fd = -1;
  }
}

void Runtime::run_thread() {
  running_ = true;
  thread_ = std::thread([this] { loop(); });
}

void Runtime::wake() {
  const uint64_t one = 1;
  (void)!write(wake_, &one, 8);
}

void Runtime::stop_thread() {
  running_ = false;
  wake();
  if (thread_.joinable()) thread_.join();
}

void Runtime::send_raw(const Bytes& f) {
  sockaddr_ll a{};
  a.sll_family = AF_PACKET;
  a.sll_ifindex = index_;
  a.sll_halen = 6;
  memcpy(a.sll_addr, f.data(), 6);
  (void)!sendto(raw_, f.data(), f.size(), 0, reinterpret_cast<const sockaddr*>(&a), sizeof a);
}

void Runtime::send_rpc(const Bytes& pdu, const sockaddr_in& to, bool own_call) {
  const int fd = own_call ? call_ : rpc_;
  if (fd >= 0) (void)!sendto(fd, pdu.data(), pdu.size(), 0, reinterpret_cast<const sockaddr*>(&to), sizeof to);
}

void Runtime::loop() {
  sched_param sp{};
  sp.sched_priority = 60;
  realtime_ = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0;
  if (!realtime_) log::warn("no real-time priority for the PROFINET thread");
  Bytes buf(65536);
  while (running_) {
    const int64_t next = on_time(now_us());
    const int64_t wait = std::clamp<int64_t>(next - now_us(), 0, 100000);
    const timespec ts{wait / 1000000, static_cast<long>(wait % 1000000 * 1000)};
    // The sockets may be reopened by on_time or on_frame, so the list is made fresh each time.
    pollfd f[4] = {{wake_, POLLIN, 0}, {raw_, POLLIN, 0}, {rpc_, POLLIN, 0}, {call_, POLLIN, 0}};
    if (ppoll(f, 4, &ts, nullptr) <= 0) continue;
    if (f[1].revents) {
      for (int i = 0; i < 16; ++i) {
        const ssize_t n = recv(raw_, buf.data(), buf.size(), 0);
        if (n <= 0) break;
        Frame fr;
        if (parse_frame(buf.data(), static_cast<size_t>(n), fr)) on_frame(fr);
      }
    }
    for (int i = 2; i < 4; ++i) {
      if (!f[i].revents) continue;
      const int fd = i == 2 ? rpc_ : call_;
      sockaddr_in from{};
      socklen_t len = sizeof from;
      const ssize_t n = fd < 0 ? -1 : recvfrom(fd, buf.data(), buf.size(), 0, reinterpret_cast<sockaddr*>(&from), &len);
      if (n > 0) on_rpc(Bytes(buf.begin(), buf.begin() + n), from, i == 3);
    }
  }
}

}  // namespace fieldrack::profinet
