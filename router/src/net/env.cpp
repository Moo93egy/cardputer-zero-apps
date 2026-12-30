#include "net/env.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/filter.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <netinet/if_ether.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/epoll.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <memory>
#include <sstream>

#include "core/log.h"
#include "net/loop.h"

namespace zerorouter::net {
namespace {
const char* const kWifiWords[] = {"802.11", "wlan", "wi-fi", "wifi", "wireless lan"};
std::string read_file(const std::string& path) {
  std::ifstream f(path);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}
std::string line_of(const std::string& path) {
  std::string s = read_file(path);
  while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
  return s;
}
bool exists(const std::string& p) { return access(p.c_str(), F_OK) == 0; }
int64_t steady_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::vector<Port> read_ports() {
  std::vector<Port> out;
  DIR* d = opendir("/sys/class/net");
  if (!d) return out;
  // Real hardware only. ZEROROUTER_IFACES names interfaces to use instead, for the test lab.
  const char* lab = std::getenv("ZEROROUTER_IFACES");
  while (const dirent* e = readdir(d)) {
    const std::string name = e->d_name, dir = "/sys/class/net/" + name;
    if (name[0] == '.' || (lab ? ("," + std::string(lab) + ",").find("," + name + ",") == std::string::npos : !exists(dir + "/device"))) continue;
    if (std::atoi(read_file(dir + "/type").c_str()) != 1) continue;  // 1: Ethernet, and Wi-Fi
    Port p;
    p.iface = name, p.wifi = exists(dir + "/wireless") || exists(dir + "/phy80211");
    // The address of a Wi-Fi interface may be a random one, that of its radio stays.
    p.key = lower(line_of(dir + (p.wifi ? "/phy80211/macaddress" : "/address")));
    if (!p.wifi && mac_from_text(p.key).empty()) continue;
    char real[PATH_MAX];
    if (realpath((dir + "/device").c_str(), real)) {
      const std::string usb = std::string(real) + "/..";  // the device is an interface of the USB device above it
      p.model = line_of(usb + "/product");
      // The Zero's own port sits at the first place of its inner USB hub; adapters come after it.
      p.built_in = p.wifi ? !exists(usb + "/devpath") : !exists(usb + "/devpath") || line_of(usb + "/devpath") == "1.1";
    }
    if (const ssize_t n = readlink((dir + "/device/driver").c_str(), real, sizeof(real) - 1); n > 0) p.driver = std::string(real, static_cast<size_t>(n)), p.driver.erase(0, p.driver.rfind('/') + 1);
    // Reading these fails while the port is switched off.
    p.cable = std::atoi(read_file(dir + "/carrier").c_str()) == 1;
    p.speed = p.cable && !p.wifi ? std::max(0, std::atoi(read_file(dir + "/speed").c_str())) : 0;
    p.changes = std::atoll(read_file(dir + "/carrier_changes").c_str());
    out.push_back(p);
  }
  closedir(d);
  std::sort(out.begin(), out.end(), [](const Port& a, const Port& b) { return std::make_tuple(a.wifi, !a.built_in, a.iface) < std::make_tuple(b.wifi, !b.built_in, b.iface); });
  bool first = true;
  for (auto& p : out) {
    if (!p.wifi) continue;
    if (p.built_in && first) p.key = "wlan0", first = false;
    else p.key.erase(std::remove(p.key.begin(), p.key.end(), ':'), p.key.end()), p.key = p.key.empty() ? p.iface : "wl" + p.key;
  }
  return out;
}

Address read_address(const std::string& iface) {
  Address r;
  ifaddrs* list = nullptr;
  if (iface.empty() || getifaddrs(&list) != 0) return r;
  for (const ifaddrs* a = list; a; a = a->ifa_next) {
    if (r.ip || !a->ifa_addr || !a->ifa_netmask || a->ifa_addr->sa_family != AF_INET || iface != a->ifa_name) continue;
    const int prefix = __builtin_popcount(reinterpret_cast<const sockaddr_in*>(a->ifa_netmask)->sin_addr.s_addr);
    if (prefix < 32) r = {ntohl(reinterpret_cast<const sockaddr_in*>(a->ifa_addr)->sin_addr.s_addr), prefix};  // /32: extra ones of ours
  }
  freeifaddrs(list);
  return r;
}

void exec_child(const std::vector<std::string>& argv) {
  sigset_t none;
  sigemptyset(&none);
  sigprocmask(SIG_SETMASK, &none, nullptr);
  for (const int s : {SIGPIPE, SIGTERM, SIGINT}) std::signal(s, SIG_DFL);
  setenv("PATH", "/usr/sbin:/usr/bin:/sbin:/bin", 1);
  setenv("LC_ALL", "C", 1);
  std::vector<char*> a;
  for (const auto& s : argv) a.push_back(const_cast<char*>(s.c_str()));
  a.push_back(nullptr);
  execvp(a[0], a.data());
  _exit(127);
}

int run_program(const std::vector<std::string>& argv, const std::string& in, std::string& out) {
  int to[2], from[2];
  if (pipe2(to, O_CLOEXEC) != 0) return -1;
  if (pipe2(from, O_CLOEXEC) != 0) return close(to[0]), close(to[1]), -1;
  const pid_t pid = fork();
  if (pid == 0) {
    dup2(to[0], 0), dup2(from[1], 1), dup2(from[1], 2);
    exec_child(argv);
  }
  close(to[0]), close(from[1]);
  out.clear();
  if (pid < 0) return close(to[1]), close(from[0]), -1;
  fcntl(to[1], F_SETFL, O_NONBLOCK);
  size_t at = 0;
  int in_fd = to[1];
  const int64_t until = steady_ms() + 8000;
  bool late = false;
  while (true) {
    if (in_fd >= 0 && at >= in.size()) close(in_fd), in_fd = -1;
    pollfd p[2] = {{from[0], POLLIN, 0}, {in_fd, POLLOUT, 0}};
    const int64_t left = until - steady_ms();
    if (left <= 0) {
      late = true;
      break;
    }
    if (poll(p, 2, static_cast<int>(left)) < 0 && errno != EINTR) break;
    if (in_fd >= 0 && p[1].revents) {
      const ssize_t n = write(in_fd, in.data() + at, in.size() - at);
      if (n > 0) at += static_cast<size_t>(n);
      else if (errno != EAGAIN) at = in.size();
    }
    if (p[0].revents) {
      char b[8192];
      const ssize_t n = read(from[0], b, sizeof(b));
      if (n <= 0) break;
      if (out.size() < 4 << 20) out.append(b, static_cast<size_t>(n));
    }
  }
  if (in_fd >= 0) close(in_fd);
  close(from[0]);
  if (late) kill(pid, SIGKILL), log::error("%s took too long", argv[0].c_str());
  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
  return late || !WIFEXITED(status) ? -1 : WEXITSTATUS(status) == 127 ? -1 : WEXITSTATUS(status);
}

// Which of these addresses belong to another machine (RFC 5227)? Asks three times, 0.6 s together.
std::set<uint32_t> ask_arp(const std::string& iface, const std::vector<uint32_t>& ips) {
  std::set<uint32_t> found;
  const unsigned index = if_nametoindex(iface.c_str());
  const int fd = socket(AF_PACKET, SOCK_DGRAM | SOCK_CLOEXEC, htons(ETH_P_ARP));
  sockaddr_ll to{}, own{};
  to.sll_family = AF_PACKET, to.sll_protocol = htons(ETH_P_ARP), to.sll_ifindex = static_cast<int>(index), to.sll_halen = 6;
  std::memset(to.sll_addr, 0xFF, 6);
  socklen_t len = sizeof(own);
  if (fd < 0 || !index || bind(fd, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) != 0 || getsockname(fd, reinterpret_cast<sockaddr*>(&own), &len) != 0) {
    if (fd >= 0) close(fd);
    return found;
  }
  for (int round = 0; round < 3; ++round) {
    for (const uint32_t ip : ips) {
      ether_arp a{};
      a.arp_hrd = htons(ARPHRD_ETHER), a.arp_pro = htons(ETH_P_IP), a.arp_hln = 6, a.arp_pln = 4, a.arp_op = htons(ARPOP_REQUEST);
      const uint32_t t = htonl(ip);
      std::memcpy(a.arp_sha, own.sll_addr, 6), std::memcpy(a.arp_tpa, &t, 4);
      (void)!sendto(fd, &a, sizeof(a), 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
    }
    const int64_t until = steady_ms() + 200;
    for (int64_t left = 200; left > 0; left = until - steady_ms()) {
      pollfd p{fd, POLLIN, 0};
      if (poll(&p, 1, static_cast<int>(left)) <= 0) break;
      ether_arp a{};
      if (recv(fd, &a, sizeof(a), 0) < static_cast<ssize_t>(sizeof(a)) || a.arp_pro != htons(ETH_P_IP) || a.arp_pln != 4 || a.arp_hln != 6) continue;
      uint32_t from = 0;
      std::memcpy(&from, a.arp_spa, 4);
      if (std::memcmp(a.arp_sha, own.sll_addr, 6) != 0 && std::find(ips.begin(), ips.end(), ntohl(from)) != ips.end()) found.insert(ntohl(from));
    }
  }
  close(fd);
  return found;
}

// Asks for an address as a new machine would (DHCP DISCOVER) and listens for an offer. It never takes one.
class DhcpSearch {
 public:
  explicit DhcpSearch(Loop& loop) : loop_(loop) {}
  void start(const std::string& iface, std::function<void(Search)> done) {
    if (io_) end({"", 0});
    done_ = std::move(done);
    const unsigned index = if_nametoindex(iface.c_str());
    fd_ = index ? socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, 0) : -1;
    if (fd_ < 0) return finish({std::strerror(index ? errno : ENODEV), 0});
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
      const std::string e = std::strerror(errno);
      close(fd_), fd_ = -1;
      return finish({e, 0});
    }
    std::memcpy(mac_, own.sll_addr, 6);
    asked_ = 0, began_ = steady_ms();
    io_ = loop_.add(fd_, EPOLLIN, [this](uint32_t) { hear(); });
    step();
  }
  // Call it often. Some servers first look for three seconds whether an address is free, so it takes six.
  void step() {
    if (!io_) return;
    const int64_t now = steady_ms();
    if (asked_ < 3 && now - began_ >= asked_ * 2000) ask(), ++asked_;
    if (now - began_ >= 6000) end({"", 0});
  }

