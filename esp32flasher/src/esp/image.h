#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "esp/chips.h"

// What is inside a .bin file: a program, a bootloader, a partition table, or a whole flash image.
namespace esp32flasher::esp {

using Bytes = std::vector<uint8_t>;

constexpr uint32_t kTableOffset = 0x8000;  // where the partition table normally lives
constexpr uint32_t kTableSize = 0xC00;
constexpr uint32_t kSector = 0x1000;

struct Partition {
  std::string label;
  uint8_t type = 0, subtype = 0;
  uint32_t offset = 0, size = 0;
  bool encrypted = false;
  bool is_app() const { return type == 0; }
  bool is_ota_data() const { return type == 1 && subtype == 0; }
  std::string type_name() const;  // "app (ota_0)", "settings (nvs)"
};

// Empty when the bytes are not a partition table.
std::vector<Partition> parse_partitions(const uint8_t* data, size_t size);
// The first program slot (the factory one, then ota_0, ota_1, ...) with room for `size` bytes. nullptr: none.
const Partition* program_slot(const std::vector<Partition>& table, uint64_t size = 0);
const Partition* ota_data(const std::vector<Partition>& table);

enum class Kind { Data, App, Bootloader, Table, OtaData, Whole };

struct Image {
  Kind kind = Kind::Data;
  const Chip* chip = nullptr;   // the chip it was built for, when the file says so
  uint32_t base = 0;            // Whole: the flash address of the file's first byte
  std::string name, version, built;  // from the program's description
  int min_revision = 0;         // chip revision it needs, major * 100 + minor
  uint32_t flash_size = 0;      // flash size it was built for
  std::string damage;           // why it can't be right ("" when it looks fine)
  bool old_hash = false;        // the bootloader's SHA-256 doesn't match, its checksum does (see image.cpp)
  std::vector<Partition> table; // Table, Whole
  std::string kind_name() const;
};

Image analyze(const Bytes& data);
bool is_blank(const Bytes& data);  // nothing but 0xFF, like erased flash
// The chip a file was made for, from its first bytes only. nullptr: it doesn't say.
const Chip* peek_chip(const std::string& path);

struct Sha256 {
  Sha256();
  void update(const uint8_t* data, size_t n);
  void finish(uint8_t out[32]);

 private:
  void block(const uint8_t* p);
  uint32_t h_[8];
  uint8_t buf_[64];
  uint64_t total_ = 0;
};

std::string size_text(uint64_t bytes);   // "1.4 MB"
std::string hex(uint32_t v);             // "0x10000"

}  // namespace esp32flasher::esp
