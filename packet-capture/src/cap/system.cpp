#include "cap/system.h"

#include <pcap/pcap.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "cap/capture.h"
#include "cap/dissect.h"
#include "cap/packets.h"
#include "core/log.h"

namespace fs = std::filesystem;

namespace packetzero::cap {

namespace {

std::string read_line(const std::string& path) {
  std::ifstream f(path);
  std::string s;
  if (f) std::getline(f, s);
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
  return s;
}

bool exists(const std::string& p) {
  std::error_code ec;
  return fs::exists(p, ec);
}

std::string prefix_len(const sockaddr* mask) {
  if (!mask) return "";
  int bits = 0;
  if (mask->sa_family == AF_INET) {
    uint32_t m = ntohl(reinterpret_cast<const sockaddr_in*>(mask)->sin_addr.s_addr);
    while (m & 0x80000000u) ++bits, m <<= 1;
  } else if (mask->sa_family == AF_INET6) {
    const auto* a = reinterpret_cast<const sockaddr_in6*>(mask)->sin6_addr.s6_addr;
    for (int i = 0; i < 16; ++i) {
      uint8_t b = a[i];
      while (b & 0x80) ++bits, b = static_cast<uint8_t>(b << 1);
      if (a[i] != 0xff) break;
    }
  }
  return "/" + std::to_string(bits);
}

// Runs a command without a shell. Returns its exit code and output.
int run(const std::vector<std::string>& argv, std::string& out) {
  int pipefd[2];
  if (pipe(pipefd) != 0) return -1;
  const pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return -1;
  }
  if (pid == 0) {
    dup2(pipefd[1], 1);
    dup2(pipefd[1], 2);
    close(pipefd[0]);
    close(pipefd[1]);
    std::vector<char*> args;
    for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    execvp(args[0], args.data());
    _exit(127);
  }
  close(pipefd[1]);
  char buf[512];
  ssize_t n;
  while ((n = read(pipefd[0], buf, sizeof buf)) > 0) out.append(buf, static_cast<size_t>(n));
  close(pipefd[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

bool have_program(const char* name) {
  for (const char* dir : {"/usr/bin/", "/bin/", "/usr/sbin/", "/sbin/", "/usr/local/bin/"})
    if (access((std::string(dir) + name).c_str(), X_OK) == 0) return true;
  return false;
}

void fill_space(Volume& v, const std::string& path) {
  struct statvfs s {};
  if (statvfs(path.c_str(), &s) == 0) {
    v.size = static_cast<uint64_t>(s.f_blocks) * s.f_frsize;
    v.free = static_cast<uint64_t>(s.f_bavail) * s.f_frsize;
  }
}

// Label of a block device from /dev/disk/by-label, else its model from sysfs.
std::string device_name(const std::string& dev, const std::string& sysblock) {
  std::error_code ec;
  for (const auto& e : fs::directory_iterator("/dev/disk/by-label", ec)) {
    std::error_code ec2;
    if (fs::canonical(e.path(), ec2).string() == dev) {
      std::string l = e.path().filename().string();
      // udev escapes spaces as \x20
      size_t p;
      while ((p = l.find("\\x20")) != std::string::npos) l.replace(p, 4, " ");
      return l;
    }
  }
  std::string base = fs::path(dev).filename().string();
  std::string disk = base;
  while (!disk.empty() && std::isdigit(static_cast<unsigned char>(disk.back()))) disk.pop_back();
  if (disk.size() > 1 && disk.back() == 'p' && base.rfind("nvme", 0) == 0) disk.pop_back();
  std::string model = read_line(sysblock + "/" + disk + "/device/model");
  if (model.empty()) model = read_line(sysblock + "/" + base + "/device/model");
  return model;
}

bool is_external_block(const std::string& base) {
  // USB drives and SSDs show as sdX (also NVMe in a USB case); a second card reader as mmcblk1+.
  if (base.rfind("sd", 0) == 0) return true;
  if (base.rfind("nvme", 0) == 0) return true;
  if (base.rfind("mmcblk", 0) == 0 && base.rfind("mmcblk0", 0) != 0) return true;
  return false;
}

}  // namespace

// ---------- interfaces ----------

std::string Interface::kind_label() const {
  switch (kind) {
    case Kind::Ethernet: return "Ethernet";
    case Kind::Wifi: return "Wi-Fi";
    case Kind::Usb: return "USB network";
    case Kind::Loopback: return "Loopback";
    case Kind::Bluetooth: return "Bluetooth";
    case Kind::Any: return "All interfaces";
    case Kind::Demo: return "Demo traffic";
    default: return "Network";
  }
}

std::string Interface::state_label() const {
  if (kind == Kind::Demo) return "simulated";
  if (kind == Kind::Any) return "";
  if (!up) return "down";
  if (!carrier && (kind == Kind::Ethernet || kind == Kind::Usb)) return "no cable";
  if (!carrier && kind == Kind::Wifi) return "not connected";
  if (speed_mbps >= 1000) return std::to_string(speed_mbps / 1000) + (speed_mbps % 1000 ? "." + std::to_string(speed_mbps % 1000 / 100) : "") + " Gb/s";
  if (speed_mbps > 0) return std::to_string(speed_mbps) + " Mb/s";
  return "up";
}

std::vector<Interface> list_interfaces(const std::string& sysfs) {
  std::vector<Interface> out;
  std::map<std::string, size_t> index;
  pcap_if_t* all = nullptr;
  char err[PCAP_ERRBUF_SIZE] = {0};
  if (pcap_findalldevs(&all, err) == 0) {
    for (pcap_if_t* d = all; d; d = d->next) {
      Interface i;
      i.name = d->name;
      if (d->description) i.description = d->description;
      for (pcap_addr_t* a = d->addresses; a; a = a->next) {
        if (!a->addr) continue;
        if (a->addr->sa_family == AF_INET) {
          i.addresses.push_back(ipv4_str(reinterpret_cast<const uint8_t*>(&reinterpret_cast<sockaddr_in*>(a->addr)->sin_addr)) +
                                prefix_len(a->netmask));
        } else if (a->addr->sa_family == AF_INET6) {
          i.addresses.push_back(ipv6_str(reinterpret_cast<sockaddr_in6*>(a->addr)->sin6_addr.s6_addr) + prefix_len(a->netmask));
        }
      }
      i.up = d->flags & PCAP_IF_UP;
      if (d->flags & PCAP_IF_LOOPBACK) i.kind = Interface::Kind::Loopback;
      index[i.name] = out.size();
      out.push_back(std::move(i));
    }
    pcap_freealldevs(all);
  } else {
    log::warn("pcap_findalldevs: %s", err);
  }
  // Interfaces pcap missed (it lists only ones it may open on some systems).
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(sysfs, ec)) {
    const std::string n = e.path().filename().string();
    if (!index.count(n)) {
      Interface i;
      i.name = n;
      index[n] = out.size();
      out.push_back(std::move(i));
    }
  }
  for (auto& i : out) {
    const std::string base = sysfs + "/" + i.name;
    if (i.name == "any") {
      i.kind = Interface::Kind::Any;
      i.up = true;
      continue;
    }
    if (!exists(base)) {
      // bluetooth-monitor, nflog, nfqueue, dbus-*: pcap pseudo devices.
      if (i.name.rfind("bluetooth", 0) == 0) i.kind = Interface::Kind::Bluetooth;
      continue;
    }
    const std::string type = read_line(base + "/type");
    const std::string oper = read_line(base + "/operstate");
    const std::string flags = read_line(base + "/flags");
    if (!flags.empty()) i.up = (std::stoul(flags, nullptr, 16) & 1) != 0;
    i.carrier = read_line(base + "/carrier") == "1" || oper == "up";
    const std::string speed = read_line(base + "/speed");
    if (!speed.empty() && speed[0] != '-') i.speed_mbps = std::atoi(speed.c_str());
    i.mac = read_line(base + "/address");
    if (type == "772") {
      i.kind = Interface::Kind::Loopback;
    } else if (exists(base + "/wireless") || exists(base + "/phy80211")) {
      i.kind = Interface::Kind::Wifi;
    } else if (type == "1") {
      std::error_code ec2;
      const std::string dev = fs::canonical(base + "/device", ec2).string();
      i.kind = dev.find("/usb") != std::string::npos ? Interface::Kind::Usb : Interface::Kind::Ethernet;
    }
    if (i.kind == Interface::Kind::Usb && (i.name.rfind("eth", 0) == 0 || i.name.rfind("en", 0) == 0)) {
      // A USB Ethernet adapter is still an Ethernet port for the person.
      i.description = "USB Ethernet adapter";
      i.kind = Interface::Kind::Ethernet;
    }
  }
  // Ethernet first, then Wi-Fi, USB, other, Any, loopback.
  const auto rank = [](const Interface& i) {
    switch (i.kind) {
      case Interface::Kind::Ethernet: return 0;
      case Interface::Kind::Usb: return 1;
      case Interface::Kind::Wifi: return 2;
      case Interface::Kind::Other: return 3;
      case Interface::Kind::Any: return 4;
      case Interface::Kind::Bluetooth: return 5;
      case Interface::Kind::Loopback: return 6;
      default: return 7;
    }
  };
  std::stable_sort(out.begin(), out.end(), [&](const Interface& a, const Interface& b) {
    if (rank(a) != rank(b)) return rank(a) < rank(b);
    return a.name < b.name;
  });
  // Drop pcap pseudo devices nobody wants on a handheld.
  out.erase(std::remove_if(out.begin(), out.end(), [](const Interface& i) {
              return i.name.rfind("nflog", 0) == 0 || i.name.rfind("nfqueue", 0) == 0 || i.name.rfind("dbus", 0) == 0;
            }),
            out.end());
  Interface demo;
  demo.name = kDemoInterface;
  demo.kind = Interface::Kind::Demo;
  demo.up = demo.carrier = true;
  demo.description = "Built-in sample traffic";
  out.push_back(demo);
  return out;
}

std::string preferred_interface(const std::vector<Interface>& list) {
  for (const auto& i : list)
    if (i.kind == Interface::Kind::Ethernet && i.up && i.carrier) return i.name;
  for (const auto& i : list)
    if (i.kind == Interface::Kind::Ethernet) return i.name;
  for (const auto& i : list)
    if (i.up && i.carrier && i.kind != Interface::Kind::Loopback && i.kind != Interface::Kind::Demo &&
        i.kind != Interface::Kind::Any)
      return i.name;
  return list.empty() ? std::string(kDemoInterface) : list.front().name;
}

// ---------- volumes ----------

std::string Volume::dir() const {
  if (kind == Kind::Internal) return mount;  // already the Captures folder
  return mount + "/PacketZero";
}

bool parse_mount_line(const std::string& line, std::string& dev, std::string& mnt, std::string& type) {
  std::istringstream ss(line);
  if (!(ss >> dev >> mnt >> type)) return false;
  const auto unescape = [](std::string s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
      if (s[i] == '\\' && i + 3 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1]))) {
        o += static_cast<char>(std::stoi(s.substr(i + 1, 3), nullptr, 8));
        i += 3;
      } else {
        o += s[i];
      }
    }
    return o;
  };
  dev = unescape(dev);
  mnt = unescape(mnt);
  return true;
}

