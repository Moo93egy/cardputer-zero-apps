#include "net/sock.h"

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace sitebox::net {
namespace {
int open_bound(int type, const std::string& iface, uint32_t local, uint16_t port, std::string& error) {
  const int fd = socket(AF_INET, type | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  const int on = 1;
  sockaddr_in a{};
  a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(local), a.sin_port = htons(port);
  bool ok = fd >= 0 && setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, iface.c_str(), static_cast<socklen_t>(iface.size())) == 0;
  if (ok && type == SOCK_DGRAM) ok = setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on)) == 0 && setsockopt(fd, IPPROTO_IP, IP_PKTINFO, &on, sizeof(on)) == 0;
  if (ok && type == SOCK_STREAM) setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
  ok = ok && bind(fd, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) == 0 && (type != SOCK_STREAM || listen(fd, 16) == 0);
  if (ok) return fd;
  error = errno == EADDRINUSE ? "Another program on the Zero uses port " + std::to_string(port) : "Port " + std::to_string(port) + ": " + std::strerror(errno);
  if (fd >= 0) close(fd);
  return -1;
}
}  // namespace

int open_udp(const std::string& iface, uint32_t local, uint16_t port, std::string& error) { return open_bound(SOCK_DGRAM, iface, local, port, error); }
int open_tcp_listener(const std::string& iface, uint32_t local, uint16_t port, std::string& error) { return open_bound(SOCK_STREAM, iface, local, port, error); }

bool receive(int fd, Packet& p) {
  char buf[65536];
  alignas(cmsghdr) char control[256];
  sockaddr_in from{};
  iovec v{buf, sizeof(buf)};
  msghdr m{};
  m.msg_name = &from, m.msg_namelen = sizeof(from), m.msg_iov = &v, m.msg_iovlen = 1, m.msg_control = control, m.msg_controllen = sizeof(control);
  ssize_t n;
  // A refused earlier answer is reported here too; it says nothing about the next question.
  do n = recvmsg(fd, &m, 0); while (n < 0 && (errno == EINTR || errno == ECONNREFUSED));
  if (n < 0) return false;
  p.data.assign(buf, static_cast<size_t>(n));
  p.from = ntohl(from.sin_addr.s_addr), p.from_port = ntohs(from.sin_port), p.local = 0;
  for (cmsghdr* c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c)) {
    if (c->cmsg_level != IPPROTO_IP || c->cmsg_type != IP_PKTINFO) continue;
    in_pktinfo i{};
    std::memcpy(&i, CMSG_DATA(c), sizeof(i));
    p.local = ntohl(i.ipi_spec_dst.s_addr);
  }
  return true;
}

bool send_to(int fd, const std::string& data, uint32_t to, uint16_t port, uint32_t from) {
  sockaddr_in a{};
  a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(to), a.sin_port = htons(port);
  alignas(cmsghdr) char control[CMSG_SPACE(sizeof(in_pktinfo))]{};
  iovec v{const_cast<char*>(data.data()), data.size()};
  msghdr m{};
  m.msg_name = &a, m.msg_namelen = sizeof(a), m.msg_iov = &v, m.msg_iovlen = 1;
  if (from) {
    m.msg_control = control, m.msg_controllen = sizeof(control);
    cmsghdr* c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = IPPROTO_IP, c->cmsg_type = IP_PKTINFO, c->cmsg_len = CMSG_LEN(sizeof(in_pktinfo));
    in_pktinfo i{};
    i.ipi_spec_dst.s_addr = htonl(from);
    std::memcpy(CMSG_DATA(c), &i, sizeof(i));
  }
  return sendmsg(fd, &m, MSG_NOSIGNAL) == static_cast<ssize_t>(data.size());
}

}  // namespace sitebox::net
