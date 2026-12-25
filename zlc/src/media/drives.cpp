#include "media/drives.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "core/log.h"

namespace zlc::media {
namespace fs = std::filesystem;
namespace {

std::string read_line(const std::string& path) {
  std::ifstream f(path);
  std::string l;
  std::getline(f, l);
  while (!l.empty() && std::isspace(static_cast<unsigned char>(l.back()))) l.pop_back();
  return l;
}

bool exists(const std::string& p) {
  std::error_code ec;
  return fs::exists(p, ec);
}

// Runs a program and collects what it says. Killed after 20 seconds.
int run(const std::vector<std::string>& argv, std::string& out) {
  std::vector<char*> args;
  for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
  args.push_back(nullptr);
  int p[2];
  if (pipe2(p, O_CLOEXEC) != 0) return -1;
  const pid_t pid = fork();
  if (pid == 0) {
    const int null = open("/dev/null", O_RDONLY);
    dup2(null, 0);
    dup2(p[1], 1);
    dup2(p[1], 2);
    execvp(args[0], args.data());
    _exit(127);
  }
  close(p[1]);
  if (pid < 0) {
    close(p[0]);
    return -1;
  }
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  char buf[512];
  for (;;) {
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
    pollfd f{p[0], POLLIN, 0};
    if (left <= 0 || poll(&f, 1, static_cast<int>(left)) == 0) {
      kill(pid, SIGKILL);
      out += " (no answer)";
      break;
    }
    const ssize_t n = read(p[0], buf, sizeof(buf));
    if (n <= 0) break;
    out.append(buf, static_cast<size_t>(n));
  }
  close(p[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back()))) out.pop_back();
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

// USB drives and SSDs are sdX or nvmeX; a second card is mmcblk1. mmcblk0 is the system's card.
bool external(const std::string& base) {
  return base.rfind("sd", 0) == 0 || base.rfind("nvme", 0) == 0 || (base.rfind("mmcblk", 0) == 0 && base.rfind("mmcblk0", 0) != 0);
}

std::string name_of(const std::string& base, const std::string& sysblock) {
  std::error_code ec, e2;
  for (fs::directory_iterator it("/dev/disk/by-label", ec), end; !ec && it != end; it.increment(ec)) {
    if (fs::canonical(it->path(), e2).filename() != base) continue;
    std::string l = it->path().filename().string();
    for (size_t p; (p = l.find("\\x")) != std::string::npos && p + 3 < l.size();) {
      l.replace(p, 4, 1, static_cast<char>(std::strtol(l.substr(p + 2, 2).c_str(), nullptr, 16)));
    }
    return l;
  }
  std::string disk = base;
  while (!disk.empty() && std::isdigit(static_cast<unsigned char>(disk.back()))) disk.pop_back();
  if (disk.size() > 1 && disk.back() == 'p') disk.pop_back();
  const std::string model = read_line(sysblock + "/" + disk + "/device/model");
  return model.empty() ? read_line(sysblock + "/" + base + "/device/model") : model;
}

std::string unescape(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\\' && i + 3 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1]))) {
      o += static_cast<char>(std::strtol(s.substr(i + 1, 3).c_str(), nullptr, 8));
      i += 3;
    } else {
      o += s[i];
    }
  }
  return o;
}

// Tests put a pretend USB port into a folder of their own.
std::string mounts_file() {
  const char* d = std::getenv("ZLC_DRIVES");
  return d && *d ? std::string(d) + "/mounts" : "/proc/mounts";
}
std::string block_dir() {
  const char* d = std::getenv("ZLC_DRIVES");
  return d && *d ? std::string(d) + "/block" : "/sys/class/block";
}

std::string sudo_mount_point(const Drive& d) { return "/media/zlc-" + fs::path(d.device).filename().string(); }

}  // namespace

