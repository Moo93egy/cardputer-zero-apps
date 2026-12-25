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
#include "media/entry_json.h"

namespace cszr::store {
namespace {

using nlohmann::json;
namespace fs = std::filesystem;

constexpr size_t kMaxHistory = 120;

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

bool read_file(const std::string& path, std::string& out) {
  std::ifstream in(path);
  if (!in) return false;
  std::stringstream ss;
  ss << in.rdbuf();
  out = ss.str();
  return true;
}

// Until 0.3.1 the app was called ZeroStream. Takes over the folder it left in the same place, once.
void take_over_old(const std::string& dir) {
  std::error_code ec;
  const std::filesystem::path now(dir), old = now.parent_path() / "zerostream";
  if (std::filesystem::exists(now, ec) || !std::filesystem::is_directory(old, ec)) return;
  std::filesystem::rename(old, now, ec);
}

}  // namespace

std::string config_dir() {
  std::vector<std::string> options;
  if (const char* e = std::getenv("CSZR_HOME"); e && *e) options.emplace_back(e);
  if (const char* h = std::getenv("HOME"); h && *h) {
    options.push_back(std::string(h) + "/.config/cloudstream-zr");
    take_over_old(options.back());
  }
  if (passwd* pw = getpwuid(getuid()); pw && pw->pw_dir && *pw->pw_dir) {
    options.push_back(std::string(pw->pw_dir) + "/.config/cloudstream-zr");
    take_over_old(options.back());
  }
  options.emplace_back("/tmp/cloudstream-zr");
  for (const auto& d : options) {
    if (ensure_dir(d) && access(d.c_str(), W_OK) == 0) return d;
  }
  return "/tmp";
}

Config load(const std::string& dir, bool* damaged) {
  Config c;
  if (damaged) *damaged = false;
  std::string text;
  if (!read_file(dir + "/config.json", text)) return c;
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) {
    if (damaged) *damaged = true;
    log::warn("config.json is damaged, starting fresh");
    return c;
  }
  if (auto list = j.find("repositories"); list != j.end() && list->is_array()) {
    for (const auto& r : *list) if (r.is_object() && !str(r, "url").empty()) c.repositories.push_back({str(r, "url"), str(r, "name")});
  }
  if (const std::string s = str(j, "source"); !s.empty()) c.source = s;
  c.extensions_ok = num(j, "extensions_ok", 0) != 0;
  c.quality = std::clamp(num(j, "quality", 0), 0, 1080);
  c.subtitles = str(j, "subtitles");
  c.volume = std::clamp(num(j, "volume", 80), 0, 100);
  const int o = num(j, "output", 2);
  c.output = (o >= 0 && o <= 2) ? static_cast<Output>(o) : Output::Auto;
  c.hdmi_sound_on_monitor = num(j, "hdmi_sound", 1) != 0;
  const int b = num(j, "buffer", 1);
  c.buffer = (b >= 0 && b <= 2) ? static_cast<Buffer>(b) : Buffer::Normal;
  c.processor_only = num(j, "processor_only", 0) != 0;
  c.clock_24h = num(j, "clock_24h", 1) != 0;
  c.autoplay_next = num(j, "autoplay_next", 1) != 0;
  return c;
}

bool save(const std::string& dir, const Config& c) {
  json repositories = json::array();
  for (const auto& r : c.repositories) repositories.push_back({{"url", r.url}, {"name", r.name}});
  json j = {{"repositories", repositories},
            {"source", c.source},
            {"extensions_ok", c.extensions_ok ? 1 : 0},
            {"quality", c.quality},
            {"subtitles", c.subtitles},
            {"volume", c.volume},
            {"output", static_cast<int>(c.output)},
            {"hdmi_sound", c.hdmi_sound_on_monitor ? 1 : 0},
            {"buffer", static_cast<int>(c.buffer)},
            {"processor_only", c.processor_only ? 1 : 0},
            {"clock_24h", c.clock_24h ? 1 : 0},
            {"autoplay_next", c.autoplay_next ? 1 : 0}};
  return write_atomic(dir + "/config.json", j.dump(2, ' ', false, json::error_handler_t::replace));
}

