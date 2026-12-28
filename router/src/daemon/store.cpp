#include "daemon/store.h"

#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <fstream>

#include "core/log.h"

namespace zerorouter::store {

nlohmann::json load(const std::string& dir, const std::string& name) {
  const std::string path = dir + "/" + name + ".json";
  std::ifstream f(path);
  if (!f) return nullptr;
  auto j = nlohmann::json::parse(f, nullptr, false);
  if (!j.is_discarded()) return j;
  log::error("%s is damaged", path.c_str());
  std::rename(path.c_str(), (dir + "/" + name + ".damaged.json").c_str());
  return nullptr;
}

bool save(const std::string& dir, const std::string& name, const nlohmann::json& j) {
  const std::string path = dir + "/" + name + ".json", tmp = path + ".new";
  const std::string text = j.dump(1, ' ', false, nlohmann::json::error_handler_t::replace);
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) return false;
  size_t at = 0;
  while (at < text.size()) {
    const ssize_t n = ::write(fd, text.data() + at, text.size() - at);
    if (n <= 0) break;
    at += static_cast<size_t>(n);
  }
  const bool ok = at == text.size() && ::fsync(fd) == 0;
  ::close(fd);
  if (!ok || std::rename(tmp.c_str(), path.c_str()) != 0) {
    ::unlink(tmp.c_str());
    return false;
  }
  const int d = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (d >= 0) ::fsync(d), ::close(d);
  return true;
}

}  // namespace zerorouter::store