 private:
  void finish(const Search& s) {
    if (const auto d = std::move(done_)) done_ = nullptr, d(s);
  }
  void end(const Search& s) {
    loop_.remove(io_);
    io_ = 0, fd_ = -1;
    finish(s);
  }
  void hear() {
    uint8_t f[2048];
    for (ssize_t n; io_ && (n = recv(fd_, f, sizeof(f), 0)) > 0;) {
      const size_t size = static_cast<size_t>(n), ip = 14, bootp = ip + (f[ip] & 15) * 4u + 8;
      if (size < bootp + 240 || f[bootp] != 2 || std::memcmp(f + bootp + 4, &xid_, 4) != 0) continue;
      uint32_t server = get32(f + ip + 12);
      for (size_t at = bootp + 240; at + 1 < size && f[at] != 255; at += f[at] ? 2u + f[at + 1] : 1u)
        if (f[at] == 54 && f[at + 1] == 4 && at + 6 <= size) server = get32(f + at + 2);
      return end({"", server});
    }
  }
  void ask() {
    std::string b;
    b += "\1\1\6", b += '\0';
    b.append(reinterpret_cast<const char*>(&xid_), 4);
    put16(b, 0), put16(b, 0x8000);  // answer to everybody, since we take no address
    b.append(16, '\0');
    b.append(reinterpret_cast<const char*>(mac_), 6);
    b.append(10 + 64 + 128, '\0');
    put32(b, 0x63825363);
    b += "\x35\x01\x01\x37\x03\x01\x03\x06\xFF";
    if (b.size() < 300) b.resize(300, '\0');
    std::string h;  // IPv4
    h += '\x45', h += '\0';
    put16(h, static_cast<uint32_t>(28 + b.size())), put32(h, 0);
    h += '\x40', h += '\x11';
    put16(h, 0), put32(h, 0), put32(h, 0xFFFFFFFF);
    uint32_t sum = 0;
    for (size_t i = 0; i < h.size(); i += 2) sum += get16(reinterpret_cast<const uint8_t*>(h.data()) + i);
    sum = (sum & 0xFFFF) + (sum >> 16), sum = ~((sum & 0xFFFF) + (sum >> 16)) & 0xFFFF;
    h[10] = static_cast<char>(sum >> 8), h[11] = static_cast<char>(sum);
    std::string p(6, '\xFF');
    p.append(reinterpret_cast<const char*>(mac_), 6);
    put16(p, 0x0800);
    p += h;
    put16(p, 68), put16(p, 67), put16(p, static_cast<uint32_t>(8 + b.size())), put16(p, 0);
    p += b;
    (void)!sendto(fd_, p.data(), p.size(), 0, reinterpret_cast<const sockaddr*>(&to_), sizeof(to_));
  }
  Loop& loop_;
  uint64_t io_ = 0;
  int fd_ = -1, asked_ = 0;
  int64_t began_ = 0;
  uint32_t xid_ = 0;
  sockaddr_ll to_{};
  uint8_t mac_[6]{};
  std::function<void(Search)> done_;
};

// Is the internet there? Opens a connection to two well-known addresses and closes it again. Nothing is sent.
class Prober {
 public:
  explicit Prober(Loop& loop) : loop_(loop) {}
  void start(const std::string& iface, std::function<void(int)> done) {
    end(-1);
    done_ = std::move(done), began_ = steady_ms();
    const char* own = std::getenv("ZEROROUTER_PROBE");  // "address:port ...", for the test lab
    std::stringstream list(own ? own : "1.1.1.1:443 9.9.9.9:443");
    for (std::string s; list >> s;) {
      const size_t c = s.find(':');
      sockaddr_in to{};
      to.sin_family = AF_INET, to.sin_port = htons(static_cast<uint16_t>(std::atoi(s.c_str() + c + 1)));
      const int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
      if (fd < 0) continue;
      if (inet_pton(AF_INET, s.substr(0, c).c_str(), &to.sin_addr) != 1 || setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, iface.c_str(), static_cast<socklen_t>(iface.size())) != 0 ||
          (connect(fd, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) != 0 && errno != EINPROGRESS)) {
        close(fd);
        continue;
      }
      if (const uint64_t id = loop_.add(fd, EPOLLOUT, [this, fd](uint32_t) { hear(fd); })) io_[fd] = id;
    }
  }
  void step() {
    if (done_ && (io_.empty() || steady_ms() - began_ > 4000)) end(-1);
  }

