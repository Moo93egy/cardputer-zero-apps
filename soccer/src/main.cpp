#include <time.h>
#include <unistd.h>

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
  return base / "zerokick" / "settings";
}

}  // namespace

int main() {
  using namespace zk;
  std::signal(SIGTERM, [](int) { g_stop = 1; });
  std::signal(SIGINT, [](int) { g_stop = 1; });

  Display display;
  Renderer renderer;
  std::string error;
  if (!display.open(error) || !renderer.start(error)) {
    std::fprintf(stderr, "zerokick: %s\n", error.c_str());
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
  Link link(net, host, ZEROKICK_VERSION, random());
  Game game(random(), settings, &link);
  audio::start();
  Keyboard keyboard;
  Tv tv;
  std::string remote = "-";  // what the LCD shows while the picture is on a monitor
  int remote_wait = 0;       // pictures until that is read back
  std::vector<Press> pressed;
  const bool measure = std::getenv("ZEROKICK_FPS") != nullptr;

  double last = now(), next = last, report = last, busy = 0, asked = 0;
  int frames = 0;
  while (!g_stop && !game.quit()) {
    const double t = now();
    bool paced = false;  // by the monitor
    pressed.clear();
    keyboard.poll(t, pressed);
    game.set_pad(keyboard.pad());
    game.set_controllers(keyboard.controllers());
    for (const Press& p : pressed) game.key(p.code, p.source);
    if (game.screen() == Screen::Lobby && t - asked > 2) {
      asked = t;
      const NetStatus status = net_status();
      game.set_network(status.connected ? status.link : "");
    }
    game.update(static_cast<float>(t - last), [&keyboard](unsigned code) { return keyboard.held(code); },
                [&keyboard](unsigned code, int source) { return keyboard.held(code, source); });
    last = t;
    for (int i = 0; i < 2; ++i)
      if (const Rumble shake = game.take_rumble(i); shake.ms > 0) keyboard.rumble(shake.source, shake.force, shake.ms);
    tv.poll(t, game.settings().tv);
    game.set_tv(tv.status());
    audio::monitor(tv.on() && game.settings().tv_sound);
    if (tv.on()) {
      if (tv.next()) {
        renderer.output(tv.frame().fbo, tv.width(), tv.height());
        game.draw(renderer);
        renderer.compose();
        tv.show();
        paced = tv.sets_pace();
      }
      renderer.output(0, 0, 0);
      if (const std::string text = game.remote_text(); text != remote) {
        remote = text;
        game.draw_remote(renderer);
        renderer.compose();
        glFlush();
        remote_wait = 4;  // by then the chip has drawn it; reading it now would make the match wait
      } else if (remote_wait > 0 && --remote_wait == 0) {
        display.show(renderer.read());
      }
    } else {
      remote = "-", remote_wait = 0;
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
      std::fprintf(stderr, "zerokick: %.1f pictures/s, %.1f ms each\n", frames / (done - report), busy / frames * 1e3);
      report = done, frames = 0, busy = 0;
    }
    // 60 pictures per second. One late picture is made up for; after a longer stall counting starts again. A second timer
    // beside the monitor's would drift against it and miss some of its pictures, so there only a limit is kept.
    next = paced ? t + .01 : std::max(next + 1. / 60, done - 1. / 60);
    sleep_until(next);
  }
  tv.close();
  link.leave();
  audio::stop();
  display.clear();
  stop_gl();
  return 0;
}
