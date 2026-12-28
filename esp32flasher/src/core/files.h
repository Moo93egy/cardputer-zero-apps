#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace esp32flasher {

std::string home_dir();
// "" when it worked. Writes to a temporary file first, so a file is never half written.
std::string write_file(const std::string& path, const std::string& text);
bool read_file(const std::string& path, std::string& text, size_t limit = 32u << 20);
bool make_dirs(const std::string& path);
// Up to 0.1.3 the app was called ZeroFlasher. Moves its settings and its folder with the backups to the new
// names, once, and only when they are really this app's. Returns what it did, for the log ("" for nothing).
std::string adopt_old_name(const std::string& home);

// The SD card or a USB drive, for exchanging files with a computer.
struct Volume {
  bool removable = false;
  std::string label;    // "SD card", "USB drive (SAMSUNG T7)"
  std::string device;   // "/dev/sda1"
  std::string mount;    // "" when not mounted
  bool writable = false;
  std::string dir() const;  // <mount>/ESP32Flasher, or ~/ESP32Flasher on the SD card
};
std::vector<Volume> list_volumes(const std::string& home, const std::string& mounts = "/proc/mounts", const std::string& sysblock = "/sys/class/block");
std::string mount_volume(const Volume& v);  // with udisksctl, as the desktop does

}  // namespace esp32flasher
