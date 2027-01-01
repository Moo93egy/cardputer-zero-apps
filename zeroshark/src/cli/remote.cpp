#include "cli/remote.h"

#include <poll.h>
#include <pcap/pcap.h>
#include <unistd.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>

#include "cap/filter.h"
#include "cap/system.h"
#include "cap/tap.h"

namespace zeroshark::cli {

namespace {

std::atomic<pcap_t*> g_pcap{nullptr};
volatile sig_atomic_t g_stop = 0;

void on_signal(int) {
  g_stop = 1;
  if (pcap_t* p = g_pcap.load()) pcap_breakloop(p);
}

bool exists(const std::string& iface) {
  struct stat st {};
  return stat(("/sys/class/net/" + iface).c_str(), &st) == 0;
}

std::string self_path() {
  char buf[4096];
  const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
  if (n <= 0) return "/usr/share/APPLaunch/bin/zeroshark";
  buf[n] = 0;
  return buf;
}

int usage(const char* why) {
  if (why) std::fprintf(stderr, "zeroshark: %s\n", why);
  std::fprintf(stderr,
               "Headless capture for Wireshark on a PC (SSH remote capture):\n"
               "  zeroshark -i IFACE -w - [-p] [-s SNAPLEN] [-c COUNT] [capture filter]\n"
               "  zeroshark -i tap -w -     the running network tap, both directions\n"
               "  zeroshark -D              list interfaces\n"
               "In Wireshark: Capture > Options > SSH remote capture (sshdump), remote capture command:\n"
               "  %s\n",
               remote_command("tap").c_str());
  return 2;
}

struct Out {
  pcap_dumper_t* d = nullptr;
  long count = 0, limit = 0;
};

void on_packet(u_char* user, const pcap_pkthdr* h, const u_char* data) {
  auto* o = reinterpret_cast<Out*>(user);
  pcap_dump(reinterpret_cast<u_char*>(o->d), h, data);
  // -U: every packet goes out at once. A closed pipe (Wireshark stopped) ends the capture.
  if (pcap_dump_flush(o->d) != 0) {
    g_stop = 1;
    if (pcap_t* p = g_pcap.load()) pcap_breakloop(p);
  }
  if (o->limit > 0 && ++o->count >= o->limit) {
    g_stop = 1;
    if (pcap_t* p = g_pcap.load()) pcap_breakloop(p);
  }
}

// The reader of stdout went away (the SSH session closed).
bool stdout_closed() {
  pollfd p{STDOUT_FILENO, 0, 0};
  return poll(&p, 1, 0) > 0 && (p.revents & (POLLERR | POLLHUP | POLLNVAL));
}

}  // namespace

bool wanted(int argc, char** argv) {
  (void)argv;
  return argc > 1;
}

std::string remote_command(const std::string& iface) { return self_path() + " -i " + iface + " -w -"; }

int run(int argc, char** argv) {
  std::string iface, filter, out;
  int snaplen = 262144;
  bool promisc = true;
  long count = 0;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    const auto value = [&](const char* what) -> const char* {
      if (a.size() > 2 && a[0] == '-' && a[1] != '-') return argv[i] + 2;  // -ieth0
      if (i + 1 >= argc) {
        std::fprintf(stderr, "zeroshark: %s needs a value\n", what);
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "-h" || a == "--help") return usage(nullptr);
    if (a == "--version" || a == "-v") {
      std::printf("ZeroShark %s (%s)\n", ZEROSHARK_VERSION, pcap_lib_version());
      return 0;
    }
    if (a == "-D" || a == "--list-interfaces") {
      int n = 0;
      for (const auto& f : cap::list_interfaces()) {
        if (f.kind == cap::Interface::Kind::Demo) continue;
        std::printf("%d.%s (%s%s)\n", ++n, f.name.c_str(), f.kind_label().c_str(),
                    f.name == cap::kTapBridge ? ", network tap" : "");
      }
      return 0;
    }
    if (a == "-U" || a == "-n" || a == "-q" || a == "-P" || a == "-l") continue;  // tcpdump/dumpcap habits
    if (a == "-p" || a == "--no-promiscuous-mode") {
      promisc = false;
      continue;
    }
    if (a.rfind("-i", 0) == 0) {
      iface = value("-i");
      continue;
    }
    if (a.rfind("-w", 0) == 0) {
      out = value("-w");
      continue;
    }
    if (a.rfind("-s", 0) == 0) {
      snaplen = std::atoi(value("-s"));
      if (snaplen <= 0) snaplen = 262144;
      continue;
    }
    if (a.rfind("-c", 0) == 0) {
      count = std::atol(value("-c"));
      continue;
    }
    if (a.rfind("-f", 0) == 0) {
      filter = value("-f");
      continue;
    }
    if (!a.empty() && a[0] == '-') return usage(("unknown option " + a).c_str());
    filter += (filter.empty() ? "" : " ") + a;  // tcpdump: the rest is the filter
  }
  if (out != "-") return usage("use -w - (the packets go to standard output)");
  if (isatty(STDOUT_FILENO)) return usage("standard output is a terminal; pipe it to Wireshark");
  const bool tap_running = exists(cap::kTapBridge);
  if (iface.empty()) iface = tap_running ? cap::kTapBridge : cap::preferred_interface(cap::list_interfaces());
  if (iface == "tap") {
    if (!tap_running) {
      std::fprintf(stderr, "zeroshark: the network tap is not running. Start it on the Zero first (T on the start page).\n");
      return 1;
    }
    iface = cap::kTapBridge;
  }
  // Leave out our own SSH session, or the capture would show itself (as sshdump's default filter does).
  if (iface != cap::kTapBridge) {
    if (const char* c = std::getenv("SSH_CONNECTION")) {
      char client[64] = {0}, server[64] = {0};
      unsigned cport = 0, sport = 0;
      if (std::sscanf(c, "%63s %u %63s %u", client, &cport, server, &sport) == 4) {
        const std::string self = std::string("not (host ") + client + " and tcp port " + std::to_string(sport) + ")";
        filter = filter.empty() ? self : self + " and (" + filter + ")";
      }
    }
  }
  char err[PCAP_ERRBUF_SIZE] = {0};
  pcap_t* p = pcap_create(iface.c_str(), err);
  if (!p) {
    std::fprintf(stderr, "zeroshark: %s\n", err);
    return 1;
  }
  pcap_set_snaplen(p, snaplen);
  pcap_set_promisc(p, promisc || iface == cap::kTapBridge ? 1 : 0);
  pcap_set_timeout(p, 100);
  pcap_set_immediate_mode(p, 1);  // every packet at once (we wait with our own poll below)
  pcap_set_buffer_size(p, 2 * 1024 * 1024);
  const int rc = pcap_activate(p);
  if (rc < 0) {
    std::fprintf(stderr, "zeroshark: %s: %s%s\n", iface.c_str(), pcap_geterr(p),
                 rc == PCAP_ERROR_PERM_DENIED ? " (run: sudo setcap cap_net_raw,cap_net_admin=eip " : "");
    if (rc == PCAP_ERROR_PERM_DENIED) std::fprintf(stderr, "%s)\n", self_path().c_str());
    pcap_close(p);
    return 1;
  }
  if (!filter.empty()) {
    cap::Filter f;
    std::string e;
    if (!f.compile(filter, pcap_datalink(p), e) || pcap_setfilter(p, const_cast<bpf_program*>(f.program())) != 0) {
      std::fprintf(stderr, "zeroshark: capture filter: %s\n", e.empty() ? pcap_geterr(p) : e.c_str());
      pcap_close(p);
      return 1;
    }
  }
  std::signal(SIGPIPE, SIG_IGN);  // a closed pipe shows up as a failed write instead
  struct sigaction sa {};
  sa.sa_handler = on_signal;
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
  sigaction(SIGHUP, &sa, nullptr);
  Out o;
  o.d = pcap_dump_open(p, "-");
  o.limit = count;
  if (!o.d) {
    std::fprintf(stderr, "zeroshark: %s\n", pcap_geterr(p));
    pcap_close(p);
    return 1;
  }
  pcap_dump_flush(o.d);
  std::fprintf(stderr, "zeroshark: capturing on %s%s\n", iface.c_str(), filter.empty() ? "" : (" (" + filter + ")").c_str());
  g_pcap.store(p);
  // libpcap can wait forever on a quiet interface, so we wait ourselves: for packets, for the
  // session to close (stdout), and at least every 0.3 s to check that the interface is still there.
  const int pfd = pcap_get_selectable_fd(p);
  pcap_setnonblock(p, 1, err);
  while (!g_stop) {
    pollfd w[2] = {{STDOUT_FILENO, 0, 0}, {pfd, POLLIN, 0}};
    poll(w, pfd >= 0 ? 2 : 1, 300);
    if (w[0].revents & (POLLERR | POLLHUP | POLLNVAL)) break;
    const int n = pcap_dispatch(p, -1, on_packet, reinterpret_cast<u_char*>(&o));
    if (n == PCAP_ERROR) {
      std::fprintf(stderr, "zeroshark: %s\n", pcap_geterr(p));
      break;
    }
    if (n == PCAP_ERROR_BREAK) break;
    if (stdout_closed()) break;
    if (!exists(iface)) {  // the tap stopped, or the adapter was unplugged
      std::fprintf(stderr, "zeroshark: %s is gone\n", iface.c_str());
      break;
    }
  }
  g_pcap.store(nullptr);
  pcap_stat st{};
  if (pcap_stats(p, &st) == 0) std::fprintf(stderr, "zeroshark: %u packets captured, %u dropped\n", st.ps_recv, st.ps_drop);
  pcap_dump_close(o.d);
  pcap_close(p);
  return 0;
}

}  // namespace zeroshark::cli
