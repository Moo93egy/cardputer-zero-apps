// USB drives: files come from them and messages go to them. Everything here may take long: use a worker thread.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sitebox::ui {

struct Drive {
  std::string label;   // "SANDISK"
  std::string device;  // "/dev/sda1"
  std::string mount;   // "": not mounted yet
};
std::vector<Drive> list_drives(const std::string& mounts = "/proc/mounts", const std::string& sysblock = "/sys/class/block");
std::string mount_drive(Drive& d);        // "" or what to do
std::string eject_drive(const Drive& d);  // writes everything out, so that it can be pulled

struct DriveFile {
  std::string name;
  bool folder = false;
  uint64_t size = 0;
};
std::vector<DriveFile> list_folder(const std::string& path);

struct Progress {
  std::atomic<uint64_t> done{0}, size{0};
  std::atomic<bool> stop{false};
};
// Copies one file, first under a hidden name. "" or what went wrong.
std::string copy_file(const std::string& from, const std::string& to, Progress& p);

std::string human_bytes(uint64_t b);

}  // namespace sitebox::ui