 private:
  void hear(int fd) {
    int error = 0;
    socklen_t len = sizeof(error);
    getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len);
    // "Refused" is an answer as well.
    if (!error || error == ECONNREFUSED) return end(static_cast<int>(std::max<int64_t>(1, steady_ms() - began_)));
    loop_.remove(io_[fd]), io_.erase(fd);
  }
  void end(int ms) {
    for (const auto& [fd, id] : io_) loop_.remove(id);
    io_.clear();
    if (const auto d = std::move(done_)) done_ = nullptr, d(ms);
  }
  Loop& loop_;
  std::map<int, uint64_t> io_;
  int64_t began_ = 0;
  std::function<void(int)> done_;
};

bool wake_up(const std::string& iface, const std::string& mac) {
  uint8_t m[6];
  const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0), yes = 1;
  if (fd < 0) return false;
  sockaddr_in to{};
  to.sin_family = AF_INET, to.sin_port = htons(9), to.sin_addr.s_addr = INADDR_BROADCAST;
  std::string b(6, '\xFF');
  bool ok = mac_to_bytes(mac, m) && setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes)) == 0 && setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, iface.c_str(), static_cast<socklen_t>(iface.size())) == 0;
  for (int i = 0; ok && i < 16; ++i) b.append(reinterpret_cast<const char*>(m), 6);
  ok = ok && sendto(fd, b.data(), b.size(), 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == static_cast<ssize_t>(b.size());
  close(fd);
  return ok;
}
// Tailscale's own way in for programs of this device: HTTP over a local socket.
int ask_tailscale(const std::string& method, const std::string& path, const std::string& body, std::string& out) {
  out.clear();
  const char* other = std::getenv("ZEROROUTER_TAILSCALE");
  const std::string where = other && *other ? other : "/run/tailscale/tailscaled.sock";
  sockaddr_un a{};
  a.sun_family = AF_UNIX;
  if (where.size() >= sizeof(a.sun_path)) return 0;
  std::strcpy(a.sun_path, where.c_str());
  const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return 0;
  const timeval wait{2, 0};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait)), setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof(wait));
  const std::string ask = method + " /localapi/v0/" + path + " HTTP/1.0\r\nHost: local-tailscaled.sock\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
  std::string all;
  if (connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) == 0 && send(fd, ask.data(), ask.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(ask.size())) {
    char b[8192];
    for (ssize_t n; all.size() < 1024 * 1024 && (n = recv(fd, b, sizeof(b), 0)) > 0;) all.append(b, static_cast<size_t>(n));
  }
  close(fd);
  const size_t head = all.find("\r\n\r\n");
  if (all.rfind("HTTP/1.", 0) != 0 || head == std::string::npos) return 0;
  out = all.substr(head + 4);
  return std::atoi(all.c_str() + 9);
}

}  // namespace