std::vector<Volume> list_volumes(const std::string& home, const std::string& mounts, const std::string& sysblock) {
  std::vector<Volume> out;
  Volume sd;
  sd.kind = Volume::Kind::Internal;
  sd.label = "SD card";
  sd.mount = home + "/Captures";
  std::error_code ec;
  fs::create_directories(sd.mount, ec);
  sd.writable = access(sd.mount.c_str(), W_OK) == 0;
  fill_space(sd, exists(sd.mount) ? sd.mount : home);
  sd.fstype = "ext4";
  out.push_back(sd);

  std::map<std::string, bool> mounted_devs, seen_mounts;
  std::ifstream f(mounts);
  std::string line;
  while (std::getline(f, line)) {
    std::string dev, mnt, type;
    if (!parse_mount_line(line, dev, mnt, type)) continue;
    if (dev.rfind("/dev/", 0) != 0) continue;
    const std::string base = fs::path(dev).filename().string();
    mounted_devs[base] = true;
    const bool media = mnt.rfind("/media/", 0) == 0 || mnt.rfind("/mnt", 0) == 0 || mnt.rfind("/run/media/", 0) == 0;
    if (!is_external_block(base) && !media) continue;
    if (mnt == "/" || mnt.rfind("/boot", 0) == 0) continue;
    // Read-only images (squashfs, overlays) are not drives to save to.
    std::istringstream rest(line);
    std::string f1, f2, f3, opts;
    rest >> f1 >> f2 >> f3 >> opts;
    if (type == "squashfs" || type == "overlay" || type == "tmpfs" || opts.rfind("ro,", 0) == 0 || opts == "ro") continue;
    if (seen_mounts.count(dev)) continue;  // bind mounts of the same drive
    Volume v;
    v.kind = Volume::Kind::Removable;
    v.device = dev;
    v.mount = mnt;
    v.fstype = type;
    std::string name = device_name(dev, sysblock);
    if (name.empty()) name = fs::path(mnt).filename().string();
    v.label = (base.rfind("mmcblk", 0) == 0 ? "Card " : "USB drive ") + std::string("(") + name + ")";
    v.writable = access(mnt.c_str(), W_OK) == 0;
    fill_space(v, mnt);
    if (v.size == 0) continue;  // not a real filesystem we can use
    seen_mounts[dev] = true;
    out.push_back(v);
  }
  // Partitions that are not mounted yet.
  std::vector<std::string> names;
  for (const auto& e : fs::directory_iterator(sysblock, ec)) names.push_back(e.path().filename().string());
  std::sort(names.begin(), names.end());
  for (const auto& base : names) {
    if (!is_external_block(base) || mounted_devs.count(base)) continue;
    const bool is_partition = exists(sysblock + "/" + base + "/partition");
    if (!is_partition) {
      // A whole disk: only offer it when it has no partitions (a "superfloppy" stick).
      bool has_parts = false;
      for (const auto& other : names)
        if (other != base && other.rfind(base, 0) == 0) has_parts = true;
      if (has_parts) continue;
      if (read_line(sysblock + "/" + base + "/size") == "0") continue;  // empty card reader
    }
    Volume v;
    v.kind = Volume::Kind::Removable;
    v.device = "/dev/" + base;
    std::string name = device_name(v.device, sysblock);
    if (name.empty()) name = base;
    v.label = "USB drive (" + name + ")";
    const std::string sectors = read_line(sysblock + "/" + base + "/size");
    if (!sectors.empty()) v.size = std::stoull(sectors) * 512;
    out.push_back(v);
  }
  return out;
}

