#include <time.h>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "device.h"
#include "game.h"
#include "view.h"

namespace {

volatile std::sig_atomic_t g_stop = 0;

uint32_t now_ms() {
  timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<uint32_t>(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

std::filesystem::path name_file() {
  const char* config = std::getenv("XDG_CONFIG_HOME");
  const char* home = std::getenv("HOME");
  const std::filesystem::path base =
      config && *config ? std::filesystem::path(config) : std::filesystem::path(home && *home ? home : "/tmp") / ".config";
  return base / "cardping" / "name";
}

}  // namespace

int main() {
  using namespace cardping;
  std::signal(SIGTERM, [](int) { g_stop = 1; });
  std::signal(SIGINT, [](int) { g_stop = 1; });

  Display display;
  std::string error;
  if (!display.open(error)) {
    std::fprintf(stderr, "cardping: %s\n", error.c_str());
    return 1;
  }

  std::string saved;
  std::getline(std::ifstream(name_file()), saved);
  UdpTransport net;
  Game game(net, std::random_device{}(), saved);
  saved = game.name();
  View view(std::random_device{}());
  Keyboard keyboard;
  Canvas canvas;
  std::vector<ui::KeyEvent> keys;

  uint32_t status_at = now_ms(), drawn_at = status_at;
  game.set_net_status(net_status());
  bool even = false;
  timespec next{};
  clock_gettime(CLOCK_MONOTONIC, &next);
  while (!g_stop && !game.quit()) {
    const uint32_t now = now_ms();
    if (now - status_at > 2000 && game.screen() != Screen::Playing) {
      status_at = now;
      game.set_net_status(net_status());
    }
    keys.clear();
    keyboard.poll(now, keys);
    for (const ui::KeyEvent& k : keys) game.key(k);
    game.set_paddle(keyboard.paddle());
    game.update(now);
    // Menus only have slow background motion: draw every second frame there to save power.
    even = !even;
    if (game.screen() == Screen::Playing || even) {
      view.update(game, static_cast<float>(std::min<uint32_t>(now - drawn_at, 100)) / 1000.0f);
      drawn_at = now;
      view.draw(game, canvas);
      display.show(canvas);
    }

    if (game.name() != saved) {
      saved = game.name();
      std::error_code ec;
      std::filesystem::create_directories(name_file().parent_path(), ec);
      std::ofstream(name_file()) << saved << "\n";
    }

    // 60 frames per second; after a stall start counting again instead of rushing to catch up.
    next.tv_nsec += 16666667;
    if (next.tv_nsec >= 1000000000) next.tv_nsec -= 1000000000, ++next.tv_sec;
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (t.tv_sec > next.tv_sec || (t.tv_sec == next.tv_sec && t.tv_nsec > next.tv_nsec)) next = t;
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
  }
  game.leave();
  canvas.clear(0);
  display.show(canvas);
  return 0;
}
