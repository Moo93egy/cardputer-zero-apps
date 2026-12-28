#include "ui/drives.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace fs = std::filesystem;

namespace sitebox::ui {
namespace {

// Runs a program without a shell. Its exit code; what it says goes to `out`.
int run(const std::vector<std::string>& argv, std::string& out) {
  int p[2];
  if (pipe2(p, O_CLOEXEC) != 0) return -1;
  const pid_t pid = fork();
  if (pid == 0) {
    dup2(p[1], 1), dup2(p[1], 2);
    std::vector<char*> args;
    for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    execvp(args[0], args.data());
    _exit(127);
  }
  close(p[1]);
  char buf[512];
  for (ssize_t n; pid > 0 && (n = read(p[0], buf, sizeof(buf))) > 0;) out.append(buf, static_cast<size_t>(n));
  close(p[0]);
  int status = -1;
  if (pid > 0) waitpid(pid, &status, 0);
  return pid > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

std::string unescape(const std::string& s) {  // "\040" in /proc/mounts
  std::string o;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\\' && i + 3 < s.size()) o += static_cast<char>(std::strtol(s.substr(i + 1, 3).c_str(), nullptr, 8)), i += 3;
    else o += s[i];
  }
  return o;
}

std::string label_of(const std::string& device, const std::string& sysblock) {
  std::error_code ec;
  for (const auto& e : fs::directory_iterator("/dev/disk/by-label", ec)) {
    std::error_code ec2;
    if (fs::canonical(e.path(), ec2).string() != device) continue;
    std::string l = e.path().filename().string();
    for (size_t p; (p = l.find("\\x20")) != std::string::npos;) l.replace(p, 4, " ");
    return l;
  }
  const std::string base = fs::path(device).filename().string();
  std::ifstream f(sysblock + "/" + base.substr(0, base.find_first_of("0123456789")) + "/device/model");
  std::string model;
  std::getline(f, model);
  while (!model.empty() && model.back() == ' ') model.pop_back();
  return model.empty() ? base : model;
}
}  // namespace

std::vector<Drive> list_drives(const std::string& mounts, const std::string& sysblock) {
  std::map<std::string, std::string> mounted;
  std::ifstream f(mounts);
  for (std::string line; std::getline(f, line);) {
    std::istringstream ss(line);
    std::string dev, at;
    if (ss >> dev >> at && dev.rfind("/dev/sd", 0) == 0) mounted.emplace(dev, unescape(at));
  }
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(sysblock, ec)) if (const std::string n = e.path().filename().string(); n.rfind("sd", 0) == 0) names.push_back(n);
  std::sort(names.begin(), names.end());
  std::vector<Drive> out;
  for (const auto& n : names) {
    // A whole disk only when it has no partitions.
    if (std::any_of(names.begin(), names.end(), [&](const std::string& o) { return o != n && o.rfind(n, 0) == 0 && !std::isdigit(static_cast<unsigned char>(n.back())); })) continue;
    std::ifstream size(sysblock + "/" + n + "/size");
    uint64_t sectors = 0;
    if (!(size >> sectors) || sectors < 2048) continue;  // an empty card reader
    const std::string device = "/dev/" + n;
    const auto m = mounted.find(device);
    out.push_back({label_of(device, sysblock), device, m == mounted.end() ? "" : m->second});
  }
  return out;
}

std::string mount_drive(Drive& d) {
  if (!d.mount.empty()) return "";
  std::string out;
  const int rc = run({"udisksctl", "mount", "--no-user-interaction", "-b", d.device}, out);
  if (rc == 127) return "udisks2 is not installed, so the drive can't be opened here";
  for (const auto& l : list_drives()) if (l.device == d.device) d.mount = l.mount;
  if (!d.mount.empty()) return "";
  return out.find("NotAuthorized") != std::string::npos ? "Not allowed. In a terminal: udisksctl mount -b " + d.device : "The drive can't be opened";
}

std::string eject_drive(const Drive& d) {
  std::string out;
  if (run({"udisksctl", "unmount", "--no-user-interaction", "-b", d.device}, out) != 0) {
    sync();
    return "Saved, but the drive is still in use";
  }
  return "";
}

std::vector<DriveFile> list_folder(const std::string& path) {
  std::vector<DriveFile> out;
  std::error_code ec;
  for (fs::directory_iterator it(path, ec), end; !ec && it != end && out.size() < 5000; it.increment(ec)) {
    std::error_code e2;
    const std::string name = it->path().filename().string();
    if (name[0] == '.' || name == "System Volume Information") continue;
    if (it->is_directory(e2)) out.push_back({name, true, 0});
    else if (it->is_regular_file(e2)) out.push_back({name, false, it->file_size(e2)});
  }
  std::sort(out.begin(), out.end(), [](const DriveFile& a, const DriveFile& b) { return a.folder != b.folder ? a.folder : a.name < b.name; });
  return out;
}

std::string copy_file(const std::string& from, const std::string& to, Progress& p) {
  struct Fd {
    int v;
    ~Fd() { if (v >= 0) close(v); }
  };
  const Fd in{open(from.c_str(), O_RDONLY | O_CLOEXEC)};
  struct stat s{};
  if (in.v < 0 || fstat(in.v, &s) != 0) return "Can't read it: " + std::string(std::strerror(errno));
  p.size = static_cast<uint64_t>(s.st_size);
  std::error_code ec;
  const fs::path target(to);
  if (const auto space = fs::space(target.parent_path(), ec); !ec && space.available < p.size + (1u << 20)) return "Not enough space";
  const std::string temp = (target.parent_path() / (".part-" + target.filename().string())).string();
  const Fd out{open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644)};
  if (out.v < 0) return errno == EACCES ? "Not allowed to write there" : "Can't write: " + std::string(std::strerror(errno));
  std::string error;
  std::vector<char> buf(1 << 18);
  while (error.empty()) {
    const ssize_t n = read(in.v, buf.data(), buf.size());
    if (n == 0) break;
    if (n < 0) error = "The drive can't be read";
    for (ssize_t at = 0; at < n && error.empty();) {
      const ssize_t w = write(out.v, buf.data() + at, static_cast<size_t>(n - at));
      if (w <= 0) error = errno == ENOSPC ? "Not enough space" : "Can't write: " + std::string(std::strerror(errno));
      else at += w, p.done += static_cast<uint64_t>(w);
    }
    if (p.stop) error = "Stopped";
  }
  if (error.empty() && (fsync(out.v) != 0 || rename(temp.c_str(), to.c_str()) != 0)) error = "Can't write: " + std::string(std::strerror(errno));
  if (!error.empty()) unlink(temp.c_str());
  return error;
}

std::string human_bytes(uint64_t b) {
  char t[32];
  if (b < 1000) std::snprintf(t, sizeof(t), "%llu B", static_cast<unsigned long long>(b));
  else if (b < 1000000) std::snprintf(t, sizeof(t), "%.0f kB", static_cast<double>(b) / 1e3);
  else if (b < 1000000000) std::snprintf(t, sizeof(t), "%.1f MB", static_cast<double>(b) / 1e6);
  else std::snprintf(t, sizeof(t), "%.1f GB", static_cast<double>(b) / 1e9);
  return t;
}

}  // namespace sitebox::ui
