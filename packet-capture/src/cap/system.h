#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace packetzero::cap {

// ---------- network interfaces ----------

struct Interface {
  enum class Kind { Ethernet, Wifi, Usb, Loopback, Bluetooth, Any, Demo, Other };
  std::string name;   // "eth0"
  Kind kind = Kind::Other;
  bool up = false;
  bool carrier = false;  // cable plugged in / associated
  int speed_mbps = 0;    // 0: unknown
  std::string mac;
  std::vector<std::string> addresses;  // "192.168.1.42/24", "fe80::1/64"
  std::string description;

  std::string kind_label() const;  // "Ethernet", "Wi-Fi", ...
  std::string state_label() const; // "1 Gb/s", "no cable", "down"
};

// Every interface libpcap can open plus the demo one (last). `sysfs` is /sys/class/net (tests pass another).
std::vector<Interface> list_interfaces(const std::string& sysfs = "/sys/class/net");
// The best default: an Ethernet port with a cable, then any Ethernet port, then the first up one.
std::string preferred_interface(const std::vector<Interface>& list);

// ---------- where captures are saved ----------

struct Volume {
  enum class Kind { Internal, Removable };
  Kind kind = Kind::Internal;
  std::string label;      // "SD card", "USB drive (SAMSUNG T7)"
  std::string device;     // "/dev/sda1" ("" for the SD card)
  std::string mount;      // mount point ("" when not mounted)
  std::string fstype;     // "vfat", "exfat", "ext4", "ntfs3"
  uint64_t size = 0, free = 0;
  bool writable = false;
  std::string dir() const;  // where captures go on it: <mount>/PacketZero, or ~/Captures on the SD card
};

// The SD card (home folder) first, then every USB drive, SSD or second card: mounted ones from
// `mounts` (/proc/mounts), and partitions under `sysblock` (/sys/class/block) that are not mounted.
std::vector<Volume> list_volumes(const std::string& home, const std::string& mounts = "/proc/mounts",
                                 const std::string& sysblock = "/sys/class/block");

// Mounts a partition with udisksctl (as the desktop does). Returns "" or an error with what to do.
std::string mount_volume(const Volume& v);
// Unmounts (and powers off when it can) so the drive can be pulled out safely.
std::string eject_volume(const Volume& v);

// Parses one /proc/mounts line ("/dev/sda1 /media/moo/T7 exfat rw,... 0 0"), decoding \040 escapes.
bool parse_mount_line(const std::string& line, std::string& dev, std::string& mnt, std::string& type);

// ---------- capture files ----------

struct CaptureFile {
  std::string path;
  std::string name;
  uint64_t size = 0;
  int64_t mtime = 0;
  std::string where;  // the volume label
};
std::vector<CaptureFile> list_capture_files(const std::vector<Volume>& volumes);

std::string free_space_label(const Volume& v);  // "12.3 GB free of 29.1 GB"

}  // namespace packetzero::cap
