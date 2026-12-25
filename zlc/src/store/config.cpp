#include "store/config.h"

#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

#include <sstream>

#include "core/log.h"

namespace zlc::store {
namespace {

using nlohmann::json;
namespace fs = std::filesystem;

constexpr size_t kMaxHistory = 300;

std::string str(const json& j, const char* key) {
  auto it = j.find(key);
  return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

int num(const json& j, const char* key, int fallback) {
  auto it = j.find(key);
  return (it != j.end() && it->is_number_integer()) ? it->get<int>() : fallback;
}

double dbl(const json& j, const char* key) {
  auto it = j.find(key);
  return (it != j.end() && it->is_number()) ? it->get<double>() : 0.0;
}

bool ensure_dir(const std::string& d) {
  std::error_code ec;
  fs::create_directories(d, ec);
  return fs::is_directory(d, ec);
}

bool read_file(const std::string& path, std::string& out) {
  std::ifstream in(path);
  if (!in) return false;
  std::stringstream ss;
  ss << in.rdbuf();
  out = ss.str();
  return true;
}

bool flag(const json& j, const char* key, bool fallback) {
  auto it = j.find(key);
  return it != j.end() && it->is_boolean() ? it->get<bool>() : fallback;
}

constexpr const char* kKinds[] = {"video", "audio", "stream", "playlist", "subtitle", "folder", "other"};

json to_json(const media::Item& it) {
  json j = {{"kind", kKinds[static_cast<int>(it.kind)]}, {"url", it.url}, {"title", it.title}};
  const auto put = [&j](const char* k, const std::string& v) {
    if (!v.empty()) j[k] = v;
  };
  put("group", it.group);
  put("logo", it.logo);
  put("user_agent", it.user_agent);
  put("referrer", it.referrer);
  if (it.duration_s > 0) j["length"] = it.duration_s;
  return j;
}

bool from_json(const json& j, media::Item& it) {
  if (!j.is_object()) return false;
  it.url = str(j, "url");
  if (it.url.empty()) return false;
  it.title = str(j, "title");
  it.group = str(j, "group");
  it.logo = str(j, "logo");
  it.user_agent = str(j, "user_agent");
  it.referrer = str(j, "referrer");
  it.duration_s = dbl(j, "length");
  const std::string kind = str(j, "kind");
  for (int i = 0; i < 7; ++i) {
    if (kind == kKinds[i]) it.kind = static_cast<media::Kind>(i);
  }
  return true;
}

std::vector<media::Item> items(const json& j, const char* key) {
  std::vector<media::Item> out;
  const auto a = j.find(key);
  if (a == j.end() || !a->is_array()) return out;
  for (const auto& x : *a) {
    media::Item it;
    if (from_json(x, it)) out.push_back(std::move(it));
  }
  return out;
}

json list(const std::vector<media::Item>& all) {
  json a = json::array();
  for (const auto& it : all) a.push_back(to_json(it));
  return a;
}

std::string home_folder(const char* env, const char* xdg, const char* under, const char* fallback) {
  std::vector<std::string> options;
  if (const char* e = std::getenv(env); e && *e) options.emplace_back(e);
  if (const char* x = std::getenv(xdg); x && *x) options.push_back(std::string(x) + "/zlc");
  if (const char* h = std::getenv("HOME"); h && *h) options.push_back(std::string(h) + under);
  if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_dir && *pw->pw_dir) options.push_back(std::string(pw->pw_dir) + under);
  options.emplace_back(fallback);
  for (const auto& d : options) {
    if (ensure_dir(d) && access(d.c_str(), W_OK) == 0) return d;
  }
  return "/tmp";
}

std::string text_of(const json& j) { return j.dump(1, ' ', false, json::error_handler_t::replace); }

}  // namespace

bool write_atomic(const std::string& path, const std::string& text) {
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
    log::error("cannot save %s", path.c_str());
    return false;
  }
  return true;
}

std::string config_dir() { return home_folder("ZLC_HOME", "XDG_CONFIG_HOME", "/.config/zlc", "/tmp/zlc"); }

std::string cache_dir() {
  if (const char* e = std::getenv("ZLC_HOME"); e && *e) return std::string(e) + "/cache";
  return home_folder("ZLC_CACHE", "XDG_CACHE_HOME", "/.cache/zlc", "/tmp/zlc-cache");
}

