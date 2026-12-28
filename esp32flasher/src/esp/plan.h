#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "esp/image.h"

// Which files go where in the flash, and whether that makes sense for the connected board.
namespace esp32flasher::esp {

// What is known about the connected board.
struct Target {
  const Chip* chip = nullptr;
  int revision = -1;                // major * 100 + minor, -1: unknown
  uint32_t flash_size = 0;
  std::vector<Partition> table;     // read from the board, may be empty
};

struct Part {
  std::string path, name;
  uint32_t offset = 0;
  std::shared_ptr<const Bytes> data;
  Image image;
  bool fixed = false;  // the address was given, not proposed
  uint32_t end() const { return offset + static_cast<uint32_t>(data->size()); }
};

struct Plan {
  std::vector<Part> parts;
  bool erase_all = false;
  bool restore = false;     // a backup: goes back as it is, whatever is in it
  std::vector<Part> boot;   // written last: makes the board start the program written now (0 or 1 entries)
};

// Loads one .bin and proposes its address on this board.
std::string add_file(Plan& plan, const std::string& path, const Target& target);
// Loads what an ESP-IDF build describes in flasher_args.json.
std::string load_flasher_args(Plan& plan, const std::string& path, const Target& target);
// Files next to a program that belong to it (bootloader, partition table, boot_app0):
// Arduino, PlatformIO and ESP-IDF names. Empty when the set isn't complete.
std::vector<std::string> companions(const std::string& program_path);
// Puts programs in the slot the partition table gives (the plan's own table, else the board's), sorts by
// address and works out the boot choice. Call after every change.
void settle(Plan& plan, const Target& target);

// Why the plan can't be written ("" when it can).
std::string problem(const Plan& plan, const Target& target);
// What a person should know before writing: "Saved settings on the board are erased".
std::vector<std::string> notes(const Plan& plan, const Target& target);

bool parse_address(const std::string& text, uint32_t& out);  // "0x10000", "10000" (hex), "64K"

}  // namespace esp32flasher::esp
