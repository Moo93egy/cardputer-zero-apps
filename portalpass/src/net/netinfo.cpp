#include "net/netinfo.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace portalpass::net {
namespace {

std::vector<std::string> lines_of(const std::string& s) {
  std::vector<std::string> out;
  std::stringstream ss(s);
  std::string l;
  while (std::getline(ss, l)) if (!l.empty()) out.push_back(l);
  return out;
}

bool starts(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }

std::string nmcli(std::vector<std::string> args, int* code = nullptr) {
  args.insert(args.begin(), "nmcli");
  std::string out;
  const int rc = run_program(args, out);
  if (code) *code = rc;
  return rc == 0 ? out : "";
}

std::string default_route_interface() {
  std::ifstream f("/proc/net/route");
  std::string line, best;
  long best_metric = -1;
  std::getline(f, line);
  while (std::getline(f, line)) {
    std::stringstream ss(line);
    std::string ifname, dest, gw, flags, ref, use, metric;
    ss >> ifname >> dest >> gw >> flags >> ref >> use >> metric;
    if (dest != "00000000") continue;
    const long m = std::atol(metric.c_str());
    if (best_metric < 0 || m < best_metric) best = ifname, best_metric = m;
  }
  return best;
}

}  // namespace

int run_program(const std::vector<std::string>& args, std::string& out, int timeout_ms) {
  int fds[2];
  if (::pipe2(fds, O_CLOEXEC) != 0) return -1;
  std::vector<char*> argv;
  for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  // The environment is built before fork: a threaded program must not allocate in the child.
  std::vector<std::string> env = {"LC_ALL=C"};
  for (const char* k : {"PATH", "HOME", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS", "XDG_SESSION_ID"}) {
    if (const char* v = std::getenv(k)) env.push_back(std::string(k) + "=" + v);
  }
  std::vector<char*> envp;
  for (auto& e : env) envp.push_back(e.data());
  envp.push_back(nullptr);
  const pid_t pid = ::fork();
  if (pid < 0) {
    ::close(fds[0]);
    ::close(fds[1]);
    return -1;
  }
  if (pid == 0) {
    const int null = ::open("/dev/null", O_RDWR);
    ::dup2(null, 0);
    ::dup2(fds[1], 1);
    ::dup2(fds[1], 2);
    ::execvpe(argv[0], argv.data(), envp.data());
    ::_exit(127);
  }
  ::close(fds[1]);
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  bool late = false;
  char buf[4096];
  for (;;) {
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()).count();
    pollfd p{fds[0], POLLIN, 0};
    if (left <= 0 || ::poll(&p, 1, static_cast<int>(left)) <= 0) {
      late = true;
      break;
    }
    const ssize_t n = ::read(fds[0], buf, sizeof(buf));
    if (n <= 0) break;
    if (out.size() < 256 * 1024) out.append(buf, static_cast<size_t>(n));
  }
  ::close(fds[0]);
  if (late) ::kill(pid, SIGKILL);
  int status = 0;
  ::waitpid(pid, &status, 0);
  if (late) return -2;
  const int rc = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  return rc == 127 ? -1 : rc;
}

std::vector<std::string> split_terse(const std::string& line) {
  std::vector<std::string> out(1);
  for (size_t i = 0; i < line.size(); ++i) {
    if (line[i] == '\\' && i + 1 < line.size()) out.back() += line[++i];
    else if (line[i] == ':') out.emplace_back();
    else out.back() += line[i];
  }
  return out;
}

