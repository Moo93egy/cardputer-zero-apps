// PodShelf: podcasts and Audiobookshelf for the M5Stack Cardputer Zero.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/demo.h"
#include "core/downloads.h"
#include "core/http.h"
#include "core/state.h"
#include "lvgl.h"
#include "platform/platform.h"
#include "player/player.h"
#include "ui/app.h"

int main(int argc, char** argv) {
  using namespace podshelf;
  bool demo = std::getenv("PODSHELF_DEMO") != nullptr;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--demo") == 0) demo = true;
    if (std::strcmp(argv[i], "--version") == 0) {
      std::printf("PodShelf %s\n", PODSHELF_VERSION_STRING);
      return 0;
    }
  }

  lv_init();
  lv_tick_set_cb(platform::tick_ms);
  auto plat = platform::create_platform();
  if (!plat || !plat->display()) {
    std::fprintf(stderr, "no display\n");
    return 1;
  }

  State state(demo ? State::default_dir() + "-demo" : State::default_dir());
  state.load();
  Http& http = demo ? demo_http() : default_http();
  auto player = make_player(demo);

  Downloads downloads(http, demo ? State::default_dir() + "-demo/downloads" : Downloads::default_dir());
  downloads.start();

  app::App app(*plat, state, http, *player, downloads, demo);
  return app.run();
}