Config load(const std::string& dir, bool* damaged) {
  Config c;
  if (damaged) *damaged = false;
  std::string text;
  if (!read_file(dir + "/config.json", text)) return c;
  const json j = json::parse(text, nullptr, false);
  if (!j.is_object()) {
    if (damaged) *damaged = true;
    log::warn("config.json is damaged, starting fresh");
    return c;
  }
  c.volume = std::clamp(num(j, "volume", c.volume), 0, 200);
  c.output = static_cast<Output>(std::clamp(num(j, "output", 2), 0, 2));
  c.hdmi_sound_on_monitor = flag(j, "hdmi_sound", true);
  c.processor_only = flag(j, "processor_only", false);
  c.resume = flag(j, "resume", true);
  c.shuffle = flag(j, "shuffle", false);
  c.repeat = static_cast<Repeat>(std::clamp(num(j, "repeat", 0), 0, 2));
  c.buffer = std::clamp(num(j, "buffer", 1), 0, 2);
  c.sub_lang = str(j, "subtitle_language");
  c.audio_lang = str(j, "audio_language");
  c.subs_on = flag(j, "subtitles", true);
  c.sub_size = std::clamp(num(j, "subtitle_size", 100), 50, 250);
  c.eq_preset = std::max(0, num(j, "equalizer", 0));
  if (const auto e = j.find("equalizer_bands"); e != j.end() && e->is_array()) {
    for (size_t i = 0; i < c.eq.size() && i < e->size(); ++i) {
      if ((*e)[i].is_number_integer()) c.eq[i] = std::clamp((*e)[i].get<int>(), -20, 20);
    }
  }
  c.night = flag(j, "night_mode", false);
  c.sort = std::clamp(num(j, "sort", 0), 0, 2);
  c.playlists = items(j, "playlists");
  return c;
}

bool save(const std::string& dir, const Config& c) {
  const json j = {{"volume", c.volume}, {"output", static_cast<int>(c.output)}, {"hdmi_sound", c.hdmi_sound_on_monitor},
                  {"processor_only", c.processor_only}, {"resume", c.resume}, {"shuffle", c.shuffle}, {"repeat", static_cast<int>(c.repeat)},
                  {"buffer", c.buffer}, {"subtitle_language", c.sub_lang}, {"audio_language", c.audio_lang},
                  {"subtitles", c.subs_on}, {"subtitle_size", c.sub_size}, {"equalizer", c.eq_preset}, {"equalizer_bands", c.eq},
                  {"night_mode", c.night}, {"sort", c.sort}, {"playlists", list(c.playlists)}};
  return write_atomic(dir + "/config.json", text_of(j));
}

Library::Library(const std::string& dir) : path_(dir + "/library.json") {
  std::string text;
  if (!read_file(path_, text)) return;
  const json j = json::parse(text, nullptr, false);
  if (!j.is_object()) {
    log::warn("library.json is damaged, starting with an empty history");
    return;
  }
  favorites_ = items(j, "favorites");
  const auto h = j.find("history");
  if (h == j.end() || !h->is_array()) return;
  for (const auto& x : *h) {
    Seen s;
    if (!x.is_object() || !x.contains("item") || !from_json(x["item"], s.item)) continue;
    s.position_s = dbl(x, "position");
    s.duration_s = dbl(x, "duration");
    s.when = static_cast<std::time_t>(dbl(x, "when"));
    s.audio = num(x, "audio", 0);
    s.subtitle = num(x, "subtitle", -1);
    history_.push_back(std::move(s));
  }
}

const Seen* Library::find(const std::string& url) const {
  for (const auto& s : history_) {
    if (s.item.url == url) return &s;
  }
  return nullptr;
}

void Library::record(const Seen& seen) {
  const Seen s = seen;  // it may be one of ours
  history_.erase(std::remove_if(history_.begin(), history_.end(), [&s](const Seen& o) { return o.item.url == s.item.url; }), history_.end());
  history_.insert(history_.begin(), s);
  history_.front().when = std::time(nullptr);
  if (history_.size() > kMaxHistory) history_.resize(kMaxHistory);
  save();
}

void Library::forget(const std::string& url) {
  const std::string u = url;
  history_.erase(std::remove_if(history_.begin(), history_.end(), [&u](const Seen& o) { return o.item.url == u; }), history_.end());
  save();
}

void Library::clear_history() {
  history_.clear();
  save();
}

bool Library::is_favorite(const std::string& url) const {
  return std::any_of(favorites_.begin(), favorites_.end(), [&url](const media::Item& i) { return i.url == url; });
}

bool Library::toggle_favorite(const media::Item& item) {
  const media::Item it = item;
  const bool was = is_favorite(it.url);
  if (was) favorites_.erase(std::remove_if(favorites_.begin(), favorites_.end(), [&it](const media::Item& i) { return i.url == it.url; }), favorites_.end());
  else favorites_.push_back(it);
  save();
  return !was;
}

bool Library::save() const {
  json h = json::array();
  for (const auto& s : history_) {
    h.push_back({{"item", to_json(s.item)}, {"position", s.position_s}, {"duration", s.duration_s}, {"when", static_cast<double>(s.when)},
                 {"audio", s.audio}, {"subtitle", s.subtitle}});
  }
  return write_atomic(path_, text_of({{"favorites", list(favorites_)}, {"history", h}}));
}

}  // namespace zlc::store