void parse_device_show(const std::string& text, NetInfo& n) {
  for (const auto& line : lines_of(text)) {
    const size_t c = line.find(':');
    if (c == std::string::npos) continue;
    const std::string key = line.substr(0, c);
    // Values are escaped only in tables; "device show" prints hardware addresses plainly or escaped.
    std::string value;
    for (size_t i = c + 1; i < line.size(); ++i) {
      if (line[i] == '\\' && i + 1 < line.size()) ++i;
      value += line[i];
    }
    if (key == "GENERAL.HWADDR") n.mac = value;
    else if (starts(key, "IP4.ADDRESS") && n.ip.empty()) n.ip = value;
    else if (key == "IP4.GATEWAY") n.gateway = value == "--" ? "" : value;
    else if (starts(key, "IP4.DNS")) n.dns.push_back(value);
    else if (starts(key, "DHCP4.OPTION")) {
      const size_t eq = value.find(" = ");
      if (eq == std::string::npos) continue;
      const std::string opt = value.substr(0, eq), v = value.substr(eq + 3);
      if (opt.find("captive") != std::string::npos || opt.find("114") != std::string::npos) n.portal_api = v;
    }
  }
}

NetInfo read_netinfo() {
  NetInfo n;
  int rc = 0;
  const std::string devices = nmcli({"-t", "-f", "DEVICE,TYPE,STATE,CONNECTION", "device"}, &rc);
  n.manager = rc == 0;
  std::string wired, wired_con;
  for (const auto& l : lines_of(devices)) {
    const auto f = split_terse(l);
    if (f.size() < 4) continue;
    if (!starts(f[2], "connected") || f[2].find("externally") != std::string::npos) {
      if (f[1] == "wifi" && f[2].find("auth") != std::string::npos) n.failed = "waiting for a Wi-Fi password or user name";
      continue;
    }
    if (f[1] == "wifi" && !n.connected) {
      n.connected = n.wifi = true;
      n.interface = f[0];
      n.connection = f[3];
    } else if (f[1] == "ethernet" && wired.empty()) {
      wired = f[0];
      wired_con = f[3];
    }
  }
  if (!n.connected && !wired.empty()) {
    n.connected = true;
    n.interface = wired;
    n.connection = wired_con;
  }
  if (n.connected) {
    parse_device_show(nmcli({"-t", "-f", "GENERAL.HWADDR,IP4,DHCP4", "device", "show", n.interface}), n);
    if (n.wifi) {
      for (const auto& l : lines_of(nmcli({"-t", "-f", "ACTIVE,SSID,SIGNAL,SECURITY", "device", "wifi", "list", "ifname", n.interface, "--rescan", "no"}))) {
        const auto f = split_terse(l);
        if (f.size() < 4 || f[0] != "yes") continue;
        n.ssid = f[1];
        n.signal = std::atoi(f[2].c_str());
        n.security = f[3];
      }
    }
  }
  if (n.ssid.empty()) n.ssid = n.connection;

  std::ifstream rc_file("/etc/resolv.conf");
  std::string line;
  while (std::getline(rc_file, line)) {
    std::stringstream ss(line);
    std::string k, v;
    ss >> k >> v;
    if (k == "nameserver") n.system_dns.push_back(v);
  }
  n.tailscale = ::access("/sys/class/net/tailscale0", F_OK) == 0;
  n.tailscale_dns = std::find(n.system_dns.begin(), n.system_dns.end(), "100.100.100.100") != n.system_dns.end();
  n.default_interface = default_route_interface();
  if (!n.manager && !n.default_interface.empty()) {
    n.connected = true;
    n.interface = n.default_interface;
  }
  // Without a list from the network, the system's own servers are better than none.
  if (n.dns.empty() && !n.tailscale_dns) {
    for (const auto& s : n.system_dns) if (s.find(':') == std::string::npos && s.rfind("127.", 0) != 0) n.dns.push_back(s);
  }
  if (n.dns.empty() && !n.gateway.empty()) n.dns.push_back(n.gateway);
  return n;
}

std::string reconnect(const NetInfo& n) {
  if (n.connection.empty()) return "No saved connection to restart";
  std::string out;
  const int rc = run_program({"nmcli", "-w", "25", "connection", "up", "id", n.connection}, out, 30000);
  if (rc == 0) return "";
  if (out.find("uthoriz") != std::string::npos || out.find("rivileges") != std::string::npos) return "Not allowed from here. Turn Wi-Fi off and on in the Zero's settings.";
  return rc == -2 ? "The network took too long to come back" : "The network did not come back. Use the Zero's Wi-Fi settings.";
}

}  // namespace portalpass::net