bool Child::start(const std::vector<std::string>& argv, int fd, bool plain) {
  stop();
  const pid_t parent = getpid(), pid = fork();
  if (pid < 0) return false;
  if (pid == 0) {
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (getppid() != parent) _exit(1);
    if (plain) prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0);
    if (fd == 3) fcntl(3, F_SETFD, 0);
    else if (fd >= 0) dup2(fd, 3);
    exec_child(argv);
  }
  pid_ = pid;
  return true;
}
void Child::stop() {
  if (!running()) return;
  kill(pid_, SIGTERM);
  for (int i = 0; i < 100 && running(); ++i) usleep(20000);
  if (pid_) kill(pid_, SIGKILL), waitpid(pid_, nullptr, 0);
  pid_ = 0;
}
bool Child::running() {
  if (pid_ && waitpid(pid_, nullptr, WNOHANG) != 0) pid_ = 0;
  return pid_ != 0;
}

std::map<uint32_t, Neighbour> parse_arp(const std::string& text) {
  std::map<uint32_t, Neighbour> out;
  std::stringstream ss(text);
  std::string line;
  std::getline(ss, line);
  while (std::getline(ss, line)) {
    std::stringstream l(line);
    std::string ip, type, flags, mac, mask, iface;
    uint32_t v = 0;
    if (!(l >> ip >> type >> flags >> mac >> mask >> iface) || !ip_from_text(ip, v)) continue;
    if (!(std::strtoul(flags.c_str(), nullptr, 16) & 2) || mac == "00:00:00:00:00:00") continue;
    out[v] = {lower(mac), iface};
  }
  return out;
}

