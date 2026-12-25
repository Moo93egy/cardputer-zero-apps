// Where files can be: the SD card and drives on the USB port (sticks, SSDs, card readers).
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace zlc::media {

struct Drive {
  std::string device;  // "/dev/sda1"
  std::string label;   // "SAMSUNG T7"
  std::string mount;   // empty: not mounted (see problem)
  std::string type;    // "exfat"
  uint64_t size = 0, free = 0;
  std::string problem;  // why it could not be mounted
  bool operator==(const Drive& o) const { return device == o.device && mount == o.mount && problem == o.problem; }
};

// Mounted drives from `mounts`, and partitions in `sysblock` that are not mounted. The system's own card is left out.
std::vector<Drive> list_drives(const std::string& mounts = "/proc/mounts", const std::string& sysblock = "/sys/class/block");
// "" or what went wrong. udisks mounts it as the desktop would; when it does not let us, sudo is tried without asking.
std::string mount_drive(const Drive& d);
std::string unmount_drive(const Drive& d);

// Watches the USB port on a thread of its own, since a slow or broken drive can block for seconds, and mounts what is
// plugged in.
class DriveWatch {
 public:
  explicit DriveWatch(bool mount = true);
  ~DriveWatch();
  std::vector<Drive> drives();
  // Goes up with every change.
  int generation() const { return generation_; }
  // The drive with this file was pulled out (or never was there).
  bool gone(const std::string& path);
  // Unmounts in the background, for pulling it out safely. The result shows up in drives().
  void eject(const std::string& device);
  // Mounts it again, or tries again after a problem.
  void retry(const std::string& device);

 private:
  void loop();
  std::mutex mutex_;
  std::vector<Drive> drives_;
  std::set<std::string> leave_;     // ejected or failed: not mounted again by itself
  std::set<std::string> lost_;      // mount points of drives that were pulled out; the system may still show them
  std::set<std::string> ours_;      // mounted by us
  std::vector<std::string> eject_;  // to do
  std::atomic<int> generation_{0};
  std::atomic<bool> stop_{false};
  bool mount_;
  std::thread thread_;
};

}  // namespace zlc::media
