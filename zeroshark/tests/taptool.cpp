// Runs the tap engine without the screen, for the virtual-network test (tests/tap-netns.sh):
//   zeroshark_taptool <state-dir> <port-a> <port-b> [check-ms]    runs until SIGTERM / SIGINT
//   zeroshark_taptool <state-dir> --recover                       undoes a leftover tap
//   zeroshark_taptool --ports                                     lists the tap ports
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include "cap/tap.h"
#include "core/crash.h"

using namespace zeroshark;

static volatile std::sig_atomic_t g_quit = 0;
static void on_quit(int) { g_quit = 1; }

int main(int argc, char** argv) {
  if (argc >= 2 && std::strcmp(argv[1], "--ports") == 0) {
    for (const auto& p : cap::list_tap_ports("/sys/class/net", "/proc/net/route", true))
      std::printf("%s|%s|%s|%s|%s\n", p.name.c_str(), p.kind_label().c_str(), p.link_label().c_str(), p.mac.c_str(),
                  p.default_route ? "default-route" : "");
    return 0;
  }
  if (argc < 3) return 2;
  if (std::strcmp(argv[2], "--recover") == 0) {
    std::printf("%s\n", cap::Tap::recover(argv[1]).c_str());
    return 0;
  }
  if (argc < 4) return 2;
  crash::install(argv[1]);
  crash::set_fatal_hook(&cap::Tap::emergency_restore);
  std::signal(SIGINT, on_quit);
  std::signal(SIGTERM, on_quit);
  cap::Tap tap;
  tap.set_state_dir(argv[1]);
  if (std::string e = tap.start(argv[2], argv[3], argc > 4 ? std::atoi(argv[4]) : 3000); !e.empty()) {
    std::printf("start: %s\n", e.c_str());
    return 1;
  }
  cap::Tap::Phase last = cap::Tap::Phase::Idle;
  while (!g_quit) {
    const auto st = tap.status();
    if (st.phase != last) {
      last = st.phase;
      std::printf("phase %d %s\n", static_cast<int>(st.phase), st.error.c_str());
      for (const auto& w : st.warnings) std::printf("warning %s\n", w.c_str());
      std::fflush(stdout);
      if (st.phase == cap::Tap::Phase::Failed) return 3;
    }
    if (const std::string e = tap.guard(); !e.empty()) {
      std::printf("guard: %s\n", e.c_str());
      return 4;
    }
    if (std::getenv("TAPTOOL_CRASH") && st.phase == cap::Tap::Phase::Running) std::raise(SIGSEGV);
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
  }
  const auto st = tap.status();
  std::printf("counters a rx %llu tx %llu drop %llu | b rx %llu tx %llu drop %llu\n",
              static_cast<unsigned long long>(st.side_a.rx_packets), static_cast<unsigned long long>(st.side_a.tx_packets),
              static_cast<unsigned long long>(st.side_a.dropped), static_cast<unsigned long long>(st.side_b.rx_packets),
              static_cast<unsigned long long>(st.side_b.tx_packets), static_cast<unsigned long long>(st.side_b.dropped));
  tap.stop();
  std::printf("stopped\n");
  return 0;
}
