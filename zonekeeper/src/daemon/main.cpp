// zonekeeperd: the background name server. systemd starts it at boot and when the app connects. While the
// server is switched off it ends by itself, so it costs nothing.
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <string>

#include "core/log.h"
#include "daemon/control.h"
#include "daemon/store.h"
#include "daemon/wired.h"
#include "dns/env.h"
#include "dns/server.h"

namespace {
std::atomic<bool> g_quit{false};
void on_signal(int) { g_quit = true; }
int64_t steady_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace

int main() {
  using namespace zonekeeper;
  Wired wired;
  if (!wired.start()) {
    log::error("could not start the helper for the wired port");
    return 1;
  }
  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);
  std::signal(SIGPIPE, SIG_IGN);
  const char* state = std::getenv("STATE_DIRECTORY");
  const std::string dir = state && *state ? state : ".";
  const char* sock = std::getenv("ZONEKEEPER_SOCKET");
  const int fd = control_socket(sock && *sock ? sock : dir + "/control.sock");
  if (fd < 0) {
    log::error("no control socket");
    return 1;
  }
  bool damaged = false;
  dns::Config config = store::load(dir, &damaged);
  dns::Loop loop;
  wired.attach(loop);
  dns::Env env = dns::system_env();
  env.hold_address = [&wired](const std::string& iface, uint32_t ip, int prefix) { return wired.hold(iface, ip, prefix); };
  dns::Server server(loop, std::move(env), std::move(config), [dir](const dns::Config& c) { return store::save(dir, c); });
  Control control(loop, server, fd);
  log::info("zonekeeperd " ZONEKEEPER_VERSION ", %s", server.enabled() ? "on" : "off");
  int64_t last = 0;
  while (!g_quit) {
    loop.run_once(server.busy() ? 100 : 1000);
    const int64_t now = steady_ms();
    if (now - last >= 90) last = now, server.tick();
    if (!server.enabled() && !control.connected() && now - control.last_used() > 15000) break;
  }
  log::info("ending");
  return 0;
}
