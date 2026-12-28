#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace fieldrack {

std::string home_dir();
// "" when it worked. Writes to a temporary file first, so a file is never half written.
std::string write_file(const std::string& path, const std::string& text, bool secret = false);  // secret: only for its owner
bool read_file(const std::string& path, std::string& text, size_t limit = 32u << 20);
bool make_dirs(const std::string& path);

// The SD card or a USB drive, for exchanging files with a computer.
struct Volume {
  bool removable = false;
  std::string label;    // "SD card", "USB drive (SAMSUNG T7)"
  std::string device;   // "/dev/sda1"
  std::string mount;    // "" when not mounted
  bool writable = false;
  std::string dir() const;  // <mount>/FieldRack, or ~/FieldRack on the SD card
};
std::vector<Volume> list_volumes(const std::string& home, const std::string& mounts = "/proc/mounts", const std::string& sysblock = "/sys/class/block");
std::string mount_volume(const Volume& v);  // with udisksctl, as the desktop does

struct FoundFile {
  std::string path, name, where;
  int64_t mtime = 0;
};
// Files with this ending in the volumes' FieldRack folders, on top of USB drives and in ~/Downloads. Newest first.
std::vector<FoundFile> find_files(const std::string& ending);

}  // namespace fieldrack
