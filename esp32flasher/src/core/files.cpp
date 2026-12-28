#include "core/files.h"

#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "core/log.h"

namespace fs = std::filesystem;

namespace esp32flasher {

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

bool is_external_block(const std::string& base) {
  // USB drives and SSDs show as sdX (also NVMe in a USB case); a second card reader as mmcblk1+.
  if (base.rfind("sd", 0) == 0) return true;
  if (base.rfind("nvme", 0) == 0) return true;
  if (base.rfind("mmcblk", 0) == 0 && base.rfind("mmcblk0", 0) != 0) return true;
  return false;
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

}  // namespace

std::string home_dir() {
  if (const char* h = getenv("HOME"); h && *h) return h;
  const passwd* p = getpwuid(getuid());
  return p && p->pw_dir ? p->pw_dir : "/tmp";
}

bool make_dirs(const std::string& path) {
  std::error_code ec;
  fs::create_directories(path, ec);
  return fs::is_directory(path, ec);
}

std::string write_file(const std::string& path, const std::string& text) {
  if (!make_dirs(fs::path(path).parent_path().string())) return "Can't create the folder " + fs::path(path).parent_path().string();
  const std::string tmp = path + ".tmp";
  const int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (fd < 0) return "Can't write there: " + std::string(strerror(errno));
  size_t done = 0;
  while (done < text.size()) {
    const ssize_t n = write(fd, text.data() + done, text.size() - done);
    if (n <= 0) break;
    done += static_cast<size_t>(n);
  }
  const bool ok = done == text.size() && fsync(fd) == 0;
  const int err = errno;
  close(fd);
  if (ok && rename(tmp.c_str(), path.c_str()) == 0) return "";
  unlink(tmp.c_str());
  return "Writing failed: " + std::string(strerror(ok ? errno : err));
}

bool read_file(const std::string& path, std::string& text, size_t limit) {
  std::error_code ec;
  const auto size = fs::file_size(path, ec);
  if (ec || size > limit) return false;
  std::ifstream f(path, std::ios::binary);
  std::ostringstream s;
  s << f.rdbuf();
  text = s.str();
  return static_cast<bool>(f);
}

std::string adopt_old_name(const std::string& home) {
  const fs::path old_settings = home + "/.config/zeroflasher", settings = home + "/.config/esp32flasher";
  const fs::path old_files = home + "/ZeroFlasher", files = home + "/ESP32Flasher";
  std::error_code ec;
  // Another app may be called Zero Flasher and use the same folders. Every start of ours wrote this line to its log.
  std::string log;
  if (exists(settings.string()) || !read_file((old_settings / "zeroflasher.log").string(), log, 4 << 20)) return "";
  if (log.find(" starting, data in " + old_settings.string() + "\n") == std::string::npos) return "";
  std::string done;
  // An empty folder of the new name is no reason to leave the files behind. This fails when it isn't empty.
  fs::remove(files, ec);
  if (exists(old_files.string()) && !exists(files.string())) {
    fs::rename(old_files, files, ec);
    done += ec ? "the files stay in ~/ZeroFlasher (" + ec.message() + "); " : "~/ZeroFlasher is now ~/ESP32Flasher; ";
  }
  fs::rename(old_settings, settings, ec);
  if (ec) return done + "the settings stay behind (" + ec.message() + ")";
  std::string text;
  if (read_file((settings / "settings.json").string(), text, 1 << 16)) {
    const std::string from = old_files.string(), to = files.string();
    if (const size_t at = text.find("\"" + from); at != std::string::npos && exists(to)) {
      text.replace(at + 1, from.size(), to);
      write_file((settings / "settings.json").string(), text);
    }
  }
  return done + "settings taken over";
}

std::string Volume::dir() const { return removable ? mount + "/ESP32Flasher" : mount; }

std::vector<Volume> list_volumes(const std::string& home, const std::string& mounts, const std::string& sysblock) {
  std::vector<Volume> out;
  Volume sd;
  sd.label = "SD card";
  sd.mount = home + "/ESP32Flasher";
  std::error_code ec;
  fs::create_directories(sd.mount, ec);
  sd.writable = access(sd.mount.c_str(), W_OK) == 0;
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
    v.removable = true;
    v.device = dev;
    v.mount = mnt;
    std::string name = device_name(dev, sysblock);
    if (name.empty()) name = fs::path(mnt).filename().string();
    v.label = (base.rfind("mmcblk", 0) == 0 ? "Card " : "USB drive ") + std::string("(") + name + ")";
    v.writable = access(mnt.c_str(), W_OK) == 0;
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
    v.removable = true;
    v.device = "/dev/" + base;
    std::string name = device_name(v.device, sysblock);
    if (name.empty()) name = base;
    v.label = "USB drive (" + name + ")";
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

}  // namespace esp32flasher
