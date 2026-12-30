// zerorouterd: the background part. systemd starts it when the app or the ports' helper connects. While the router is
// off it ends by itself, so it costs nothing.
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <string>

#include "core/log.h"
#include "daemon/control.h"
#include "net/env.h"
#include "net/loop.h"
#include "router/router.h"

namespace {
std::atomic<bool> g_quit{false};
void on_signal(int) { g_quit = true; }
int64_t steady_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::string env_or(const char* name, const std::string& other) {
  const char* v = std::getenv(name);
  return v && *v ? v : other;
}
}  // namespace

int main() {
  using namespace zerorouter;
  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);
  std::signal(SIGPIPE, SIG_IGN);
  Folders dir;
  dir.state = env_or("STATE_DIRECTORY", "."), dir.run = env_or("RUNTIME_DIRECTORY", dir.state);
  dir.programs = env_or("ZEROROUTER_PROGRAMS", dir.programs), dir.socket = env_or("ZEROROUTER_SOCKET", dir.socket);
  const int fd = control_socket(dir.socket);
  if (fd < 0) {
    log::error("no control socket");
    return 1;
  }
  net::Loop loop;
  Router router(net::system_env(loop), dir);
  Control control(loop, [&router](const nlohmann::json& r, const std::function<void(const nlohmann::json&)>& reply) { router.request(r, reply); }, fd);
  log::info("zerorouterd " ZEROROUTER_VERSION);
  int64_t last = 0;
  while (!g_quit) {
    loop.run_once(router.on() ? 250 : 1000);
    const int64_t now = steady_ms();
    if (now - last >= 500) last = now, router.tick();
    if (router.idle() && !control.connected() && now - control.last_used() > 15000) break;
  }
  log::info("ending");
  return 0;
}
