#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#include "audio.h"
#include "device.h"
#include "game.h"
#include "link.h"
#include "net.h"
#include "render.h"
#include "smooth.h"
#include "tv.h"

namespace {

volatile std::sig_atomic_t g_stop = 0;

double now() {
  timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_nsec) * 1e-9;
}

void sleep_until(double when) {
  timespec t{};
  t.tv_sec = static_cast<time_t>(when);
  t.tv_nsec = static_cast<long>((when - static_cast<double>(t.tv_sec)) * 1e9);
  clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, nullptr);
}

std::filesystem::path settings_file() {
  const char* config = std::getenv("XDG_CONFIG_HOME");
  const char* home = std::getenv("HOME");
  const std::filesystem::path base =
      config && *config ? std::filesystem::path(config) : std::filesystem::path(home && *home ? home : "/tmp") / ".config";
  return base / "zeroeleven" / "settings";
}

}  // namespace

int main() {
  using namespace ze;
  std::signal(SIGTERM, [](int) { g_stop = 1; });
  std::signal(SIGINT, [](int) { g_stop = 1; });

  Display display;
  Renderer renderer;
  std::string error;
  if (!display.open(error) || !renderer.start(error)) {
    std::fprintf(stderr, "zeroeleven: %s\n", error.c_str());
    return 1;
  }

  Settings settings;
  {
    std::ifstream in(settings_file());
    settings.load({std::istreambuf_iterator<char>(in), {}});
  }
  std::string saved = settings.save();
  char host[64] = "Zero";
  gethostname(host, sizeof host - 1);
  std::random_device random;
  UdpTransport net;
  Link link(net, host, ZEROELEVEN_VERSION, random());
  Game game(random(), settings, &link);
  audio::start();
  Keyboard keyboard;
  Tv tv;
  std::string remote = "-";  // what the LCD shows while the picture is on a monitor
  int remote_in = 0;         // pictures until it is ready to be fetched
  std::vector<Press> pressed;
  const bool measure = std::getenv("ZEROELEVEN_FPS") != nullptr;

  double next = now(), report = next, busy = 0, asked = 0;
  int frames = 0;
  Pace pace;
  double seen = next;  // when the last picture was meant to be seen
  while (!g_stop && !game.quit()) {
    tv.poll(now(), game.settings().tv);
    // First wait for the monitor, then ask for the keys: so the picture shows the newest ones.
    const bool ready = tv.on() && tv.next(), paced = ready && tv.refresh() < 62;
    const double t = now();
    pressed.clear();
    keyboard.poll(t, pressed);
    for (const auto& [code, from] : pressed) game.set_pad(keyboard.pad(from)), game.key(code, from);
    if (game.screen() == Screen::Lobby && t - asked > 2) {
      asked = t;
      const NetStatus status = net_status();
      game.set_network(status.connected ? status.link : "");
    }
    game.set_pad(keyboard.pad(keyboard.last()));
    for (int s = 0; s < 2; ++s) {
      const int from = game.seat(s);
      game.set_hand(s, keyboard.there(from), keyboard.pad(from), [&keyboard, from](unsigned code) { return keyboard.held(code, from); });
    }
    double at = t;
    if (paced) at = pace.next(t, 1 / static_cast<double>(tv.refresh()));
    else pace.reset(t);
    game.update(static_cast<float>(std::max(0., at - seen)), [&keyboard](unsigned code) { return keyboard.held(code); });
    seen = at;
    for (int s = 0; s < 2; ++s)
      if (const Rumble shake = game.take_rumble(s); shake.ms > 0) keyboard.rumble(shake.from < 0 ? keyboard.last() : shake.from, shake.force, shake.ms);
    game.set_tv(tv.status());
    audio::monitor(tv.on() && game.settings().tv_sound);
    if (tv.on()) {
      if (ready) {
        renderer.output(tv.frame().fbo, tv.width(), tv.height());
        game.draw(renderer);
        renderer.compose();
        tv.show();
      }
      renderer.output(0, 0, 0);
      if (const std::string text = game.remote_text(); text != remote) {
        remote = text;
        game.draw_remote(renderer);
        renderer.compose();
        glFlush();
        remote_in = 4;  // fetching it now would wait for the chip and hold up the monitor's picture
      } else if (remote_in > 0 && --remote_in == 0) {
        display.show(renderer.read());
      }
    } else {
      remote = "-", remote_in = 0;
      game.draw(renderer);
      display.show(renderer.finish());
    }

    // Twice a second is enough, and before leaving.
    if (frames % 32 != 0 && !game.quit()) {
    } else if (const std::string text = game.settings().save(); text != saved) {
      saved = text;
      std::error_code ec;
      std::filesystem::create_directories(settings_file().parent_path(), ec);
      const std::filesystem::path file = settings_file(), fresh = file.string() + ".new";
      if (std::ofstream(fresh) << text << std::flush) std::filesystem::rename(fresh, file, ec);  // whole or not at all
    }

    const double done = now();
    busy += done - t;
    if (++frames && measure && done - report >= 5) {
      std::fprintf(stderr, "zeroeleven: %.1f pictures/s, %.1f ms each\n", frames / (done - report), busy / frames * 1e3);
      report = done, frames = 0, busy = 0;
    }
    // 60 pictures per second. A monitor of that speed sets the pace itself, in tv.next(): sleeping as well would pass
    // every small delay on to all later pictures, until one is lost. Otherwise a late picture may be made up for by the
    // next one; after a longer stall counting starts again.
    next = paced ? done : std::max(next + 1. / 60, done - 1. / 60);
    sleep_until(next);
  }
  tv.close();
  link.leave();
  audio::stop();
  display.clear();
  stop_gl();
  return 0;
}