// ---------- Library ----------

Library::Library(const std::string& dir) : path_(dir + "/library.json") {
  std::string text;
  if (!read_file(path_, text)) return;
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.is_object()) {
    log::warn("%s is damaged, starting with an empty library", path_.c_str());
    return;
  }
  auto f = j.find("favorites");
  if (f != j.end() && f->is_array()) {
    for (const auto& x : *f) {
      media::Entry e;
      if (media::from_json(x, e)) favorites_.push_back(std::move(e));
    }
  }
  auto h = j.find("history");
  if (h != j.end() && h->is_array()) {
    for (const auto& x : *h) {
      HistoryItem it;
      auto ej = x.find("entry");
      if (ej == x.end() || !media::from_json(*ej, it.entry)) continue;
      it.position_s = dbl(x, "pos");
      it.duration_s = dbl(x, "dur");
      it.when = static_cast<time_t>(dbl(x, "when"));
      history_.push_back(std::move(it));
    }
  }
}

bool Library::is_favorite(const media::Entry& e) const {
  const std::string k = e.key();
  return std::any_of(favorites_.begin(), favorites_.end(), [&k](const media::Entry& f) { return f.key() == k; });
}

bool Library::toggle_favorite(const media::Entry& e) {
  const std::string k = e.key();
  auto it = std::find_if(favorites_.begin(), favorites_.end(), [&k](const media::Entry& f) { return f.key() == k; });
  bool now;
  if (it != favorites_.end()) {
    favorites_.erase(it);
    now = false;
  } else {
    media::Entry copy = e;
    copy.plot.clear();  // the details are fetched again when opened; keep the file small
    copy.cast.clear();
    favorites_.insert(favorites_.begin(), std::move(copy));
    now = true;
  }
  save();
  return now;
}

void Library::record(const media::Entry& e, double position_s, double duration_s) {
  const std::string k = e.key();
  history_.erase(std::remove_if(history_.begin(), history_.end(), [&k](const HistoryItem& h) { return h.entry.key() == k; }),
                 history_.end());
  HistoryItem it;
  it.entry = e;
  it.entry.plot.clear();
  it.entry.cast.clear();
  it.position_s = position_s;
  it.duration_s = duration_s;
  it.when = std::time(nullptr);
  history_.insert(history_.begin(), std::move(it));
  if (history_.size() > kMaxHistory) history_.resize(kMaxHistory);
  save();
}

const HistoryItem* Library::find(const std::string& key) const {
  for (const auto& h : history_) if (h.entry.key() == key) return &h;
  return nullptr;
}

const HistoryItem* Library::last_episode(const std::string& source, const std::string& series_id) const {
  for (const auto& h : history_) {
    if (h.entry.kind == media::Kind::Episode && h.entry.source == source && h.entry.series_id == series_id) return &h;
  }
  return nullptr;
}

void Library::remove_history(const std::string& key) {
  history_.erase(std::remove_if(history_.begin(), history_.end(), [&key](const HistoryItem& h) { return h.entry.key() == key; }),
                 history_.end());
  save();
}

void Library::clear_history() {
  history_.clear();
  save();
}

bool Library::save() const {
  if (path_.empty()) return false;
  json fav = json::array();
  for (const auto& f : favorites_) fav.push_back(media::to_json(f));
  json hist = json::array();
  for (const auto& h : history_) {
    hist.push_back({{"entry", media::to_json(h.entry)}, {"pos", h.position_s}, {"dur", h.duration_s}, {"when", static_cast<double>(h.when)}});
  }
  json j = {{"favorites", fav}, {"history", hist}};
  return write_atomic(path_, j.dump(1, ' ', false, json::error_handler_t::replace));
}

}  // namespace cszr::store
