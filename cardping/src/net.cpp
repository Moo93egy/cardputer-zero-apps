#include "net.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/wireless.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <vector>

#include "protocol.h"

// From <net/if.h>, which cannot be included together with <linux/wireless.h>.
extern "C" unsigned int if_nametoindex(const char* name) noexcept;

namespace cardping {
namespace {

struct Link {
  std::string name;
  unsigned index;
  uint32_t ip;
};

// IPv4 interfaces that can reach other players.
std::vector<Link> links() {
  std::vector<Link> out;
  ifaddrs* list = nullptr;
  if (getifaddrs(&list) != 0) return out;
  for (ifaddrs* i = list; i; i = i->ifa_next) {
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
    const unsigned need = IFF_UP | IFF_RUNNING | IFF_BROADCAST;
    if ((i->ifa_flags & need) != need || (i->ifa_flags & IFF_LOOPBACK)) continue;
    out.push_back({i->ifa_name, if_nametoindex(i->ifa_name),
                   reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr.s_addr});
  }
  freeifaddrs(list);
  return out;
}

bool is_wireless(const std::string& name) { return access(("/sys/class/net/" + name + "/wireless").c_str(), F_OK) == 0; }

std::string wifi_name(const std::string& name) {
  char ssid[IW_ESSID_MAX_SIZE + 1] = {};
  iwreq req{};
  std::strncpy(req.ifr_name, name.c_str(), IFNAMSIZ - 1);
  req.u.essid.pointer = ssid;
  req.u.essid.length = IW_ESSID_MAX_SIZE;
  const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return "";
  const bool ok = ioctl(fd, SIOCGIWESSID, &req) == 0;
  close(fd);
  return ok ? ssid : "";
}

sockaddr_in address(uint32_t ip, uint16_t port) {
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = ip;
  a.sin_port = htons(port);
  return a;
}

}  // namespace

bool UdpTransport::open(std::string& error) {
  close();
  fd_ = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  const int on = 1;
  const sockaddr_in any = address(htonl(INADDR_ANY), proto::kPort);
  if (fd_ < 0 || setsockopt(fd_, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on)) != 0 ||
      bind(fd_, reinterpret_cast<const sockaddr*>(&any), sizeof(any)) != 0) {
    error = errno == EADDRINUSE ? "Port 41000 is already in use." : std::string("Network: ") + std::strerror(errno);
    close();
    return false;
  }
  return true;
}

void UdpTransport::close() {
  if (fd_ >= 0) ::close(fd_);
  fd_ = -1;
}

void UdpTransport::send(const Peer& to, const void* data, size_t len) {
  if (fd_ < 0) return;
  const sockaddr_in a = address(to.ip, to.port);
  // A lost packet is normal here: the next state or paddle update replaces it.
  (void)sendto(fd_, data, len, 0, reinterpret_cast<const sockaddr*>(&a), sizeof(a));
}

// Sends to 255.255.255.255 on every link. Without naming the interface Linux would use only the
// default route, and miss an opponent on Wi-Fi while a network cable is plugged in.
void UdpTransport::broadcast(const void* data, size_t len) {
  if (fd_ < 0) return;
  for (const Link& link : links()) {
    sockaddr_in a = address(htonl(INADDR_BROADCAST), proto::kPort);
    iovec iov{const_cast<void*>(data), len};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(in_pktinfo))] = {};
    msghdr msg{};
    msg.msg_name = &a;
    msg.msg_namelen = sizeof(a);
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = control;
    msg.msg_controllen = sizeof(control);
    cmsghdr* c = CMSG_FIRSTHDR(&msg);
    c->cmsg_level = IPPROTO_IP;
    c->cmsg_type = IP_PKTINFO;
    c->cmsg_len = CMSG_LEN(sizeof(in_pktinfo));
    in_pktinfo info{};
    info.ipi_ifindex = static_cast<int>(link.index);
    std::memcpy(CMSG_DATA(c), &info, sizeof(info));
    (void)sendmsg(fd_, &msg, 0);
  }
}

int UdpTransport::receive(Peer& from, void* data, size_t cap) {
  if (fd_ < 0) return -1;
  sockaddr_in a{};
  socklen_t alen = sizeof(a);
  ssize_t n;
  do {
    n = recvfrom(fd_, data, cap, 0, reinterpret_cast<sockaddr*>(&a), &alen);
    // An ICMP "port unreachable" from a peer that quit shows up as an error once; skip it.
  } while (n < 0 && (errno == EINTR || errno == ECONNREFUSED));
  if (n < 0) return -1;
  from.ip = a.sin_addr.s_addr;
  from.port = ntohs(a.sin_port);
  return static_cast<int>(n);
}

NetStatus net_status() {
  NetStatus s;
  for (const Link& link : links()) {
    const bool wifi = is_wireless(link.name);
    if (s.connected && !wifi) continue;  // show Wi-Fi first: that is where a Cardputer ADV is
    s.connected = true;
    s.link = wifi ? wifi_name(link.name) : link.name;
    if (s.link.empty()) s.link = link.name;
    char ip[INET_ADDRSTRLEN] = {};
    in_addr addr{link.ip};
    inet_ntop(AF_INET, &addr, ip, sizeof(ip));
    s.ip = ip;
    if (wifi) break;
  }
  return s;
}

}  // namespace cardping
