#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zutty {

std::string home_dir();
// "" when it worked. Writes to a temporary file first, so a file is never half written.
// `secret`: only this user may read it.
std::string write_file(const std::string& path, const std::string& text, bool secret = false);
bool read_file(const std::string& path, std::string& text, size_t limit = 32u << 20);
bool have_program(const char* name);
// Runs a command without a shell. Returns its exit code (-1: it did not start) and what it printed.
int run(const std::vector<std::string>& argv, std::string& out);
bool make_dirs(const std::string& path);

// The SD card or a USB drive, for exchanging files with a computer.
struct Volume {
  bool removable = false;
  std::string label;    // "SD card", "USB drive (SAMSUNG T7)"
  std::string device;   // "/dev/sda1"
  std::string mount;    // "" when not mounted
  bool writable = false;
  std::string dir() const;  // <mount>/Zutty, or ~/Zutty on the SD card
};
std::vector<Volume> list_volumes(const std::string& home, const std::string& mounts = "/proc/mounts", const std::string& sysblock = "/sys/class/block");
std::string mount_volume(const Volume& v);  // with udisksctl, as the desktop does

}  // namespace zutty
