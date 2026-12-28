#include "cap/tap.h"

#include <fcntl.h>
#include <linux/if_bridge.h>
#include <linux/sockios.h>
#include <net/if.h>
#include <netinet/in.h>
#include <pcap/pcap.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include <nlohmann/json.hpp>

#include "core/log.h"

namespace fs = std::filesystem;

namespace zeroshark::cap {

namespace {

constexpr const char* kStateFile = "tap-state.json";
// Link-local groups 01-80-C2-00-00-0X the bridge may forward: all but 00 (STP: forwarded anyway
// while STP is off), 01 (pause: the network chip eats it) and 02 (LACP: the kernel never allows it).
constexpr const char* kGroupFwdMask = "0xfff8";
// More broadcast/multicast frames per second than this on both ports for 3 s means a loop.
constexpr uint64_t kStormPerSecond = 4000;

int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string sys(const std::string& port, const std::string& file) { return "/sys/class/net/" + port + "/" + file; }

std::string trim(std::string s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
  return s;
}

std::string err_text(const char* what, int e) { return std::string(what) + ": " + std::strerror(e); }

int ctl_socket() { return ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0); }

// Runs a program (no shell) and returns its exit code, or -1 when it could not run.
int run_program(const std::vector<std::string>& argv, std::string* out = nullptr) {
  int pipefd[2] = {-1, -1};
  if (out && ::pipe2(pipefd, O_CLOEXEC) != 0) return -1;
  const pid_t pid = ::fork();
  if (pid < 0) return -1;
  if (pid == 0) {
    const int devnull = ::open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      ::dup2(devnull, STDIN_FILENO);
      if (!out) ::dup2(devnull, STDOUT_FILENO);
      ::dup2(devnull, STDERR_FILENO);
    }
    if (out) ::dup2(pipefd[1], STDOUT_FILENO);
    std::vector<char*> args;
    for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    ::execvp(args[0], args.data());
    ::_exit(127);
  }
  if (out) {
    ::close(pipefd[1]);
    char buf[512];
    ssize_t n;
    while ((n = ::read(pipefd[0], buf, sizeof buf)) > 0) out->append(buf, static_cast<size_t>(n));
    ::close(pipefd[0]);
  }
  int status = 0;
  if (::waitpid(pid, &status, 0) < 0) return -1;
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

bool has_program(const char* name) {
  const char* path = std::getenv("PATH");
  std::stringstream ss(path ? path : "/usr/bin:/bin");
  std::string dir;
  while (std::getline(ss, dir, ':'))
    if (!dir.empty() && ::access((dir + "/" + name).c_str(), X_OK) == 0) return true;
  return false;
}

std::string mac_lower(std::string m) {
  std::transform(m.begin(), m.end(), m.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return m;
}

// ---------- emergency restore (crash handler) ----------
// Copies kept in plain arrays so the signal handler needs no allocation or locks.
struct Emergency {
  char bridge[IFNAMSIZ] = {};
  int port_index[2] = {0, 0};
  std::atomic<bool> armed{false};
};
Emergency g_emergency;

void arm_emergency(const std::string& br, const std::string& a, const std::string& b) {
  std::strncpy(g_emergency.bridge, br.c_str(), IFNAMSIZ - 1);
  g_emergency.port_index[0] = static_cast<int>(::if_nametoindex(a.c_str()));
  g_emergency.port_index[1] = static_cast<int>(::if_nametoindex(b.c_str()));
  g_emergency.armed = true;
}

}  // namespace

// ---------- ports ----------

std::string TapPort::kind_label() const {
  if (virt) return "virtual";
  if (builtin) return "built-in";
  return usb ? "USB adapter" : "Ethernet";
}

std::string TapPort::link_label() const {
  if (!carrier) return "no cable";
  if (speed_mbps >= 1000) return std::to_string(speed_mbps / 1000) + " Gb/s";
  if (speed_mbps > 0) return std::to_string(speed_mbps) + " Mb/s";
  return "link";
}

std::string TapPort::label() const { return name + "  " + kind_label() + "  " + link_label(); }

std::vector<TapPort> list_tap_ports(const std::string& sysfs, const std::string& route, bool allow_virtual) {
  std::set<std::string> default_ports;
  {
    std::ifstream in(route);
    std::string line;
    std::getline(in, line);  // header
    while (std::getline(in, line)) {
      std::istringstream ls(line);
      std::string ifn, dest, gw, flags, refcnt, use, metric, mask;
      if (ls >> ifn >> dest >> gw >> flags >> refcnt >> use >> metric >> mask && dest == "00000000" && mask == "00000000")
        default_ports.insert(ifn);
    }
  }
  std::vector<TapPort> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(sysfs, ec)) {
    const std::string n = e.path().filename().string();
    const std::string base = sysfs + "/" + n;
    if (n == kTapBridge || n == "lo") continue;
    if (tapsys::read_file(base + "/type") != "1") continue;  // ARPHRD_ETHER only
    if (fs::exists(base + "/wireless") || fs::exists(base + "/phy80211") || fs::exists(base + "/bridge") ||
        fs::exists(base + "/bonding") || fs::exists(base + "/tun_flags"))
      continue;
    TapPort p;
    p.name = n;
    p.virt = !fs::exists(base + "/device");
    // veth, dummy, docker0 ports, ...: never, except in test mode, which offers only veth pairs.
    if (p.virt != allow_virtual) continue;
    // A veth port's iflink is its peer; ifb, dummy and the like point at themselves.
    if (p.virt && tapsys::read_file(base + "/iflink") == tapsys::read_file(base + "/ifindex")) continue;
    p.mac = mac_lower(tapsys::read_file(base + "/address"));
    const std::string flags = tapsys::read_file(base + "/flags");
    p.up = !flags.empty() && (std::stoul(flags, nullptr, 16) & IFF_UP);
    p.carrier = tapsys::read_file(base + "/carrier") == "1";
    const std::string speed = tapsys::read_file(base + "/speed");
    if (!speed.empty() && speed[0] != '-') p.speed_mbps = std::atoi(speed.c_str());
    p.default_route = default_ports.count(n) > 0;
    std::error_code ec2;
    if (!p.virt) {
      const fs::path dev = fs::canonical(base + "/device", ec2);
      p.driver = fs::read_symlink(base + "/device/driver", ec2).filename().string();
      if (dev.string().find("/usb") != std::string::npos) {
        p.usb = true;
        // device -> the USB interface ("1-1.2:1.0"); its parent is the USB device ("1-1.2").
        const fs::path usbdev = dev.parent_path();
        p.usb_path = usbdev.filename().string();
        p.product = tapsys::read_file((usbdev / "product").string());
        p.maker = tapsys::read_file((usbdev / "manufacturer").string());
      }
      p.builtin = !p.usb || p.maker.find("CoreChips") != std::string::npos || p.usb_path == "1-1.1";
    }
    const fs::path master = fs::read_symlink(base + "/master", ec2);
    if (!ec2) p.master = master.filename().string();
    out.push_back(std::move(p));
  }
  // Addresses: SIOCGIFADDR gives the primary one, which is enough to warn.
  const int fd = ctl_socket();
  for (auto& p : out) {
    ifreq r{};
    std::strncpy(r.ifr_name, p.name.c_str(), IFNAMSIZ - 1);
    if (fd >= 0 && ::ioctl(fd, SIOCGIFADDR, &r) == 0) {
      char b[INET_ADDRSTRLEN] = {};
      const auto* sin = reinterpret_cast<sockaddr_in*>(&r.ifr_addr);
      const uint8_t* a = reinterpret_cast<const uint8_t*>(&sin->sin_addr);
      std::snprintf(b, sizeof b, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
      p.ipv4.emplace_back(b);
    }
  }
  if (fd >= 0) ::close(fd);
  std::sort(out.begin(), out.end(), [](const TapPort& x, const TapPort& y) {
    if (x.builtin != y.builtin) return x.builtin;
    return x.name < y.name;
  });
  return out;
}

void default_tap_pair(const std::vector<TapPort>& ports, std::string& a, std::string& b) {
  a.clear();
  b.clear();
  // Never offer the port the Zero's own connection uses, unless there is nothing else.
  std::vector<const TapPort*> c;
  for (const auto& p : ports)
    if (!p.default_route) c.push_back(&p);
  for (const auto& p : ports)
    if (p.default_route) c.push_back(&p);
  for (const TapPort* p : c)
    if (p->builtin) {
      a = p->name;
      break;
    }
  if (a.empty() && !c.empty() && !c.front()->default_route) a = c.front()->name;  // no built-in port: the first one
  for (int pass = 0; pass < 2 && b.empty(); ++pass)
    for (const TapPort* p : c)
      if (p->name != a && !p->builtin && !p->default_route && (pass == 1 || p->carrier)) {
        b = p->name;
        break;
      }
  for (const TapPort* p : c) {
    if (a.empty() && p->name != b) a = p->name;
    else if (b.empty() && p->name != a) b = p->name;
  }
}

std::vector<std::string> tap_pair_warnings(const std::vector<TapPort>& ports, const std::string& a, const std::string& b) {
  std::vector<std::string> w;
  if (a.empty() || b.empty()) {
    w.push_back("The tap needs two Ethernet ports: plug in a USB Ethernet adapter");
    return w;
  }
  if (a == b) w.push_back("Pick two different ports");
  for (const std::string& n : {a, b}) {
    const auto it = std::find_if(ports.begin(), ports.end(), [&](const TapPort& p) { return p.name == n; });
    if (it == ports.end()) {
      w.push_back(n + " is not there (unplugged?)");
      continue;
    }
    if (it->default_route) w.push_back(n + " carries the Zero's network connection; the tap takes it over");
    if (!it->master.empty() && it->master != kTapBridge) w.push_back(n + " is already in bridge " + it->master);
    if (!it->carrier) w.push_back(n + " has no cable or link yet");
  }
  return w;
}

PortCheck judge_ports(const std::vector<std::string>& seen_a, const std::vector<std::string>& seen_b,
                      const std::string& own_a, const std::string& own_b) {
  PortCheck c;
  c.frames_a = static_cast<int>(seen_a.size());
  c.frames_b = static_cast<int>(seen_b.size());
  const std::string oa = mac_lower(own_a), ob = mac_lower(own_b);
  std::set<std::string> sa, sb;
  for (const auto& m : seen_a) sa.insert(mac_lower(m));
  for (const auto& m : seen_b) sb.insert(mac_lower(m));
  if ((!ob.empty() && sa.count(ob)) || (!oa.empty() && sb.count(oa))) {
    c.looped = true;
    c.detail = sa.count(ob) ? ob : oa;
    return c;
  }
  for (const auto& m : sa) {
    if (m == oa || m == ob) continue;
    if (sb.count(m)) {
      c.same_network = true;
      c.detail = m;
      break;
    }
  }
  return c;
}

// ---------- bridge plumbing ----------

namespace tapsys {

std::string read_file(const std::string& path) {
  std::ifstream in(path);
  std::string s;
  std::getline(in, s);
  return trim(s);
}

std::string write_file(const std::string& path, const std::string& value) {
  const int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
  if (fd < 0) return err_text(path.c_str(), errno);
  const ssize_t n = ::write(fd, value.data(), value.size());
  const int e = errno;
  ::close(fd);
  return n == static_cast<ssize_t>(value.size()) ? "" : err_text(path.c_str(), e);
}

bool is_up(const std::string& ifname) {
  const std::string f = read_file(sys(ifname, "flags"));
  return !f.empty() && (std::stoul(f, nullptr, 16) & IFF_UP);
}

std::string set_up(const std::string& ifname, bool up) {
  const int fd = ctl_socket();
  if (fd < 0) return err_text("socket", errno);
  ifreq r{};
  std::strncpy(r.ifr_name, ifname.c_str(), IFNAMSIZ - 1);
  std::string e;
  if (::ioctl(fd, SIOCGIFFLAGS, &r) != 0) {
    e = err_text(ifname.c_str(), errno);
  } else {
    r.ifr_flags = static_cast<short>(up ? (r.ifr_flags | IFF_UP) : (r.ifr_flags & ~IFF_UP));
    if (::ioctl(fd, SIOCSIFFLAGS, &r) != 0) e = err_text(ifname.c_str(), errno);
  }
  ::close(fd);
  return e;
}

std::string flush_ipv4(const std::string& ifname) {
  const int fd = ctl_socket();
  if (fd < 0) return err_text("socket", errno);
  std::string e;
  // Setting the address to 0.0.0.0 deletes the primary one; secondaries move up, so repeat.
  for (int i = 0; i < 16; ++i) {
    ifreq r{};
    std::strncpy(r.ifr_name, ifname.c_str(), IFNAMSIZ - 1);
    if (::ioctl(fd, SIOCGIFADDR, &r) != 0) break;  // none left
    auto* sin = reinterpret_cast<sockaddr_in*>(&r.ifr_addr);
    sin->sin_family = AF_INET;
    sin->sin_addr.s_addr = 0;
    if (::ioctl(fd, SIOCSIFADDR, &r) != 0) {
      e = err_text(ifname.c_str(), errno);
      break;
    }
  }
  ::close(fd);
  return e;
}

std::string add_bridge(const std::string& br) {
  const int fd = ctl_socket();
  if (fd < 0) return err_text("socket", errno);
  char name[IFNAMSIZ] = {};
  std::strncpy(name, br.c_str(), IFNAMSIZ - 1);
  const int rc = ::ioctl(fd, SIOCBRADDBR, name);
  const int e = errno;
  ::close(fd);
  if (rc == 0) return "";
  if (e == EPERM) return "not allowed to create a bridge (the app needs cap_net_admin; reinstall it)";
  return err_text(br.c_str(), e);
}

std::string del_bridge(const std::string& br) {
  if (!fs::exists("/sys/class/net/" + br)) return "";
  set_up(br, false);
  const int fd = ctl_socket();
  if (fd < 0) return err_text("socket", errno);
  char name[IFNAMSIZ] = {};
  std::strncpy(name, br.c_str(), IFNAMSIZ - 1);
  const int rc = ::ioctl(fd, SIOCBRDELBR, name);
  const int e = errno;
  ::close(fd);
  return rc == 0 ? "" : err_text(br.c_str(), e);
}

static std::string port_ioctl(const std::string& br, const std::string& port, unsigned long req) {
  const unsigned idx = ::if_nametoindex(port.c_str());
  if (!idx) return port + " is not there";
  const int fd = ctl_socket();
  if (fd < 0) return err_text("socket", errno);
  ifreq r{};
  std::strncpy(r.ifr_name, br.c_str(), IFNAMSIZ - 1);
  r.ifr_ifindex = static_cast<int>(idx);
  const int rc = ::ioctl(fd, req, &r);
  const int e = errno;
  ::close(fd);
  return rc == 0 ? "" : err_text(port.c_str(), e);
}

std::string add_port(const std::string& br, const std::string& port) { return port_ioctl(br, port, SIOCBRADDIF); }
std::string del_port(const std::string& br, const std::string& port) { return port_ioctl(br, port, SIOCBRDELIF); }

bool nm_managed(const std::string& port) {
  if (!has_program("nmcli")) return false;
  std::string out;
  if (run_program({"nmcli", "-g", "GENERAL.STATE", "device", "show", port}, &out) != 0) return false;
  return out.find("unmanaged") == std::string::npos && !trim(out).empty();
}

std::string nm_set_managed(const std::string& port, bool managed) {
  if (!has_program("nmcli")) return "";
  const int rc = run_program({"nmcli", "device", "set", port, "managed", managed ? "yes" : "no"});
  return rc == 0 ? "" : "NetworkManager did not let go of " + port + " (nmcli exit " + std::to_string(rc) + ")";
}

}  // namespace tapsys

// ---------- the tap ----------

Tap::~Tap() { stop(); }

void Tap::set_state_dir(const std::string& dir) { dir_ = dir; }

bool Tap::busy() const {
  const Phase p = phase_.load();
  return p == Phase::Preparing || p == Phase::Checking || p == Phase::Running;
}

std::string Tap::start(const std::string& a, const std::string& b, int check_ms) {
  if (busy()) return "The tap is already running";
  if (a.empty() || b.empty() || a == b) return "Pick two different ports";
  if (worker_.joinable()) worker_.join();
  {
    std::lock_guard<std::mutex> l(mu_);
    st_ = Status{};
    st_.phase = Phase::Preparing;
    st_.a = a;
    st_.b = b;
  }
  cancel_ = false;
  phase_ = Phase::Preparing;
  worker_ = std::thread([this, a, b, check_ms] { run(a, b, check_ms); });
  return "";
}

void Tap::fail(const std::string& e) {
  {
    std::lock_guard<std::mutex> l(mu_);
    st_.error = e;
    st_.phase = Phase::Failed;
  }
  phase_ = Phase::Failed;
  log::warn("tap: %s", e.c_str());
}

void Tap::run(std::string a, std::string b, int check_ms) {
  using namespace tapsys;
  // 1. Write down what the ports look like now, before touching anything.
  nlohmann::json state;
  state["bridge"] = kTapBridge;
  state["ports"] = nlohmann::json::array();
  for (const std::string& p : {a, b}) {
    nlohmann::json j;
    j["name"] = p;
    j["up"] = is_up(p);
    j["disable_ipv6"] = read_file("/proc/sys/net/ipv6/conf/" + p + "/disable_ipv6");
    j["nm_managed"] = nm_managed(p);
    state["ports"].push_back(j);
  }
  const std::string state_path = dir_ + "/" + kStateFile;
  {
    std::ofstream out(state_path, std::ios::trunc);
    out << state.dump(2);
    if (!out) {
      fail("Could not write " + state_path);
      return;
    }
  }
  arm_emergency(kTapBridge, a, b);
  std::vector<std::string> warnings;

  // 2. Make both ports silent: NetworkManager lets go (no DHCP), no IPv4 address, no IPv6.
  for (const auto& j : state["ports"]) {
    const std::string p = j["name"];
    if (j["nm_managed"].get<bool>()) {
      if (std::string e = nm_set_managed(p, false); !e.empty()) warnings.push_back(e);
    }
    write_file("/proc/sys/net/ipv6/conf/" + p + "/disable_ipv6", "1");
    flush_ipv4(p);
    if (std::string e = set_up(p, true); !e.empty()) {
      fail("Could not switch on " + p + ": " + e);
      stop();
      return;
    }
  }
  {
    std::lock_guard<std::mutex> l(mu_);
    st_.warnings = warnings;
    st_.phase = Phase::Checking;
  }
  phase_ = Phase::Checking;

  // 3. Listen on both ports: a loop or a shared network must not be bridged.
  if (check_ms > 0) {
    char err[PCAP_ERRBUF_SIZE] = {};
    pcap_t* h[2] = {pcap_create(a.c_str(), err), pcap_create(b.c_str(), err)};
    std::vector<std::string> seen[2];
    bool ok = h[0] && h[1];
    for (pcap_t* x : h) {
      if (!x) continue;
      pcap_set_snaplen(x, 64);
      pcap_set_promisc(x, 1);
      pcap_set_immediate_mode(x, 1);
      pcap_set_timeout(x, 50);
      if (pcap_activate(x) < 0) ok = false;
      else pcap_setnonblock(x, 1, err);
    }
    if (ok) {
      const int64_t until = now_ms() + check_ms;
      while (now_ms() < until && !cancel_) {
        for (int i = 0; i < 2; ++i) {
          pcap_pkthdr* hdr;
          const u_char* data;
          int n = 0;
          while (n++ < 256 && pcap_next_ex(h[i], &hdr, &data) == 1) {
            if (hdr->caplen < 12) continue;
            char m[18];
            std::snprintf(m, sizeof m, "%02x:%02x:%02x:%02x:%02x:%02x", data[6], data[7], data[8], data[9], data[10], data[11]);
            if (seen[i].size() < 4096) seen[i].emplace_back(m);
          }
        }
        ::usleep(20000);
      }
    } else {
      warnings.push_back("Could not listen on the ports first, so a loop was not checked");
    }
    for (pcap_t* x : h)
      if (x) pcap_close(x);
    const PortCheck c = judge_ports(seen[0], seen[1], read_file(sys(a, "address")), read_file(sys(b, "address")));
    {
      std::lock_guard<std::mutex> l(mu_);
      st_.check = c;
      st_.warnings = warnings;
    }
    if (cancel_) {
      stop();
      return;
    }
    if (c.looped || c.same_network) {
      fail(c.looped ? a + " and " + b + " are plugged into each other. Connect each port to a different device."
                    : a + " and " + b + " both see " + c.detail + ": they are on the same network, and joining them "
                      "would make a loop. Put the Zero between two devices instead.");
      stop();
      return;
    }
  }

  if (cancel_) {
    stop();
    return;
  }
  // 4. The bridge: no STP, no multicast snooping, no netfilter, no IPv6, link-local groups forwarded.
  const std::string br = kTapBridge;
  if (fs::exists("/sys/class/net/" + br)) del_bridge(br);
  if (std::string e = add_bridge(br); !e.empty()) {
    fail("Could not create the tap: " + e);
    stop();
    return;
  }
  write_file("/proc/sys/net/ipv6/conf/" + br + "/disable_ipv6", "1");
  write_file(sys(br, "bridge/stp_state"), "0");
  write_file(sys(br, "bridge/forward_delay"), "0");
  write_file(sys(br, "bridge/multicast_snooping"), "0");
  if (std::string e = write_file(sys(br, "bridge/group_fwd_mask"), kGroupFwdMask); !e.empty())
    warnings.push_back("LLDP and other link-local frames may not pass (" + e + ")");
  for (const char* nf : {"nf_call_iptables", "nf_call_ip6tables", "nf_call_arptables"})
    if (fs::exists(sys(br, std::string("bridge/") + nf))) write_file(sys(br, std::string("bridge/") + nf), "0");
  for (const std::string& p : {a, b}) {
    if (std::string e = add_port(br, p); !e.empty()) {
      fail("Could not add " + p + " to the tap: " + e);
      stop();
      return;
    }
  }
  flush_ipv4(br);
  if (std::string e = set_up(br, true); !e.empty()) {
    fail("Could not switch on the tap: " + e);
    stop();
    return;
  }
  storm_seconds_ = 0;
  {
    std::lock_guard<std::mutex> l(mu_);
    base_a_ = last_a_ = read_side(a);
    base_b_ = last_b_ = read_side(b);
    st_.warnings = warnings;
    st_.phase = Phase::Running;
    st_.started_ms = now_ms();
  }
  phase_ = Phase::Running;
  log::info("tap: %s <-> %s running", a.c_str(), b.c_str());
}

Tap::Side Tap::read_side(const std::string& port) const {
  Side s;
  const auto num = [&](const char* f) {
    const std::string v = tapsys::read_file(sys(port, std::string("statistics/") + f));
    return v.empty() ? 0ULL : std::stoull(v);
  };
  s.rx_packets = num("rx_packets");
  s.rx_bytes = num("rx_bytes");
  s.tx_packets = num("tx_packets");
  s.tx_bytes = num("tx_bytes");
  s.dropped = num("rx_dropped") + num("tx_dropped");
  s.rx_multicast = num("multicast");
  return s;
}

Tap::Status Tap::status() const {
  std::lock_guard<std::mutex> l(mu_);
  Status s = st_;
  s.phase = phase_.load();
  if (s.phase == Phase::Running) {
    const auto diff = [](const Side& now, const Side& base) {
      Side d;
      d.rx_packets = now.rx_packets - std::min(now.rx_packets, base.rx_packets);
      d.rx_bytes = now.rx_bytes - std::min(now.rx_bytes, base.rx_bytes);
      d.tx_packets = now.tx_packets - std::min(now.tx_packets, base.tx_packets);
      d.tx_bytes = now.tx_bytes - std::min(now.tx_bytes, base.tx_bytes);
      d.dropped = now.dropped - std::min(now.dropped, base.dropped);
      d.rx_multicast = now.rx_multicast - std::min(now.rx_multicast, base.rx_multicast);
      return d;
    };
    s.running_s = (now_ms() - s.started_ms) / 1000;
    s.side_a = diff(last_a_, base_a_);
    s.side_b = diff(last_b_, base_b_);
  }
  return s;
}

std::string Tap::guard() {
  if (phase_.load() != Phase::Running) return "";
  std::string a, b;
  {
    std::lock_guard<std::mutex> l(mu_);
    a = st_.a;
    b = st_.b;
  }
  for (const std::string& p : {a, b}) {
    std::error_code ec;
    const fs::path master = fs::read_symlink("/sys/class/net/" + p + "/master", ec);
    if (ec || master.filename().string() != kTapBridge) {
      const std::string e = p + " was unplugged or left the tap, so the tap stopped";
      stop();
      fail(e);
      return e;
    }
  }
  // NetworkManager (or anything else) may give a port or the bridge an address again.
  for (const std::string& p : {a, b, std::string(kTapBridge)}) {
    tapsys::flush_ipv4(p);
    if (tapsys::read_file("/proc/sys/net/ipv6/conf/" + p + "/disable_ipv6") == "0")
      tapsys::write_file("/proc/sys/net/ipv6/conf/" + p + "/disable_ipv6", "1");
  }
  const Side na = read_side(a), nb = read_side(b);
  const uint64_t ma = na.rx_multicast - std::min(na.rx_multicast, last_a_.rx_multicast);
  const uint64_t mb = nb.rx_multicast - std::min(nb.rx_multicast, last_b_.rx_multicast);
  {
    std::lock_guard<std::mutex> l(mu_);
    last_a_ = na;
    last_b_ = nb;
  }
  storm_seconds_ = (ma > kStormPerSecond && mb > kStormPerSecond) ? storm_seconds_ + 1 : 0;
  if (storm_seconds_ >= 3) {
    const std::string e = "Broadcast storm on both ports: " + a + " and " + b +
                          " seem to lead to the same network (a loop), so the tap stopped";
    stop();
    fail(e);
    return e;
  }
  return "";
}

void Tap::stop() {
  cancel_ = true;
  if (worker_.joinable() && worker_.get_id() != std::this_thread::get_id()) worker_.join();
  if (dir_.empty()) return;
  if (!fs::exists(dir_ + "/" + kStateFile)) {
    if (phase_.load() != Phase::Failed) phase_ = Phase::Idle;
    return;
  }
  const std::string done = recover(dir_);
  if (!done.empty()) log::info("tap stopped: %s", done.c_str());
  g_emergency.armed = false;
  if (phase_.load() != Phase::Failed) phase_ = Phase::Idle;
  std::lock_guard<std::mutex> l(mu_);
  if (st_.phase != Phase::Failed) st_.phase = phase_.load();
}

std::string Tap::recover(const std::string& dir) {
  using namespace tapsys;
  const std::string path = dir + "/" + kStateFile;
  std::ifstream in(path);
  if (!in) return "";
  nlohmann::json state = nlohmann::json::parse(in, nullptr, false);
  in.close();
  std::vector<std::string> done;
  const std::string br = state.is_object() ? state.value("bridge", std::string(kTapBridge)) : std::string(kTapBridge);
  if (state.is_object() && state.contains("ports") && state["ports"].is_array()) {
    for (const auto& j : state["ports"]) {
      const std::string p = j.value("name", std::string());
      if (p.empty() || !fs::exists("/sys/class/net/" + p)) continue;
      del_port(br, p);
    }
  }
  if (fs::exists("/sys/class/net/" + br)) {
    del_bridge(br);
    done.push_back("removed " + br);
  }
  if (state.is_object() && state.contains("ports") && state["ports"].is_array()) {
    for (const auto& j : state["ports"]) {
      const std::string p = j.value("name", std::string());
      if (p.empty() || !fs::exists("/sys/class/net/" + p)) continue;
      const std::string v6 = j.value("disable_ipv6", std::string());
      if (!v6.empty()) write_file("/proc/sys/net/ipv6/conf/" + p + "/disable_ipv6", v6);
      set_up(p, j.value("up", true));
      if (j.value("nm_managed", false)) nm_set_managed(p, true);
      done.push_back("restored " + p);
    }
  }
  std::error_code ec;
  fs::remove(path, ec);
  std::string s;
  for (const auto& d : done) s += (s.empty() ? "" : ", ") + d;
  return s;
}

void Tap::emergency_restore() {
  if (!g_emergency.armed.load()) return;
  const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return;
  for (const int idx : g_emergency.port_index) {
    if (idx <= 0) continue;
    ifreq r{};
    std::memcpy(r.ifr_name, g_emergency.bridge, IFNAMSIZ);
    r.ifr_ifindex = idx;
    ::ioctl(fd, SIOCBRDELIF, &r);
  }
  ifreq r{};
  std::memcpy(r.ifr_name, g_emergency.bridge, IFNAMSIZ);
  if (::ioctl(fd, SIOCGIFFLAGS, &r) == 0) {
    r.ifr_flags = static_cast<short>(r.ifr_flags & ~IFF_UP);
    ::ioctl(fd, SIOCSIFFLAGS, &r);
  }
  ::ioctl(fd, SIOCBRDELBR, g_emergency.bridge);
  ::close(fd);
}

}  // namespace zeroshark::cap
