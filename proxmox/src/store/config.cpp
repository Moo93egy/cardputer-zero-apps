#include "store/config.h"

#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>

#include <nlohmann/json.hpp>

#include "core/log.h"

namespace proxzero::store {
namespace {

using json = nlohmann::json;

bool write_atomic(const std::string& path, const std::string& text) {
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

std::string str(const json& j, const char* k, const std::string& def = "") {
  auto it = j.find(k);
  return it != j.end() && it->is_string() ? it->get<std::string>() : def;
}

}  // namespace

std::string Server::base_url() const {
  std::string h = host;
  while (!h.empty() && (h.back() == '/' || h.back() == ' ')) h.pop_back();
  while (!h.empty() && h.front() == ' ') h.erase(0, 1);
  if (h.empty()) return "";
  if (h.rfind("http://", 0) == 0 || h.rfind("https://", 0) == 0) {
    // A full URL: keep it as written (no port: the scheme's own, as behind a reverse proxy).
    const size_t start = h.find("://") + 3;
    const size_t slash = h.find('/', start);
    const std::string hostport = h.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
    return h.substr(0, start) + hostport;
  }
  const size_t slash = h.find('/');
  if (slash != std::string::npos) h = h.substr(0, slash);
  const bool v6 = !h.empty() && h.front() == '[';
  const size_t colons = static_cast<size_t>(std::count(h.begin(), h.end(), ':'));
  if (!v6 && colons > 1) h = "[" + h + "]";  // a bare IPv6 address
  const bool has_port = (!h.empty() && h.front() == '[') ? h.find("]:") != std::string::npos : colons == 1;
  return "https://" + h + (has_port ? "" : ":8006");
}

std::string Server::display_name() const { return name.empty() ? host : name; }

std::string Server::user_id() const {
  if (auth == Auth::Token) return token_id;
  if (username.find('@') != std::string::npos) return username;
  return username + "@" + (realm.empty() ? "pam" : realm);
}

Server* Config::find(const std::string& id) {
  for (auto& s : servers) if (s.id == id) return &s;
  return nullptr;
}
const Server* Config::find(const std::string& id) const {
  for (const auto& s : servers) if (s.id == id) return &s;
  return nullptr;
}

std::string config_dir() {
  std::vector<std::string> options;
  if (const char* e = std::getenv("PROXZERO_HOME"); e && *e) options.emplace_back(e);
  if (const char* h = std::getenv("HOME"); h && *h) options.push_back(std::string(h) + "/.config/proxzero");
  if (passwd* pw = getpwuid(getuid()); pw && pw->pw_dir && *pw->pw_dir) {
    options.push_back(std::string(pw->pw_dir) + "/.config/proxzero");
  }
  options.emplace_back("/tmp/proxzero");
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
  c.last_server = str(j, "last_server");
  c.refresh_s = std::clamp(j.value("refresh_s", 5), 2, 60);
  c.confirm_actions = j.value("confirm_actions", true);
  c.clock_24h = j.value("clock_24h", true);
  c.show_templates = j.value("show_templates", false);
  if (j.contains("servers") && j["servers"].is_array()) {
    for (const auto& s : j["servers"]) {
      if (!s.is_object()) continue;
      Server v;
      v.id = str(s, "id");
      if (v.id.empty()) v.id = new_id();
      v.name = str(s, "name");
      v.host = str(s, "host");
      v.auth = str(s, "auth") == "token" ? Server::Auth::Token : Server::Auth::Password;
      v.username = str(s, "username", "root");
      v.realm = str(s, "realm", "pam");
      v.remember_password = s.value("remember_password", false);
      v.password = v.remember_password ? str(s, "password") : "";
      v.token_id = str(s, "token_id");
      v.token_secret = str(s, "token_secret");
      v.pin = str(s, "pin");
      v.fingerprint = str(s, "fingerprint");
      v.ticket = str(s, "ticket");
      v.csrf = str(s, "csrf");
      v.ticket_time = s.value("ticket_time", 0LL);
      c.servers.push_back(v);
    }
  }
  return c;
}

bool save(const std::string& dir, const Config& c) {
  json j;
  j["last_server"] = c.last_server;
  j["refresh_s"] = c.refresh_s;
  j["confirm_actions"] = c.confirm_actions;
  j["clock_24h"] = c.clock_24h;
  j["show_templates"] = c.show_templates;
  j["servers"] = json::array();
  for (const auto& s : c.servers) {
    json v;
    v["id"] = s.id;
    v["name"] = s.name;
    v["host"] = s.host;
    v["auth"] = s.auth == Server::Auth::Token ? "token" : "password";
    v["username"] = s.username;
    v["realm"] = s.realm;
    v["remember_password"] = s.remember_password;
    if (s.remember_password && !s.password.empty()) v["password"] = s.password;
    if (!s.token_id.empty()) v["token_id"] = s.token_id;
    if (!s.token_secret.empty()) v["token_secret"] = s.token_secret;
    if (!s.pin.empty()) v["pin"] = s.pin;
    if (!s.fingerprint.empty()) v["fingerprint"] = s.fingerprint;
    if (!s.ticket.empty()) {
      v["ticket"] = s.ticket;
      v["csrf"] = s.csrf;
      v["ticket_time"] = s.ticket_time;
    }
    j["servers"].push_back(v);
  }
  return write_atomic(dir + "/config.json", j.dump(2, ' ', false, json::error_handler_t::replace));
}

std::string new_id() {
  static const char* hex = "0123456789abcdef";
  std::random_device rd;
  std::string id;
  for (int i = 0; i < 12; ++i) id += hex[rd() % 16];
  return id;
}

}  // namespace proxzero::store
