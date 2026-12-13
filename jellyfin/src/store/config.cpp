#include "store/config.h"

#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>

#include "core/log.h"

namespace finch::store {
namespace {

using nlohmann::json;
namespace fs = std::filesystem;

std::string str(const json& j, const char* key) {
  auto it = j.find(key);
  return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

int num(const json& j, const char* key, int fallback) {
  auto it = j.find(key);
  return (it != j.end() && it->is_number_integer()) ? it->get<int>() : fallback;
}

bool ensure_dir(const std::string& d) {
  std::error_code ec;
  fs::create_directories(d, ec);
  return fs::is_directory(d, ec);
}

}  // namespace

std::string config_dir() {
  std::vector<std::string> options;
  if (const char* e = std::getenv("FINCH_HOME"); e && *e) options.emplace_back(e);
  if (const char* h = std::getenv("HOME"); h && *h) options.push_back(std::string(h) + "/.config/finch");
  if (passwd* pw = getpwuid(getuid()); pw && pw->pw_dir && *pw->pw_dir) {
    options.push_back(std::string(pw->pw_dir) + "/.config/finch");
  }
  options.emplace_back("/tmp/finch");
  for (const auto& d : options) {
    if (ensure_dir(d) && access(d.c_str(), W_OK) == 0) return d;
  }
  return "/tmp";
}

Config load(const std::string& dir, bool* damaged) {
  Config c;
  if (damaged) *damaged = false;
  std::ifstream in(dir + "/config.json");
  if (!in) return c;
  std::stringstream ss;
  ss << in.rdbuf();
  const json j = json::parse(ss.str(), nullptr, false);
  if (j.is_discarded() || !j.is_object()) {
    if (damaged) *damaged = true;
    log::warn("config.json is damaged, starting fresh");
    return c;
  }
  c.device_id = str(j, "device_id");
  c.server_url = str(j, "server_url");
  c.server_name = str(j, "server_name");
  c.token = str(j, "token");
  c.user_id = str(j, "user_id");
  c.user_name = str(j, "user_name");
  const int q = num(j, "quality", 1);
  c.quality = (q >= 0 && q <= 2) ? static_cast<Quality>(q) : Quality::Medium;
  c.volume = std::max(0, std::min(100, num(j, "volume", 80)));
  const int o = num(j, "output", 2);
  c.output = (o >= 0 && o <= 2) ? static_cast<Output>(o) : Output::Auto;
  c.hdmi_quality = num(j, "hdmi_quality", 0) == 1 ? HdmiQuality::P1080 : HdmiQuality::P720;
  c.hdmi_sound_on_monitor = num(j, "hdmi_sound", 1) != 0;
  return c;
}

bool save(const std::string& dir, const Config& c) {
  json j = {{"device_id", c.device_id}, {"server_url", c.server_url}, {"server_name", c.server_name},
            {"token", c.token},         {"user_id", c.user_id},       {"user_name", c.user_name},
            {"quality", static_cast<int>(c.quality)}, {"volume", c.volume},
            {"output", static_cast<int>(c.output)},   {"hdmi_quality", static_cast<int>(c.hdmi_quality)},
            {"hdmi_sound", c.hdmi_sound_on_monitor ? 1 : 0}};
  const std::string text = j.dump(2, ' ', false, json::error_handler_t::replace);
  const std::string path = dir + "/config.json";
  const std::string tmp = path + ".tmp";
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) {
    log::error("cannot write %s", tmp.c_str());
    return false;
  }
  bool ok = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
  ok = ok && ::fsync(fd) == 0;
  ::close(fd);
  if (!ok || std::rename(tmp.c_str(), path.c_str()) != 0) {
    ::unlink(tmp.c_str());
    log::error("cannot save settings");
    return false;
  }
  return true;
}

}  // namespace finch::store