std::string mount_volume(const Volume& v) {
  if (v.device.empty()) return "Nothing to mount";
  if (!have_program("udisksctl")) {
    return "Can't mount by itself (udisks2 is not installed). Over SSH run: sudo mkdir -p /mnt/usb && sudo mount -o "
           "uid=$(id -u),gid=$(id -g) " +
           v.device + " /mnt/usb";
  }
  std::string out;
  const int rc = run({"udisksctl", "mount", "--no-user-interaction", "-b", v.device}, out);
  if (rc != 0) {
    log::warn("udisksctl mount %s: %s", v.device.c_str(), out.c_str());
    if (out.find("NotAuthorized") != std::string::npos)
      return "Not allowed to mount. Over SSH run: udisksctl mount -b " + v.device;
    return out.empty() ? "Mount failed" : out;
  }
  return {};
}

std::string eject_volume(const Volume& v) {
  if (v.device.empty() || v.mount.empty()) return "Not mounted";
  sync();
  if (!have_program("udisksctl")) return "Unmount over SSH: sudo umount " + v.mount;
  std::string out;
  if (run({"udisksctl", "unmount", "--no-user-interaction", "-b", v.device}, out) != 0)
    return out.empty() ? "Unmount failed (a file is still open?)" : out;
  std::string disk = v.device;
  while (!disk.empty() && std::isdigit(static_cast<unsigned char>(disk.back()))) disk.pop_back();
  std::string ignored;
  if (disk.rfind("/dev/sd", 0) == 0) run({"udisksctl", "power-off", "--no-user-interaction", "-b", disk}, ignored);
  return {};
}

