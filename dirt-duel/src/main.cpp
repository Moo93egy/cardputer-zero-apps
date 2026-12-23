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

#include "audio.h"
#include "device.h"
#include "game.h"
#include "view.h"

namespace {

volatile std::sig_atomic_t g_stop = 0;

uint32_t now_ms() {
  timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<uint32_t>(static_cast<uint64_t>(t.tv_sec) * 1000 + static_cast<uint64_t>(t.tv_nsec) / 1000000);
}

std::filesystem::path settings_file() {
  const char* config = std::getenv("XDG_CONFIG_HOME");
  const char* home = std::getenv("HOME");
  const std::filesystem::path base =
      config && *config ? std::filesystem::path(config) : std::filesystem::path(home && *home ? home : "/tmp") / ".config";
  return base / "dirt-duel" / "settings";
}

dirtduel::Settings load() {
  dirtduel::Settings s;
  std::ifstream in(settings_file());
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("name=", 0) == 0) s.name = line.substr(5);
    if (line.rfind("sound=", 0) == 0) s.sound = line.substr(6) != "0";
    if (line.rfind("level=", 0) == 0) s.level = std::atoi(line.c_str() + 6);
    if (line.rfind("auto=", 0) == 0) s.auto_pick = line.substr(5) == "1";
  }
  return s;
}

void save(const dirtduel::Settings& s) {
  std::error_code ec;
  std::filesystem::create_directories(settings_file().parent_path(), ec);
  std::ofstream(settings_file()) << "name=" << s.name << "\nsound=" << s.sound << "\nlevel=" << s.level
                                 << "\nauto=" << s.auto_pick << "\n";
}

}  // namespace

int main() {
  using namespace dirtduel;
  std::signal(SIGTERM, [](int) { g_stop = 1; });
  std::signal(SIGINT, [](int) { g_stop = 1; });

  Display display;
  std::string error;
  if (!display.open(error)) {
    std::fprintf(stderr, "dirt-duel: %s\n", error.c_str());
    return 1;
  }

  UdpTransport net;
  Game game(net, std::random_device{}(), load());
  Settings saved = game.settings();
  View view(std::random_device{}());
  Keyboard keyboard;
  Canvas canvas;
  std::vector<ui::KeyEvent> keys;
  audio::start();

  const bool measure = std::getenv("DIRTDUEL_FPS") != nullptr;
  uint32_t status_at = now_ms(), drawn_at = status_at, frames = 0, frames_at = status_at;
  game.set_net_status(net_status());
  bool even = false;
  timespec next{};
  clock_gettime(CLOCK_MONOTONIC, &next);
  while (!g_stop && !game.quit()) {
    const uint32_t now = now_ms();
    if (now - status_at > 2000 && game.screen() != Screen::Match) {
      status_at = now;
      game.set_net_status(net_status());
    }
    keys.clear();
    keyboard.poll(now, keys);
    for (const ui::KeyEvent& k : keys) game.key(k);
    int dx, dy;
    keyboard.direction(dx, dy);
    game.hold(dx, dy);
    game.update(now);
    for (Sound s : game.take_sounds()) {
      if (game.settings().sound) audio::play(s);
    }
    // Full speed only while something flies; the rest draws every second frame to save power.
    even = !even;
    if ((game.screen() == Screen::Match && game.world().busy()) || even) {
      view.update(game, static_cast<float>(std::min<uint32_t>(now - drawn_at, 100)) / 1000.0f);
      drawn_at = now;
      view.draw(game, canvas);
      display.show(canvas);
      ++frames;
    }
    if (measure && now - frames_at >= 1000) {
      std::fprintf(stderr, "%u frames per second%s\n", frames * 1000 / (now - frames_at), game.world().busy() ? ", shot flying" : "");
      frames = 0;
      frames_at = now;
    }
    if (game.settings() != saved) save(saved = game.settings());

    // 60 steps per second; after a stall start counting again instead of rushing to catch up.
    next.tv_nsec += 16666667;
    if (next.tv_nsec >= 1000000000) next.tv_nsec -= 1000000000, ++next.tv_sec;
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (t.tv_sec > next.tv_sec || (t.tv_sec == next.tv_sec && t.tv_nsec > next.tv_nsec)) next = t;
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
  }
  game.leave();
  audio::stop();
  canvas.clear(0);
  display.show(canvas);
  return 0;
}
