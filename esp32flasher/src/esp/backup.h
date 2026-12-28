#pragma once

#include <string>
#include <vector>

#include "core/files.h"
#include "esp/plan.h"

// Backups of whole boards, as "Back up" saves them: esp32-c3_663134_backup_2026-12-27_124241.bin
namespace esp32flasher::esp {

struct Backup {
  std::string path, name;
  std::string place;           // "SD card", "USB drive (SAMSUNG)"
  const Chip* chip = nullptr;  // from the name
  std::string board;           // the last six digits of the board's MAC address
  std::string time;            // "2026-12-27 12:42"
  uint64_t size = 0;
  bool blank = false;          // made from an erased board
  bool fits(const Target& t) const { return !blank && chip == t.chip && size <= t.flash_size; }
  bool same_board(const std::string& mac) const;
};

std::string backup_name(const Chip& chip, const std::string& mac, const std::string& what, const std::string& stamp);
bool parse_backup_name(const std::string& name, Backup& out);
// All backups on these places. First the ones of this board, then of other boards with its chip, then the rest;
// the newest first.
std::vector<Backup> find_backups(const std::vector<Volume>& places, const Target& target, const std::string& mac);
// The plan that puts a backup back, byte for byte. Refuses files that aren't a whole flash.
std::string load_backup(Plan& plan, const std::string& path, const Target& target);

}  // namespace esp32flasher::esp