uint32_t parse_gateway(const std::string& text, const std::string& iface) {
  std::stringstream ss(text);
  std::string line;
  std::getline(ss, line);
  uint32_t best = 0;
  unsigned long metric = ULONG_MAX;
  while (std::getline(ss, line)) {
    std::stringstream l(line);
    std::string name, to, via, flags, ref, use, m, mask;
    if (!(l >> name >> to >> via >> flags >> ref >> use >> m >> mask) || name != iface || to != "00000000" || mask != "00000000") continue;
    const auto gw = ntohl(static_cast<uint32_t>(std::strtoul(via.c_str(), nullptr, 16)));
    if (gw && std::strtoul(m.c_str(), nullptr, 10) < metric) metric = std::strtoul(m.c_str(), nullptr, 10), best = gw;
  }
  return best;
}

namespace {
// Whether the kernel has a Wi-Fi driver for this USB device ("v0CF3p9271"), by the lists that depmod wrote.
bool wifi_driver(const std::string& modules, const std::string& id) {
  std::ifstream aliases(modules + "/modules.alias");
  const std::string start = "alias usb:" + id;
  std::set<std::string> drivers;
  for (std::string l; std::getline(aliases, l);) if (l.compare(0, start.size(), start) == 0) drivers.insert(l.substr(l.rfind(' ') + 1));
  if (drivers.empty()) return false;
  std::ifstream files(modules + "/modules.dep");
  for (std::string l; std::getline(files, l);) {
    l.erase(std::min(l.find(':'), l.size()));
    if (l.find("/net/wireless/") == std::string::npos) continue;
    std::string name = l.substr(l.rfind('/') + 1);
    name.erase(std::min(name.find(".ko"), name.size()));
    std::replace(name.begin(), name.end(), '-', '_');
    if (drivers.count(name)) return true;
  }
  return false;
}
std::vector<std::string> names_in(const std::string& dir) {
  std::vector<std::string> out;
  if (DIR* d = opendir(dir.c_str())) {
    while (const dirent* e = readdir(d)) if (e->d_name[0] != '.') out.emplace_back(e->d_name);
    closedir(d);
  }
  return out;
}
}  // namespace

