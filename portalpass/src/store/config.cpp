#include "store/config.h"

#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "core/log.h"

namespace portalpass::store {
namespace {

using json = nlohmann::json;

bool make_dirs(const std::string& path) {
  std::string cur;
  std::stringstream ss(path);
  std::string part;
  if (!path.empty() && path[0] == '/') cur = "/";
  while (std::getline(ss, part, '/')) {
    if (part.empty()) continue;
    cur += part + "/";
    if (::mkdir(cur.c_str(), 0700) != 0 && errno != EEXIST) return false;
  }
  return true;
}

std::map<std::string, std::string> strings(const json& j, const char* k) {
  std::map<std::string, std::string> out;
  auto it = j.find(k);
  if (it == j.end() || !it->is_object()) return out;
  for (auto e = it->begin(); e != it->end(); ++e) if (e->is_string()) out[e.key()] = e->get<std::string>();
  return out;
}

std::string home() {
  if (const char* h = std::getenv("HOME"); h && *h) return h;
  if (passwd* pw = getpwuid(getuid()); pw && pw->pw_dir && *pw->pw_dir) return pw->pw_dir;
  return "/tmp";
}

std::string first_usable(const std::vector<std::string>& options) {
  for (const auto& d : options) if (make_dirs(d) && ::access(d.c_str(), W_OK) == 0) return d;
  return "/tmp";
}

}  // namespace

bool write_private(const std::string& path, const std::string& text) {
  const std::string tmp = path + ".tmp";
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) {
    log::error("cannot write %s", tmp.c_str());
    return false;
  }
  bool ok = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
  ok = ::fsync(fd) == 0 && ok;
  ok = ::close(fd) == 0 && ok;
  if (!ok || std::rename(tmp.c_str(), path.c_str()) != 0) {
    ::unlink(tmp.c_str());
    log::error("cannot save %s", path.c_str());
    return false;
  }
  return true;
}

Login* Config::find(const std::string& network, const std::string& origin) {
  for (auto& l : logins) if (l.network == network && l.origin == origin) return &l;
  return nullptr;
}

std::string config_dir() {
  std::vector<std::string> o;
  if (const char* e = std::getenv("PORTALPASS_HOME"); e && *e) o.emplace_back(e);
  o.push_back(home() + "/.config/portalpass");
  o.emplace_back("/tmp/portalpass");
  return first_usable(o);
}

std::string reports_dir() {
  std::vector<std::string> o;
  if (const char* e = std::getenv("PORTALPASS_HOME"); e && *e) o.push_back(std::string(e) + "/reports");
  o.push_back(home() + "/PortalPass");
  o.emplace_back("/tmp/portalpass");
  return first_usable(o);
}

Config load(const std::string& dir, bool* damaged) {
  Config c;
  if (damaged) *damaged = false;
  std::ifstream f(dir + "/config.json");
  if (!f) return c;
  std::stringstream ss;
  ss << f.rdbuf();
  const json j = json::parse(ss.str(), nullptr, false);
  try {
    if (!j.is_object()) throw std::runtime_error("not an object");
    c.phone_page = j.value("phone_page", false);
    c.zoom = std::clamp(j.value("zoom", 75), 40, 150);
    c.pins = strings(j, "pins");
    for (const auto& l : j.value("logins", json::array())) {
      if (!l.is_object()) continue;
      Login v;
      v.network = l.value("network", "");
      v.origin = l.value("origin", "");
      v.automatic = l.value("automatic", false);
      v.values = strings(l, "values");
      if (!v.origin.empty()) c.logins.push_back(v);
    }
  } catch (const std::exception&) {
    if (damaged) *damaged = true;
    log::warn("config.json is damaged, using defaults");
    return Config{};
  }
  return c;
}

bool save(const std::string& dir, const Config& c) {
  json j = {{"phone_page", c.phone_page}, {"zoom", c.zoom}, {"pins", c.pins}, {"logins", json::array()}};
  for (const auto& l : c.logins) {
    j["logins"].push_back({{"network", l.network}, {"origin", l.origin}, {"automatic", l.automatic}, {"values", l.values}});
  }
  return write_private(dir + "/config.json", j.dump(2, ' ', false, json::error_handler_t::replace));
}

void prune_reports(const std::string& dir, size_t keep) {
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
    const std::string n = e.path().filename().string();
    if (n.rfind("report-", 0) == 0 && n.size() > 11 && n.substr(n.size() - 4) == ".txt") names.push_back(n);
  }
  std::sort(names.begin(), names.end());  // the name starts with the date
  for (size_t i = 0; i + keep < names.size(); ++i) std::filesystem::remove(dir + "/" + names[i], ec);
}

}  // namespace portalpass::store
