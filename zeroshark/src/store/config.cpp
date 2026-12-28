#include "store/config.h"

#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>

#include "core/log.h"

namespace zeroshark::store {

using json = nlohmann::json;

namespace {

bool write_atomic(const std::string& path, const std::string& text) {
  const std::string tmp = path + ".tmp";
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (fd < 0) return false;
  bool ok = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
  ok = ::fsync(fd) == 0 && ok;
  ::close(fd);
  if (!ok || std::rename(tmp.c_str(), path.c_str()) != 0) {
    std::remove(tmp.c_str());
    return false;
  }
  return true;
}

bool make_dirs(const std::string& path) {
  std::string cur;
  for (size_t i = 0; i <= path.size(); ++i) {
    if (i == path.size() || path[i] == '/') {
      if (!cur.empty() && ::mkdir(cur.c_str(), 0700) != 0 && errno != EEXIST) return false;
    }
    if (i < path.size()) cur += path[i];
  }
  return true;
}

}  // namespace

int Config::snaplen() const {
  static const int v[] = {262144, 1518, 256, 96};
  return v[std::clamp(snaplen_choice, 0, 3)];
}

size_t Config::memory_limit() const {
  static const size_t v[] = {10000, 50000, 100000, 200000};
  return v[std::clamp(memory_choice, 0, 3)];
}

unsigned long long Config::rotate_bytes() const {
  static const unsigned long long mb = 1024ull * 1024;
  static const unsigned long long v[] = {0, 10 * mb, 50 * mb, 100 * mb, 500 * mb, 1024 * mb};
  return v[std::clamp(rotate_choice, 0, 5)];
}

unsigned long long Config::stop_packets() const {
  return stop_choice == 4 ? 1000 : stop_choice == 5 ? 10000 : 0;
}

unsigned Config::stop_seconds() const {
  return stop_choice == 1 ? 60 : stop_choice == 2 ? 600 : stop_choice == 3 ? 3600 : 0;
}

void Config::remember_filter(const std::string& f) {
  if (f.empty()) return;
  recent_filters.erase(std::remove(recent_filters.begin(), recent_filters.end(), f), recent_filters.end());
  recent_filters.insert(recent_filters.begin(), f);
  if (recent_filters.size() > 8) recent_filters.resize(8);
}

std::string home_dir() {
  if (const char* h = std::getenv("HOME"); h && *h) return h;
  if (passwd* pw = getpwuid(getuid()); pw && pw->pw_dir && *pw->pw_dir) return pw->pw_dir;
  return "/tmp";
}

std::string config_dir() {
  std::vector<std::string> options;
  if (const char* e = std::getenv("ZEROSHARK_HOME"); e && *e) options.emplace_back(e);
  options.push_back(home_dir() + "/.config/zeroshark");
  options.emplace_back("/tmp/zeroshark");
  for (const auto& d : options) {
    if (make_dirs(d) && ::access(d.c_str(), W_OK) == 0) return d;
  }
  return "/tmp";
}

Config load(const std::string& dir, bool* damaged) {
  Config c;
  if (damaged) *damaged = false;
  std::ifstream f(dir + "/config.json");
  if (!f) return c;
  std::stringstream ss;
  ss << f.rdbuf();
  const json j = json::parse(ss.str(), nullptr, false);
  if (j.is_discarded() || !j.is_object()) {
    if (damaged) *damaged = true;
    log::warn("config.json is damaged, using defaults");
    return c;
  }
  c.iface = j.value("iface", c.iface);
  c.capture_filter = j.value("capture_filter", c.capture_filter);
  if (j.contains("recent_filters") && j["recent_filters"].is_array())
    for (const auto& r : j["recent_filters"])
      if (r.is_string()) c.recent_filters.push_back(r.get<std::string>());
  c.save_device = j.value("save_device", c.save_device);
  c.record = j.value("record", c.record);
  c.promiscuous = j.value("promiscuous", c.promiscuous);
  c.snaplen_choice = j.value("snaplen_choice", c.snaplen_choice);
  c.memory_choice = j.value("memory_choice", c.memory_choice);
  c.rotate_choice = j.value("rotate_choice", c.rotate_choice);
  c.stop_choice = j.value("stop_choice", c.stop_choice);
  c.time_choice = j.value("time_choice", c.time_choice);
  c.autoscroll = j.value("autoscroll", c.autoscroll);
  c.tap_a = j.value("tap_a", c.tap_a);
  c.tap_b = j.value("tap_b", c.tap_b);
  c.theme_choice = std::clamp(j.value("theme", c.theme_choice), 0, 1);
  return c;
}

bool save(const std::string& dir, const Config& c) {
  json j;
  j["iface"] = c.iface;
  j["capture_filter"] = c.capture_filter;
  j["recent_filters"] = c.recent_filters;
  j["save_device"] = c.save_device;
  j["record"] = c.record;
  j["promiscuous"] = c.promiscuous;
  j["snaplen_choice"] = c.snaplen_choice;
  j["memory_choice"] = c.memory_choice;
  j["rotate_choice"] = c.rotate_choice;
  j["stop_choice"] = c.stop_choice;
  j["time_choice"] = c.time_choice;
  j["autoscroll"] = c.autoscroll;
  j["theme"] = c.theme_choice;
  j["tap_a"] = c.tap_a;
  j["tap_b"] = c.tap_b;
  return write_atomic(dir + "/config.json", j.dump(2));
}

}  // namespace zeroshark::store
