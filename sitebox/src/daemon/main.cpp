// siteboxd: the background server. systemd starts it when the app connects. While every service is switched off
// it ends by itself, so it costs nothing.
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <string>

#include "box/box.h"
#include "core/log.h"
#include "daemon/control.h"
#include "daemon/port.h"
#include "daemon/store.h"
#include "net/env.h"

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
  using namespace sitebox;
  PortHelper port;
  if (!port.start()) {
    log::error("could not start the helper for the Ethernet port");
    return 1;
  }
  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);
  std::signal(SIGPIPE, SIG_IGN);
  const std::string state = env_or("STATE_DIRECTORY", "."), run = env_or("RUNTIME_DIRECTORY", state);
  const int fd = control_socket(env_or("SITEBOX_SOCKET", state + "/control.sock"));
  if (fd < 0) {
    log::error("no control socket");
    return 1;
  }
  Config config;
  try {
    const auto j = store::load(state, "config");
    if (j.is_object()) config = from_json(j);
    if (const std::string e = check(config); !e.empty()) throw std::runtime_error(e);
  } catch (const std::exception& e) {
    log::error("config.json: %s", e.what());
    config = {};
  }
  net::Loop loop;
  port.attach(loop);
  net::Env env = net::system_env();
  env.hold_address = [&port](const std::string& iface, uint32_t ip, int prefix) { return port.hold(iface, ip, prefix); };
  env.search_dhcp = [&port](const std::string& iface, std::function<void(net::Search)> done) { port.search(iface, std::move(done)); };
  env.set_clock = [&port](int64_t t, std::function<void(std::string)> done) { port.set_clock(t, std::move(done)); };
  Box box(loop, std::move(env), state, std::move(config),
          {[state](const std::string& n, const nlohmann::json& j) { return store::save(state, n, j); }, [run](const std::string& n, const nlohmann::json& j) { return store::save(run, n, j); }});
  box.load(store::load(state, "devices"), store::load(run, "on"));
  Control control(loop, box, fd);
  log::info("siteboxd " SITEBOX_VERSION);
  int64_t last = 0;
  while (!g_quit) {
    loop.run_once(box.busy() ? 100 : box.any_on() ? 500 : 1000);
    const int64_t now = steady_ms();
    if (now - last >= 90) last = now, box.tick();
    if (!box.any_on() && !control.connected() && now - control.last_used() > 15000) break;
  }
  log::info("ending");
  return 0;
}