std::vector<Drive> list_drives(const std::string& mounts, const std::string& sysblock) {
  std::vector<Drive> out;
  std::set<std::string> mounted;
  std::ifstream f(mounts);
  std::string line;
  while (std::getline(f, line)) {
    std::istringstream ss(line);
    std::string dev, at, type;
    if (!(ss >> dev >> at >> type) || dev.rfind("/dev/", 0) != 0) continue;
    at = unescape(at);
    const std::string base = fs::path(unescape(dev)).filename().string();
    if (!external(base) || at == "/" || at.rfind("/boot", 0) == 0) {
      // The system may itself run from a USB drive.
      if (external(base)) mounted.insert(base);
      continue;
    }
    if (!exists(sysblock + "/" + base)) continue;             // pulled out, but still mounted
    if (!mounted.insert(base).second) continue;               // mounted twice
    Drive d;
    d.device = "/dev/" + base;
    d.mount = at;
    d.type = type;
    d.label = name_of(base, sysblock);
    if (d.label.empty()) d.label = fs::path(at).filename().string();
    struct statvfs s {};
    if (statvfs(at.c_str(), &s) == 0) {
      d.size = static_cast<uint64_t>(s.f_blocks) * s.f_frsize;
      d.free = static_cast<uint64_t>(s.f_bavail) * s.f_frsize;
    }
    out.push_back(std::move(d));
  }
  std::vector<std::string> names;
  std::error_code ec;
  for (fs::directory_iterator it(sysblock, ec), end; !ec && it != end; it.increment(ec)) names.push_back(it->path().filename().string());
  std::sort(names.begin(), names.end());
  for (const auto& base : names) {
    if (!external(base) || mounted.count(base) || base.find("boot") != std::string::npos) continue;
    const std::string dir = sysblock + "/" + base;
    const uint64_t bytes = std::strtoull(read_line(dir + "/size").c_str(), nullptr, 10) * 512;
    if (bytes < 1024 * 1024) continue;  // an empty card reader, or the stub of an extended partition
    if (!exists(dir + "/partition")) {
      // A whole disk: only when it has no partitions.
      if (std::any_of(names.begin(), names.end(), [&base](const std::string& o) { return o != base && o.rfind(base, 0) == 0; })) continue;
    }
    // Small system partitions of a disk that was formatted by Windows or macOS.
    if (bytes < 300u * 1024 * 1024 && std::any_of(names.begin(), names.end(), [&](const std::string& o) {
          return o != base && o.size() == base.size() && o.compare(0, o.size() - 1, base, 0, base.size() - 1) == 0 && exists(sysblock + "/" + o + "/partition");
        }))
      continue;
    Drive d;
    d.device = "/dev/" + base;
    d.label = name_of(base, sysblock);
    if (d.label.empty()) d.label = base;
    d.size = bytes;
    out.push_back(std::move(d));
  }
  return out;
}

std::string mount_drive(const Drive& d) {
  std::string said;
  const int rc = run({"udisksctl", "mount", "--no-user-interaction", "-b", d.device}, said);
  if (rc == 0 || said.find("already mounted") != std::string::npos) return {};
  log::warn("mounting %s with udisks: %s", d.device.c_str(), rc == 127 ? "not installed" : said.c_str());
  // Apps started by the launcher do not count as sitting at the screen, so udisks may want a password.
  const std::string at = sudo_mount_point(d);
  std::string more;
  int sudo = run({"sudo", "-n", "mkdir", "-p", at}, more);
  if (sudo == 0) {
    more.clear();
    // Owned by us where the drive has no owners of its own (FAT, exFAT, NTFS).
    const std::string us = "uid=" + std::to_string(getuid()) + ",gid=" + std::to_string(getgid()) + ",nosuid,nodev";
    const std::vector<std::vector<std::string>> ways = {{"-o", us}, {"-t", "ntfs3", "-o", us}, {"-o", "nosuid,nodev"}};
    for (const auto& way : ways) {
      std::vector<std::string> cmd = {"sudo", "-n", "mount"};
      cmd.insert(cmd.end(), way.begin(), way.end());
      cmd.push_back(d.device);
      cmd.push_back(at);
      more.clear();
      if ((sudo = run(cmd, more)) == 0) break;
    }
  }
  if (sudo == 0) return {};
  log::warn("mounting %s with sudo: %s", d.device.c_str(), more.c_str());
  const std::string all = said + more;
  if (all.find("unknown filesystem") != std::string::npos || all.find("not a mountable filesystem") != std::string::npos)
    return "The drive's format is not known here";
  if (all.find("NotAuthorized") != std::string::npos || more.find("password") != std::string::npos)
    return "Not allowed to mount. Over SSH: udisksctl mount -b " + d.device;
  return "Could not be mounted: " + (more.empty() ? said : more).substr(0, 120);
}