std::vector<Asleep> AsleepSearch::step(int64_t now) {
  std::vector<Asleep> out;
  if (now >= next_) {
    next_ = now + 2000;
    for (const auto& place : names_in(usb_)) {
      const std::string dir = usb_ + "/" + place;
      if (place.find(':') != std::string::npos || !exists(dir + "/idVendor")) continue;
      std::string id = "v" + line_of(dir + "/idVendor") + "p" + line_of(dir + "/idProduct");
      for (char& c : id) if (c != 'v' && c != 'p') c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      bool works = false, input = false;
      for (const auto& part : names_in(dir)) {
        if (part.compare(0, place.size() + 1, place + ":") != 0) continue;
        works = works || exists(dir + "/" + part + "/net"), input = input || line_of(dir + "/" + part + "/bInterfaceClass") == "03";
      }
      if (works) {
        seen_.erase(place);
        continue;
      }
      Seen& s = seen_[place];
      if (s.id != id) {
        s = {id, "", wifi_driver(modules_, id), false, now, now};
        for (const char c : line_of(dir + "/product")) if (c >= ' ' && c <= '~' && s.name.size() < 24) s.name += c;
        const std::string text = lower(s.name);
        s.wifi = s.driver || (!input && std::any_of(std::begin(kWifiWords), std::end(kWifiWords), [&](const char* w) { return text.find(w) != std::string::npos; }));
        if (s.name.empty()) s.name = "USB Wi-Fi";
      }
      s.last = now;
    }
    // One that keeps dropping off the bus is gone for a moment each time.
    for (auto it = seen_.begin(); it != seen_.end();) it = now - it->second.last > 8000 ? seen_.erase(it) : std::next(it);
  }
  for (const auto& [place, s] : seen_) if (s.wifi && now - s.since >= 10000) out.push_back({s.name, s.driver});
  return out;
}

Env system_env(Loop& loop) {
  Env e;
  const auto search = std::make_shared<DhcpSearch>(loop);
  const auto prober = std::make_shared<Prober>(loop);
  e.ports = [search, prober] { return search->step(), prober->step(), read_ports(); };
  utsname kernel{};
  uname(&kernel);
  e.asleep = [found = std::make_shared<AsleepSearch>("/sys/bus/usb/devices", std::string("/lib/modules/") + kernel.release)] { return found->step(steady_ms()); };
  e.probe = [prober](const std::string& i, std::function<void(int)> done) { prober->start(i, std::move(done)); };
  e.wake = wake_up;
  e.tailscale = ask_tailscale;
  e.address = read_address;
  e.gateway = [](const std::string& i) { return i.empty() ? 0 : parse_gateway(read_file("/proc/net/route"), i); };
  e.neighbours = [] { return parse_arp(read_file("/proc/net/arp")); };
  e.counters = [](const std::string& i) {
    const std::string d = "/sys/class/net/" + i + "/statistics/";
    return Counters{std::strtoull(read_file(d + "rx_bytes").c_str(), nullptr, 10), std::strtoull(read_file(d + "tx_bytes").c_str(), nullptr, 10)};
  };
  e.run = run_program;
  e.read = line_of;
  e.write = [](const std::string& path, const std::string& text) {
    std::ofstream f(path);
    f << text;
    f.flush();
    return f.good();
  };
  e.search_dhcp = [search](const std::string& i, std::function<void(Search)> done) { search->start(i, std::move(done)); };
  e.taken = ask_arp;
  e.now_ms = steady_ms;
  e.unix_time = [] { return static_cast<int64_t>(std::time(nullptr)); };
  return e;
}

}  // namespace zerorouter::net
