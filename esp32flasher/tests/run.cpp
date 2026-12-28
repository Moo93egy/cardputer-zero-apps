// The app's jobs without the screen. Usage:
//   esp32flasher_run <port> info
//   esp32flasher_run <port> write <file.bin|flasher_args.json> [more files]   (addresses as the app picks them)
//   esp32flasher_run <port> backup <out.bin> [offset size]
//   esp32flasher_run <port> erase [offset size]
// ESP32FLASHER_SPEED sets the baud rate.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "esp/board.h"

using namespace esp32flasher::esp;

int main(int argc, char** argv) {
  if (argc < 3) return fprintf(stderr, "usage: see tests/run.cpp\n"), 2;
  UsbPort port;
  for (const auto& p : list_ports())
    if (p.path == argv[1]) port = p;
  if (port.path.empty()) return printf("no such port\n"), 1;
  Board board(port);
  Progress p;
  const char* speed = getenv("ESP32FLASHER_SPEED");
  std::string e = board.connect(speed ? static_cast<uint32_t>(atoi(speed)) : 460800, p);
  if (!e.empty()) return printf("connect: %s\n", e.c_str()), 1;
  const Target& t = board.target;
  printf("%s rev %d.%d, %s flash, %s%s%s\n", t.chip->name, t.revision / 100, t.revision % 100, size_text(t.flash_size).c_str(), board.mac.c_str(),
         board.encrypted ? ", encrypted" : "", board.secure_boot ? ", secure boot" : "");
  for (const auto& x : t.table) printf("  %-16s %-24s %8x %8x\n", x.label.c_str(), x.type_name().c_str(), x.offset, x.size);
  const std::string what = argv[2];
  uint32_t offset = 0, size = t.flash_size;
  if (what == "write") {
    Plan plan;
    for (int i = 3; i < argc && e.empty(); ++i)
      e = strstr(argv[i], ".json") ? load_flasher_args(plan, argv[i], t) : add_file(plan, argv[i], t);
    settle(plan, t);
    for (const auto& x : plan.parts) printf("  %8x %s (%s)\n", x.offset, x.name.c_str(), x.image.kind_name().c_str());
    for (const auto& n : notes(plan, t)) printf("  note: %s\n", n.c_str());
    if (e.empty()) e = board.write(plan, p);
  } else if (what == "backup" && argc > 3) {
    if (argc > 5) parse_address(argv[4], offset), parse_address(argv[5], size);
    e = board.save(offset, size, argv[3], p);
  } else if (what == "erase") {
    if (argc > 4) parse_address(argv[3], offset), parse_address(argv[4], size), e = board.erase(offset, size, p);
    else e = board.erase_all(p);
  }
  printf("%s\n", e.empty() ? "OK" : e.c_str());
  return e.empty() ? 0 : 1;
}