std::string unmount_drive(const Drive& d) {
  std::string said;
  if (d.mount == sudo_mount_point(d)) {
    if (run({"sudo", "-n", "umount", d.mount}, said) != 0) return said.empty() ? "Could not be unmounted" : said;
    run({"sudo", "-n", "rmdir", d.mount}, said);
    return {};
  }
  if (run({"udisksctl", "unmount", "--no-user-interaction", "-b", d.device}, said) != 0) {
    log::warn("unmounting %s: %s", d.device.c_str(), said.c_str());
    return said.find("busy") != std::string::npos ? "The drive is still in use" : "Could not be unmounted";
  }
  return {};
}

DriveWatch::DriveWatch(bool mount) : mount_(mount) {
  thread_ = std::thread([this] { loop(); });
}

DriveWatch::~DriveWatch() {
  stop_ = true;
  thread_.join();
}

std::vector<Drive> DriveWatch::drives() {
  std::lock_guard<std::mutex> lock(mutex_);
  return drives_;
}

void DriveWatch::eject(const std::string& device) {
  std::lock_guard<std::mutex> lock(mutex_);
  eject_.push_back(device);
}

void DriveWatch::retry(const std::string& device) {
  std::lock_guard<std::mutex> lock(mutex_);
  leave_.erase(device);
}

bool DriveWatch::gone(const std::string& path) {
  if (path.empty() || path[0] != '/') return false;
  std::lock_guard<std::mutex> lock(mutex_);
  for (const Drive& d : drives_) {
    if (d.mount.empty() || path.rfind(d.mount + "/", 0) != 0) continue;
    return !exists(block_dir() + "/" + fs::path(d.device).filename().string());
  }
  for (const auto& at : lost_) {
    if (path.rfind(at + "/", 0) == 0) return true;
  }
  return access(path.c_str(), R_OK) != 0;
}

void DriveWatch::loop() {
  std::map<std::string, std::string> problems;
  std::set<std::string> waited;
  while (!stop_) {
    std::vector<std::string> eject;
    std::set<std::string> leave;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      eject.swap(eject_);
      leave = leave_;
    }
    std::vector<Drive> now = list_drives(mounts_file(), block_dir());
    bool again = false;
    for (const Drive& d : now) {
      if (!d.mount.empty() && std::find(eject.begin(), eject.end(), d.device) != eject.end()) {
        problems[d.device] = unmount_drive(d);
        std::lock_guard<std::mutex> lock(mutex_);
        leave_.insert(d.device);
        ours_.erase(d.device);
        again = true;
      } else if (mount_ && d.mount.empty() && !leave.count(d.device)) {
        // The desktop mounts drives, too, when a monitor is connected: let it go first.
        if (waited.insert(d.device).second) continue;
        const std::string why = mount_drive(d);
        problems[d.device] = why;
        std::lock_guard<std::mutex> lock(mutex_);
        if (why.empty()) ours_.insert(d.device);
        else leave_.insert(d.device);
        again = true;
      }
    }
    if (again) now = list_drives(mounts_file(), block_dir());
    for (Drive& d : now) {
      if (const auto p = problems.find(d.device); p != problems.end()) d.problem = p->second;
    }
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (now != drives_) {
        for (const Drive& d : drives_) {
          const bool there = std::any_of(now.begin(), now.end(), [&d](const Drive& n) { return n.device == d.device; });
          if (there) continue;
          if (!d.mount.empty()) lost_.insert(d.mount);
          log::info("drive %s (%s) is gone", d.device.c_str(), d.label.c_str());
          problems.erase(d.device);
          waited.erase(d.device);
          leave_.erase(d.device);  // the next one in the port is a new one
          if (ours_.erase(d.device) && d.mount == sudo_mount_point(d)) {
            std::string said;
            run({"sudo", "-n", "umount", "-l", d.mount}, said);
            run({"sudo", "-n", "rmdir", d.mount}, said);
          }
        }
        for (const Drive& d : now) lost_.erase(d.mount);
        for (const Drive& d : now) log::info("drive %s (%s) %s %s", d.device.c_str(), d.label.c_str(), d.type.c_str(), d.mount.empty() ? d.problem.c_str() : d.mount.c_str());
        drives_ = now;
        ++generation_;
      }
    }
    for (int i = 0; i < 15 && !stop_; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      std::lock_guard<std::mutex> lock(mutex_);
      if (!eject_.empty()) break;
    }
  }
  // What we mounted goes with us, so the drive can be pulled out afterwards.
  for (const Drive& d : drives_) {
    if (ours_.count(d.device) && !d.mount.empty()) unmount_drive(d);
  }
}

}  // namespace zlc::media
