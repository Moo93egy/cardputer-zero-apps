#include <cstdio>
#include <cstring>

#include "media/probe.h"
#include "ui/app.h"

// zlc [files, folders or addresses]
int main(int argc, char** argv) {
  if (argc == 4 && std::strcmp(argv[1], "--probe") == 0) return zlc::media::probe_main(argv[2], argv[3]);
  if (argc == 2 && std::strcmp(argv[1], "--version") == 0) return std::puts("ZLC " ZLC_VERSION), 0;
  return zlc::ui::run(std::vector<std::string>(argv + 1, argv + argc));
}
