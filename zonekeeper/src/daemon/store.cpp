#include "daemon/store.h"

#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <fstream>

#include "core/log.h"

namespace zonekeeper::store {

dns::Config load(const std::string& dir, bool* damaged) {
  *damaged = false;
  const std::string path = dir + "/config.json";
  std::ifstream f(path);
  if (!f) return {};
  try {
    dns::Config c = dns::from_json(nlohmann::json::parse(f));
    const std::string wrong = dns::check(c);
    if (wrong.empty()) return c;
    log::error("config.json: %s", wrong.c_str());
  } catch (const std::exception& e) {
    log::error("config.json: %s", e.what());
  }
  *damaged = true;
  std::rename(path.c_str(), (dir + "/config.damaged.json").c_str());
  return {};
}

bool save(const std::string& dir, const dns::Config& c) {
  const std::string path = dir + "/config.json", tmp = path + ".new";
  const std::string text = dns::to_json(c).dump(1, ' ', false, nlohmann::json::error_handler_t::replace);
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

}  // namespace zonekeeper::store
