#include <cstdio>
#include <cstring>

#include "ui/app.h"

// zlc [files, folders or addresses]
int main(int argc, char** argv) {
  if (argc == 2 && std::strcmp(argv[1], "--version") == 0) return std::puts("ZLC " ZLC_VERSION), 0;
  return zlc::ui::run(std::vector<std::string>(argv + 1, argv + argc));
}
