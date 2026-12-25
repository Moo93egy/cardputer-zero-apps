#include "ext/repository.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/log.h"
#include "ext/sha256.h"
#include "media/json.h"

namespace zerostream::ext {
namespace {

namespace fs = std::filesystem;
using media::ErrorKind;
using media::Result;

constexpr size_t kMaxJar = 32 * 1024 * 1024;

bool starts(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

std::vector<std::string> strings(const json& list) {
  std::vector<std::string> out;
  for (const auto& x : list) if (x.is_string()) out.push_back(x.get<std::string>());
  return out;
}

json parse(const std::string& body) { return json::parse(body, nullptr, false); }

Result<std::string> get(net::Http& http, const std::string& url, size_t max_body, long timeout_ms) {
  net::HttpRequest r;
  r.url = url;
  r.max_body = max_body;
  r.timeout_ms = timeout_ms;
  net::HttpResponse a = http.send(r);
  if (a.status == 0) return Result<std::string>::fail(ErrorKind::Network, a.error);
  if (a.status == 404) return Result<std::string>::fail(ErrorKind::NotFound, "There is nothing at this address", 404);
  if (a.status < 200 || a.status >= 300)
    return Result<std::string>::fail(ErrorKind::Http, "The server answered with error " + std::to_string(a.status), a.status);
  return Result<std::string>::of(std::move(a.body));
}

json to_json(const Plugin& p) {
  return {{"internalName", p.internal_name}, {"name", p.name},       {"description", p.description}, {"language", p.language},
          {"authors", p.authors},            {"tvTypes", p.types},   {"version", p.version},         {"status", p.status},
          {"url", p.cs3_url},                {"jarUrl", p.jar_url},  {"jarHash", p.jar_hash},        {"jarFileSize", p.jar_size},
          {"repository", p.repository},      {"file", p.file}};
}

bool from_json(const json& j, Plugin& p) {
  if (!j.is_object()) return false;
  p.internal_name = jstr(j, "internalName");
  p.name = jstr(j, "name");
  if (p.internal_name.empty()) p.internal_name = p.name;
  if (p.internal_name.empty()) return false;
  if (p.name.empty()) p.name = p.internal_name;
  p.description = jstr(j, "description");
  p.language = jstr(j, "language");
  p.authors = strings(jarr(j, "authors"));
  p.types = strings(jarr(j, "tvTypes"));
  p.version = jint(j, "version");
  p.status = jint(j, "status", 1);
  p.cs3_url = jstr(j, "url");
  p.jar_url = jstr(j, "jarUrl");
  p.jar_hash = jstr(j, "jarHash");
  p.jar_size = jint(j, "jarFileSize");
  p.repository = jstr(j, "repository");
  p.file = jstr(j, "file");
  return !p.cs3_url.empty() || !p.jar_url.empty();
}

}  // namespace

bool is_short_code(const std::string& typed) {
  return !typed.empty() && std::all_of(typed.begin(), typed.end(), [](unsigned char c) { return std::isalnum(c) || c == '!' || c == '_' || c == '-'; });
}

std::string repository_address(const std::string& typed) {
  std::string s = typed;
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(0, 1);
  for (const char* prefix : {"cloudstreamrepo://", "https://cs.repo/?", "https://cs.repo/"}) {
    if (starts(s, prefix)) {
      s.erase(0, std::string(prefix).size());
      break;
    }
  }
  if (s.empty() || s.find(' ') != std::string::npos) return {};
  if (starts(s, "https://") || starts(s, "http://")) return s;
  if (s.find("://") != std::string::npos || s.find('.') == std::string::npos) return {};
  return "https://" + s;
}

Result<Repository> parse_repository(const std::string& body, std::vector<std::string>& lists) {
  const json j = parse(body);
  lists = strings(jarr(j, "pluginLists"));
  if (!j.is_object() || lists.empty()) return Result<Repository>::fail(ErrorKind::Parse, "This is not a CloudStream repository");
  Repository r;
  r.name = jstr(j, "name");
  r.description = jstr(j, "description");
  return Result<Repository>::of(std::move(r));
}

Result<std::vector<Plugin>> parse_plugins(const std::string& body, const std::string& repository) {
  const json j = parse(body);
  if (!j.is_array()) return Result<std::vector<Plugin>>::fail(ErrorKind::Parse, "The list of extensions is damaged");
  std::vector<Plugin> out;
  for (const auto& x : j) {
    Plugin p;
    if (!from_json(x, p)) continue;
    p.repository = repository;
    p.file.clear();
    out.push_back(std::move(p));
  }
  return Result<std::vector<Plugin>>::of(std::move(out));
}

Result<RepositoryContents> fetch_repository(net::Http& http, const std::string& typed) {
  using R = Result<RepositoryContents>;
  std::string url;
  if (is_short_code(typed)) {
    // The short links the Android app knows: they send the browser on to the real address.
    const bool py = typed.front() == '!';
    net::HttpRequest r;
    r.url = py ? "https://py.md/" + typed.substr(1) : "https://cutt.ly/" + typed;
    const net::HttpResponse a = http.send(r);
    if (a.status == 0) return R::fail(ErrorKind::Network, a.error);
    url = a.effective_url;
    if (url.empty() || url == r.url || starts(url, "https://py.md") || starts(url, "https://cutt.ly"))
      return R::fail(ErrorKind::NotFound, "No repository has this short code");
  } else {
    url = repository_address(typed);
    if (url.empty()) return R::fail(ErrorKind::Invalid, "This is not a web address");
  }
  auto body = get(http, url, 1024 * 1024, 15000);
  if (!body.ok()) return R::fail(body.error);
  std::vector<std::string> lists;
  auto repo = parse_repository(body.value, lists);
  if (!repo.ok()) return R::fail(repo.error);
  RepositoryContents out;
  out.repository = std::move(repo.value);
  out.repository.url = url;
  if (out.repository.name.empty()) out.repository.name = url;
  media::Error last;
  bool any = false;
  for (const auto& list : lists) {
    auto text = get(http, list, 8 * 1024 * 1024, 20000);
    if (!text.ok()) {
      last = text.error;
      continue;
    }
    auto plugins = parse_plugins(text.value, url);
    if (!plugins.ok()) {
      last = plugins.error;
      continue;
    }
    any = true;
    for (auto& p : plugins.value) out.plugins.push_back(std::move(p));
  }
  if (!any) return R::fail(last);
  std::stable_sort(out.plugins.begin(), out.plugins.end(), [](const Plugin& a, const Plugin& b) {
    if (a.runs_here() != b.runs_here()) return a.runs_here();
    return media::lower(a.name) < media::lower(b.name);
  });
  return R::of(std::move(out));
}

Installed::Installed(std::string dir) : dir_(std::move(dir)) {
  std::error_code ec;
  fs::create_directories(folder(), ec);
  std::ifstream in(dir_ + "/extensions.json");
  std::stringstream text;
  text << in.rdbuf();
  const json list = parse(text.str());
  if (!list.is_array()) return;
  for (const auto& x : list) {
    Plugin p;
    if (from_json(x, p) && !p.file.empty() && fs::exists(folder() + "/" + p.file, ec)) plugins_.push_back(std::move(p));
  }
}

const Plugin* Installed::find(const std::string& id) const {
  for (const auto& p : plugins_) if (p.id() == id) return &p;
  return nullptr;
}

std::vector<std::string> Installed::jar_paths() const {
  std::vector<std::string> out;
  for (const auto& p : plugins_) out.push_back(folder() + "/" + p.file);
  return out;
}

Result<Plugin> Installed::download(net::Http& http, const Plugin& p) const {
  using R = Result<Plugin>;
  if (!p.runs_here()) return R::fail(ErrorKind::Invalid, "This extension only runs on Android");
  auto jar = get(http, p.jar_url, kMaxJar, 120000);
  if (!jar.ok()) return R::fail(jar.error);
  if (jar.value.compare(0, 2, "PK") != 0) return R::fail(ErrorKind::Parse, "The download is not an extension");
  if (!p.jar_hash.empty() && p.jar_hash != "sha256-" + sha256_hex(jar.value))
    return R::fail(ErrorKind::Parse, "The download is damaged (wrong checksum)");
  Plugin out = p;
  // The name of the file is part of the key of everything saved from this source: it stays the same
  // for a new version.
  std::string safe;
  for (char c : p.internal_name) if (std::isalnum(static_cast<unsigned char>(c))) safe += c;
  out.file = safe.substr(0, 40) + "-" + media::fnv_hex(p.id()).substr(0, 8) + ".jar";
  const std::string path = folder() + "/" + out.file, tmp = path + ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f.write(jar.value.data(), static_cast<std::streamsize>(jar.value.size()));
    if (!f.flush()) return R::fail(ErrorKind::Invalid, "Could not save it. Is the storage full?");
  }
  if (std::rename(tmp.c_str(), path.c_str()) != 0) return R::fail(ErrorKind::Invalid, "Could not save it");
  return R::of(std::move(out));
}

void Installed::add(const Plugin& p) {
  auto it = std::find_if(plugins_.begin(), plugins_.end(), [&](const Plugin& x) { return x.id() == p.id(); });
  if (it != plugins_.end()) *it = p;
  else plugins_.push_back(p);
  save();
}

void Installed::remove(const std::string& id) {
  for (auto it = plugins_.begin(); it != plugins_.end(); ++it) {
    if (it->id() != id) continue;
    std::error_code ec;
    fs::remove(folder() + "/" + it->file, ec);
    plugins_.erase(it);
    save();
    return;
  }
}

void Installed::remove_repository(const std::string& url) {
  std::vector<std::string> ids;
  for (const auto& p : plugins_) if (p.repository == url) ids.push_back(p.id());
  for (const auto& id : ids) remove(id);
}

void Installed::save() const {
  json list = json::array();
  for (const auto& p : plugins_) list.push_back(to_json(p));
  const std::string path = dir_ + "/extensions.json", tmp = path + ".tmp";
  {
    std::ofstream f(tmp, std::ios::trunc);
    f << list.dump(1, ' ', false, json::error_handler_t::replace);
    if (!f.flush()) {
      log::error("cannot save %s", path.c_str());
      return;
    }
  }
  std::rename(tmp.c_str(), path.c_str());
}

}  // namespace zerostream::ext
