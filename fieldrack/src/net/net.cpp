#include "net/net.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <netpacket/packet.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>

#include "core/log.h"
#include "sim/profile.h"

namespace fieldrack::net {

namespace {

std::string sysfs(const std::string& iface, const char* what) {
  std::ifstream f("/sys/class/net/" + iface + "/" + what);
  std::string s;
  if (f) std::getline(f, s);
  return s;
}

int prefix_of(uint32_t mask) {
  int n = 0;
  while (mask & 0x80000000u) ++n, mask <<= 1;
  return n;
}

// Sends one rtnetlink request and reads its acknowledgement. 0, or -errno.
int netlink(nlmsghdr* h) {
  const int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
  if (fd < 0) return -errno;
  h->nlmsg_flags |= NLM_F_REQUEST | NLM_F_ACK;
  h->nlmsg_seq = 1;
  int result = -EIO;
  if (send(fd, h, h->nlmsg_len, 0) == static_cast<ssize_t>(h->nlmsg_len)) {
    alignas(nlmsghdr) char buf[4096];
    const ssize_t n = recv(fd, buf, sizeof buf, 0);
    const auto* r = reinterpret_cast<const nlmsghdr*>(buf);
    if (n >= static_cast<ssize_t>(NLMSG_LENGTH(sizeof(nlmsgerr))) && r->nlmsg_type == NLMSG_ERROR)
      result = reinterpret_cast<const nlmsgerr*>(NLMSG_DATA(r))->error;
  } else {
    result = -errno;
  }
  close(fd);
  return result;
}

struct Request {
  nlmsghdr h{};
  char body[256]{};
  void attr(int type, const void* data, size_t n) {
    auto* a = reinterpret_cast<rtattr*>(reinterpret_cast<char*>(this) + NLMSG_ALIGN(h.nlmsg_len));
    a->rta_type = static_cast<unsigned short>(type);
    a->rta_len = static_cast<unsigned short>(RTA_LENGTH(n));
    memcpy(RTA_DATA(a), data, n);
    h.nlmsg_len = static_cast<uint32_t>(NLMSG_ALIGN(h.nlmsg_len) + RTA_ALIGN(a->rta_len));
  }
};

int change_address(bool add, unsigned index, uint32_t ip, int prefix) {
  Request r;
  r.h.nlmsg_type = add ? RTM_NEWADDR : RTM_DELADDR;
  r.h.nlmsg_flags = add ? NLM_F_CREATE | NLM_F_EXCL : 0;
  r.h.nlmsg_len = NLMSG_LENGTH(sizeof(ifaddrmsg));
  auto* m = reinterpret_cast<ifaddrmsg*>(NLMSG_DATA(&r.h));
  m->ifa_family = AF_INET;
  m->ifa_prefixlen = static_cast<uint8_t>(prefix);
  m->ifa_index = index;
  const uint32_t n = htonl(ip), bc = htonl(ip | (prefix < 32 ? ~0u >> prefix : 0));
  r.attr(IFA_LOCAL, &n, 4);
  r.attr(IFA_ADDRESS, &n, 4);
  if (add) {
    r.attr(IFA_BROADCAST, &bc, 4);
    const uint32_t flags = IFA_F_NOPREFIXROUTE;
    r.attr(IFA_FLAGS, &flags, 4);
  }
  return netlink(&r.h);
}

int add_route(unsigned index, uint32_t ip, int prefix) {
  Request r;
  r.h.nlmsg_type = RTM_NEWROUTE;
  r.h.nlmsg_flags = NLM_F_CREATE | NLM_F_REPLACE;
  r.h.nlmsg_len = NLMSG_LENGTH(sizeof(rtmsg));
  auto* m = reinterpret_cast<rtmsg*>(NLMSG_DATA(&r.h));
  m->rtm_family = AF_INET;
  m->rtm_dst_len = static_cast<uint8_t>(prefix);
  m->rtm_table = RT_TABLE_MAIN;
  m->rtm_protocol = RTPROT_STATIC;
  m->rtm_scope = RT_SCOPE_LINK;
  m->rtm_type = RTN_UNICAST;
  const uint32_t dst = htonl(ip & ~0u << (32 - prefix)), src = htonl(ip), oif = index, metric = 9000;
  r.attr(RTA_DST, &dst, 4);
  r.attr(RTA_PREFSRC, &src, 4);
  r.attr(RTA_OIF, &oif, 4);
  r.attr(RTA_PRIORITY, &metric, 4);
  return netlink(&r.h);
}

}  // namespace

std::string mac_text(const Mac& m) {
  char b[20];
  snprintf(b, sizeof b, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
  return b;
}

std::string Interface::label() const {
  const char* k = kind == Kind::Ethernet ? "Ethernet" : kind == Kind::Wifi ? "Wi-Fi" : kind == Kind::Loopback ? "This device only" : "Other";
  std::string s = k;
  if (kind == Kind::Loopback) return s;
  if (!up) return s + ", off";
  if (!carrier) return s + (kind == Kind::Ethernet ? ", no cable" : ", not connected");
  if (speed_mbps > 0) s += ", " + std::to_string(speed_mbps) + " Mb/s";
  return s;
}

std::vector<Interface> interfaces() {
  std::map<std::string, Interface> by_name;
  ifaddrs* all = nullptr;
  if (getifaddrs(&all) != 0) return {};
  for (ifaddrs* a = all; a; a = a->ifa_next) {
    if (!a->ifa_name) continue;
    std::string name = a->ifa_name;
    if (const size_t colon = name.find(':'); colon != std::string::npos) name.resize(colon);
    Interface& i = by_name[name];
    i.name = name;
    i.up = a->ifa_flags & IFF_UP;
    i.carrier = a->ifa_flags & IFF_RUNNING;
    if (!a->ifa_addr) continue;
    if (a->ifa_addr->sa_family == AF_PACKET) {
      const auto* l = reinterpret_cast<const sockaddr_ll*>(a->ifa_addr);
      i.index = l->sll_ifindex;
      if (l->sll_halen == 6) std::copy(l->sll_addr, l->sll_addr + 6, i.mac.begin());
      std::error_code ec;
      if (l->sll_hatype == ARPHRD_LOOPBACK) i.kind = Interface::Kind::Loopback;
      else if (l->sll_hatype == ARPHRD_ETHER)
        i.kind = std::filesystem::exists("/sys/class/net/" + name + "/wireless", ec) || std::filesystem::exists("/sys/class/net/" + name + "/phy80211", ec)
                     ? Interface::Kind::Wifi
                     : std::filesystem::exists("/sys/class/net/" + name + "/bridge", ec) || name.rfind("docker", 0) == 0 || name.rfind("tun", 0) == 0
                           ? Interface::Kind::Other
                           : Interface::Kind::Ethernet;
      i.speed_mbps = atoi(sysfs(name, "speed").c_str());
    } else if (a->ifa_addr->sa_family == AF_INET && a->ifa_netmask) {
      i.addresses.push_back({ntohl(reinterpret_cast<const sockaddr_in*>(a->ifa_addr)->sin_addr.s_addr),
                             prefix_of(ntohl(reinterpret_cast<const sockaddr_in*>(a->ifa_netmask)->sin_addr.s_addr))});
    }
  }
  freeifaddrs(all);
  std::vector<Interface> out;
  for (auto& [n, i] : by_name) out.push_back(std::move(i));
  std::stable_sort(out.begin(), out.end(), [](const Interface& a, const Interface& b) {
    const auto rank = [](const Interface& i) { return static_cast<int>(i.kind) * 4 + (i.carrier ? 0 : i.up ? 1 : 2); };
    return rank(a) < rank(b);
  });
  return out;
}

bool find(const std::string& name, Interface& out) {
  for (auto& i : interfaces())
    if (i.name == name) return out = i, true;
  return false;
}

std::string resolve(const std::string& wanted) {
  if (!wanted.empty()) return wanted;
  for (const auto& i : interfaces())
    if (i.kind == Interface::Kind::Ethernet) return i.name;
  return "";
}

std::string TemporaryAddress::add(const std::string& name, uint32_t ip, int prefix) {
  remove();
  Interface i;
  if (!find(name, i)) return "There is no port " + name;
  if (i.kind == Interface::Kind::Loopback) return "";  // 127.x works without an address
  if (i.kind != Interface::Kind::Ethernet) return "FieldRack only changes the address of an Ethernet port, not " + name;
  for (const auto& other : interfaces())
    for (const auto& a : other.addresses)
      if (a.ip == ip) return other.name == name ? "" : sim::ip_text(ip) + " is already the address of " + other.name;
  if (!i.up) {
    // The port may be switched off when no cable was ever plugged in.
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    ifreq r{};
    strncpy(r.ifr_name, name.c_str(), IFNAMSIZ - 1);
    if (fd >= 0 && ioctl(fd, SIOCGIFFLAGS, &r) == 0) {
      r.ifr_flags |= IFF_UP;
      ioctl(fd, SIOCSIFFLAGS, &r);
    }
    if (fd >= 0) close(fd);
  }
  const int e = change_address(true, static_cast<unsigned>(i.index), ip, prefix);
  if (e == -EPERM || e == -EACCES) return "No permission to set the port's address. Reinstall the package, or run: sudo setcap cap_net_admin,cap_net_raw,cap_net_bind_service,cap_sys_nice=ep /usr/share/APPLaunch/bin/fieldrack";
  if (e < 0 && e != -EEXIST) return std::string("Can't set the address: ") + strerror(-e);
  const int re = add_route(static_cast<unsigned>(i.index), ip, prefix);
  if (re < 0) log::warn("route for %s: %s", sim::ip_text(ip).c_str(), strerror(-re));
  iface_ = name;
  ip_ = ip;
  prefix_ = prefix;
  log::info("added %s/%d to %s", sim::ip_text(ip).c_str(), prefix, name.c_str());
  return "";
}

void TemporaryAddress::keep() {
  if (!ip_) return;
  Interface i;
  if (!find(iface_, i)) return;
  for (const auto& a : i.addresses) if (a.ip == ip_) return;
  if (change_address(true, static_cast<unsigned>(i.index), ip_, prefix_) == 0) {
    add_route(static_cast<unsigned>(i.index), ip_, prefix_);
    log::info("put %s back on %s", sim::ip_text(ip_).c_str(), iface_.c_str());
  }
}

void TemporaryAddress::remove() {
  if (!ip_) return;
  Interface i;
  if (find(iface_, i)) change_address(false, static_cast<unsigned>(i.index), ip_, prefix_);  // its route goes with it
  log::info("removed %s from %s", sim::ip_text(ip_).c_str(), iface_.c_str());
  ip_ = 0;
}

std::string bind_to(int fd, const std::string& iface) {
  if (iface.empty() || iface == "lo") return "";
  if (setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, iface.c_str(), static_cast<socklen_t>(iface.size())) == 0) return "";
  return "Can't use port " + iface + ": " + strerror(errno);
}

}  // namespace fieldrack::net