std::vector<CaptureFile> list_capture_files(const std::vector<Volume>& volumes) {
  std::vector<CaptureFile> out;
  for (const auto& v : volumes) {
    if (v.mount.empty()) continue;
    std::vector<std::string> dirs{v.dir()};
    if (v.kind == Volume::Kind::Removable) dirs.push_back(v.mount);  // files copied to the drive's top folder
    for (const auto& d : dirs) {
      std::error_code ec;
      for (const auto& e : fs::directory_iterator(d, ec)) {
        std::error_code ec2;
        if (!e.is_regular_file(ec2)) continue;
        const std::string ext = e.path().extension().string();
        if (ext != ".pcap" && ext != ".pcapng" && ext != ".cap" && ext != ".PCAP" && ext != ".PCAPNG") continue;
        CaptureFile c;
        c.path = e.path().string();
        c.name = e.path().filename().string();
        c.size = e.file_size(ec2);
        struct stat st {};
        if (stat(c.path.c_str(), &st) == 0) c.mtime = st.st_mtime;
        c.where = v.label;
        out.push_back(c);
      }
    }
  }
  std::sort(out.begin(), out.end(), [](const CaptureFile& a, const CaptureFile& b) { return a.mtime > b.mtime; });
  return out;
}

std::string free_space_label(const Volume& v) {
  if (v.mount.empty()) return v.size ? human_bytes(v.size) + ", not mounted" : "not mounted";
  return human_bytes(v.free) + " free of " + human_bytes(v.size);
}

}  // namespace packetzero::cap
