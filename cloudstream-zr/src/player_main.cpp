// cloudstream-zr-player: everything that needs libmpv, in a process of its own (see shared/video).
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/log.h"
#include "store/config.h"
#include "video/player.h"

int main(int argc, char** argv) {
  if (argc == 4 && std::strcmp(argv[1], "--player") == 0) {
    cszr::log::open(cszr::store::config_dir());
    return cszr::player::player_main(std::atoi(argv[2]), std::atoi(argv[3]));
  }
  return std::fputs("part of CloudStream ZR, started by it\n", stderr), 2;
}
