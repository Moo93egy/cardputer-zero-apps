#include "box/files.h"

#include <dirent.h>
#include <fcntl.h>
#include <linux/openat2.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

#include "core/log.h"
#include "net/ip.h"

namespace sitebox {
namespace {
constexpr uint64_t kKeepFree = 200ull << 20;
const char* const kPart = ".part-";

std::string why(int e) {
  switch (e) {
    case ENOENT: return "no such file";
    case EEXIST: return "the file is already there";
    case ENOTEMPTY: return "the folder is not empty";
    case ENOSPC: return "the card is full";
    case EXDEV: case ELOOP: return "not in the shared folder";
    default: return std::strerror(e);
  }
}
}  // namespace

Files::Files(std::string dir) : dir_(std::move(dir)) {
  mkdir(dir_.c_str(), 0755);
  root_ = open(dir_.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC);
  if (root_ < 0) log::error("%s: %s", dir_.c_str(), std::strerror(errno));
}
Files::~Files() {
  if (root_ >= 0) close(root_);
}

bool Files::resolve(const std::string& path, const std::string& from, std::string& out) {
  std::string p = path;
  std::replace(p.begin(), p.end(), '\\', '/');
  std::vector<std::string> parts;
  if (p.empty() || p[0] != '/') p = from + "/" + p;
  size_t at = 0;
  while (at <= p.size()) {
    const size_t end = std::min(p.find('/', at), p.size());
    const std::string part = p.substr(at, end - at);
    at = end + 1;
    if (part.empty() || part == ".") continue;
    if (part == "..") {
      if (parts.empty()) return false;
      parts.pop_back();
      continue;
    }
    if (part[0] == '.' || part.size() > 200) return false;
    for (const char c : part) if (static_cast<unsigned char>(c) < 32 || c == 127) return false;
    parts.push_back(part);
  }
  if (parts.size() > 16) return false;
  out.clear();
  for (const auto& s : parts) out += (out.empty() ? "" : "/") + s;
  return true;
}

// The kernel refuses every way out of the folder, also through links.
int Files::open_in(const std::string& path, int flags, int mode) const {
  open_how how{};
  how.flags = static_cast<uint64_t>(flags | O_CLOEXEC);
  how.mode = static_cast<uint64_t>(mode);
  how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS;
  return static_cast<int>(syscall(SYS_openat2, root_, path.empty() ? "." : path.c_str(), &how, sizeof(how)));
}

int Files::parent(const std::string& path, std::string& name) const {
  const size_t slash = path.rfind('/');
  name = slash == std::string::npos ? path : path.substr(slash + 1);
  return open_in(slash == std::string::npos ? "" : path.substr(0, slash), O_PATH | O_DIRECTORY);
}

int Files::open_read(const std::string& path, uint64_t& size, std::string& error) const {
  const int fd = path.empty() ? -1 : open_in(path, O_RDONLY | O_NONBLOCK);
  struct stat s{};
  if (fd >= 0 && fstat(fd, &s) == 0 && S_ISREG(s.st_mode)) {
    size = static_cast<uint64_t>(s.st_size);
    return fd;
  }
  error = fd >= 0 || path.empty() ? "not a file" : why(errno);
  if (fd >= 0) close(fd);
  return -1;
}

bool Files::room_for(uint64_t bytes) const {
  struct statvfs v{};
  return statvfs(dir_.c_str(), &v) == 0 && static_cast<uint64_t>(v.f_bavail) * v.f_frsize > bytes + kKeepFree;
}

int Files::begin_store(const std::string& path, Store allowed, std::string& part, std::string& error) const {
  Item there;
  if (allowed == Store::No) return error = "devices may not store files", -1;
  if (path.empty()) return error = "no file name", -1;
  if (stat(path, there) && (there.folder || allowed != Store::Replace)) return error = "the file is already there", -1;
  if (!room_for(0)) return error = "the card is almost full", -1;
  static unsigned count = 0;
  std::string name;
  const int d = parent(path, name);
  if (d < 0) return error = "no such folder", -1;
  const size_t cut = path.size() - name.size();
  const std::string temp = kPart + std::to_string(getpid()) + "-" + std::to_string(++count);
  const int fd = openat(d, temp.c_str(), O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
  if (fd < 0) error = why(errno);
  close(d);
  part = path.substr(0, cut) + temp;
  return fd;
}

bool Files::finish_store(int fd, const std::string& part, const std::string& path, Store allowed, std::string& error) const {
  if (fsync(fd) != 0) {
    error = why(errno);
    abort_store(fd, part);
    return false;
  }
  close(fd);
  if (rename(part, path, allowed, error)) return true;
  abort_store(-1, part);
  return false;
}

void Files::abort_store(int fd, const std::string& part) const {
  if (fd >= 0) close(fd);
  std::string name;
  const int d = parent(part, name);
  if (d < 0) return;
  unlinkat(d, name.c_str(), 0);
  close(d);
}

bool Files::stat(const std::string& path, Item& out) const {
  const int fd = open_in(path, O_PATH);
  if (fd < 0) return false;
  struct stat s{};
  const bool ok = fstat(fd, &s) == 0 && (S_ISREG(s.st_mode) || S_ISDIR(s.st_mode));
  close(fd);
  out = {path.substr(path.rfind('/') + 1), S_ISDIR(s.st_mode), S_ISDIR(s.st_mode) ? 0 : static_cast<uint64_t>(s.st_size), static_cast<int64_t>(s.st_mtime)};
  return ok;
}

bool Files::list(const std::string& path, std::vector<Item>& out) const {
  const int fd = open_in(path, O_RDONLY | O_DIRECTORY);
  DIR* d = fd < 0 ? nullptr : fdopendir(fd);
  if (!d) {
    if (fd >= 0) close(fd);
    return false;
  }
  while (const dirent* e = readdir(d)) {
    struct stat s{};
    if (e->d_name[0] == '.' || fstatat(fd, e->d_name, &s, AT_SYMLINK_NOFOLLOW) != 0 || !(S_ISREG(s.st_mode) || S_ISDIR(s.st_mode))) continue;
    out.push_back({e->d_name, S_ISDIR(s.st_mode), S_ISDIR(s.st_mode) ? 0 : static_cast<uint64_t>(s.st_size), static_cast<int64_t>(s.st_mtime)});
    if (out.size() >= 2000) break;
  }
  closedir(d);
  std::sort(out.begin(), out.end(), [](const Item& a, const Item& b) { return a.folder != b.folder ? a.folder : net::lower(a.name) < net::lower(b.name); });
  return true;
}

bool Files::remove(const std::string& path, std::string& error) const {
  Item i;
  std::string name;
  if (path.empty() || !stat(path, i)) return error = "no such file", false;
  const int d = parent(path, name);
  const bool ok = d >= 0 && unlinkat(d, name.c_str(), i.folder ? AT_REMOVEDIR : 0) == 0;
  if (!ok) error = why(errno);
  if (d >= 0) close(d);
  return ok;
}

bool Files::make_folder(const std::string& path, std::string& error) const {
  std::string name;
  const int d = parent(path, name);
  const bool ok = d >= 0 && mkdirat(d, name.c_str(), 0755) == 0;
  if (!ok) error = why(errno);
  if (d >= 0) close(d);
  return ok;
}

bool Files::rename(const std::string& from, const std::string& to, Store allowed, std::string& error) const {
  std::string a, b;
  if (from.empty() || to.empty()) return error = "no file name", false;
  const int d = parent(from, a), e = parent(to, b);
  const bool ok = d >= 0 && e >= 0 && syscall(SYS_renameat2, d, a.c_str(), e, b.c_str(), allowed == Store::Replace ? 0 : 1 /* RENAME_NOREPLACE */) == 0;
  if (!ok) error = why(errno);
  if (d >= 0) close(d);
  if (e >= 0) close(e);
  return ok;
}

void Files::clean() const {
  std::vector<std::string> folders{""};
  for (size_t i = 0; i < folders.size() && i < 2000; ++i) {
    const int fd = open_in(folders[i], O_RDONLY | O_DIRECTORY);
    DIR* d = fd < 0 ? nullptr : fdopendir(fd);
    if (!d) {
      if (fd >= 0) close(fd);
      continue;
    }
    while (const dirent* e = readdir(d)) {
      const std::string n = e->d_name;
      if (n.rfind(kPart, 0) == 0) unlinkat(fd, e->d_name, 0);
      else if (n[0] != '.' && e->d_type == DT_DIR) folders.push_back(folders[i].empty() ? n : folders[i] + "/" + n);
    }
    closedir(d);
  }
}

// ---------- Transfers ----------

uint64_t Transfers::begin(const char* way, uint32_t ip, const std::string& name, bool store, uint64_t size, int64_t unix_now) {
  Item i;
  i.id = next_++, i.way = way, i.ip = ip, i.name = name, i.store = store, i.size = size, i.time = unix_now;
  items_.push_front(i);
  while (items_.size() > 200 && items_.back().state != 0) items_.pop_back();
  return i.id;
}
Transfers::Item* Transfers::find(uint64_t id) {
  for (auto& i : items_) if (i.id == id) return &i;
  return nullptr;
}
void Transfers::progress(uint64_t id, uint64_t bytes) {
  if (Item* i = find(id)) i->bytes = bytes;
}
void Transfers::end(uint64_t id, const std::string& error) {
  Item* i = find(id);
  if (!i || i->state) return;
  i->state = error.empty() ? 1 : 2, i->error = error;
  log::info("%s: %s %s %s, %llu bytes%s%s", i->way, net::ip_to_text(i->ip).c_str(), i->store ? "stored" : "read", i->name.c_str(), static_cast<unsigned long long>(i->bytes),
            error.empty() ? "" : ", failed: ", error.c_str());
}
nlohmann::json Transfers::json() const {
  static const char* const kState[] = {"running", "done", "failed"};
  nlohmann::json out = nlohmann::json::array();
  for (const auto& i : items_)
    out.push_back({{"id", i.id}, {"way", i.way}, {"ip", net::ip_to_text(i.ip)}, {"name", i.name}, {"store", i.store}, {"bytes", i.bytes}, {"size", i.size},
                   {"time", i.time}, {"state", kState[i.state]}, {"error", i.error}});
  return out;
}
int Transfers::running() const {
  return static_cast<int>(std::count_if(items_.begin(), items_.end(), [](const Item& i) { return i.state == 0; }));
}

}  // namespace sitebox
