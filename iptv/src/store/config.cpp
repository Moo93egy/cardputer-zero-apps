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
#include <random>
#include <sstream>

#include "core/log.h"

namespace smartzeros::store {
namespace {

using nlohmann::json;
namespace fs = std::filesystem;

constexpr size_t kMaxHistory = 60;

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

json entry_json(const iptv::Entry& e) {
  json j = {{"k", iptv::kind_name(e.kind)}, {"id", e.id}, {"n", e.name}};
  auto put = [&j](const char* k, const std::string& v) {
    if (!v.empty()) j[k] = v;
  };
  put("img", e.image);
  put("cat", e.category_id);
  put("url", e.url);
  put("ext", e.ext);
  put("epg", e.epg_id);
  put("cu", e.catchup);
  put("cus", e.catchup_source);
  put("sid", e.series_id);
  put("sn", e.series_name);
  put("g", e.genre);
  if (e.num) j["num"] = e.num;
  if (e.archive) j["arc"] = e.archive_days > 0 ? e.archive_days : 1;
  if (e.year) j["y"] = e.year;
  if (e.rating > 0) j["r"] = e.rating;
  if (e.duration_s) j["d"] = e.duration_s;
  if (e.season >= 0) j["s"] = e.season;
  if (e.episode >= 0) j["e"] = e.episode;
  return j;
}

bool entry_parse(const json& j, iptv::Entry& e) {
  if (!j.is_object() || !iptv::kind_from_name(str(j, "k"), e.kind)) return false;
  e.id = str(j, "id");
  if (e.id.empty()) return false;
  e.name = str(j, "n");
  e.image = str(j, "img");
  e.category_id = str(j, "cat");
  e.url = str(j, "url");
  e.ext = str(j, "ext");
  e.epg_id = str(j, "epg");
  e.catchup = str(j, "cu");
  e.catchup_source = str(j, "cus");
  e.series_id = str(j, "sid");
  e.series_name = str(j, "sn");
  e.genre = str(j, "g");
  e.num = num(j, "num", 0);
  e.archive_days = std::clamp(num(j, "arc", 0), 0, iptv::kMaxArchiveDays);
  e.archive = e.archive_days > 0;
  e.year = num(j, "y", 0);
  e.rating = dbl(j, "r");
  e.duration_s = num(j, "d", 0);
  e.season = num(j, "s", -1);
  e.episode = num(j, "e", -1);
  return true;
}

}  // namespace

const Profile* Config::active() const {
  for (const auto& p : profiles) if (p.id == active_profile) return &p;
  return nullptr;
}

Profile* Config::active() {
  for (auto& p : profiles) if (p.id == active_profile) return &p;
  return nullptr;
}

std::string config_dir() {
  std::vector<std::string> options;
  if (const char* e = std::getenv("SMARTZEROS_HOME"); e && *e) options.emplace_back(e);
  if (const char* h = std::getenv("HOME"); h && *h) options.push_back(std::string(h) + "/.config/smartzeros");
  if (passwd* pw = getpwuid(getuid()); pw && pw->pw_dir && *pw->pw_dir) {
    options.push_back(std::string(pw->pw_dir) + "/.config/smartzeros");
  }
  options.emplace_back("/tmp/smartzeros");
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
  auto ps = j.find("profiles");
  if (ps != j.end() && ps->is_array()) {
    for (const auto& p : *ps) {
      if (!p.is_object()) continue;
      Profile pr;
      pr.id = str(p, "id");
      if (pr.id.empty()) continue;
      pr.name = str(p, "name");
      pr.type = num(p, "type", 0) == 1 ? Profile::Type::M3u : Profile::Type::Xtream;
      pr.server = str(p, "server");
      pr.username = str(p, "username");
      pr.password = str(p, "password");
      pr.m3u_url = str(p, "m3u_url");
      pr.epg_url = str(p, "epg_url");
      pr.user_agent = str(p, "user_agent");
      c.profiles.push_back(std::move(pr));
    }
  }
  c.active_profile = str(j, "active_profile");
  c.volume = std::clamp(num(j, "volume", 80), 0, 100);
  const int o = num(j, "output", 2);
  c.output = (o >= 0 && o <= 2) ? static_cast<Output>(o) : Output::Auto;
  c.hdmi_sound_on_monitor = num(j, "hdmi_sound", 1) != 0;
  c.live_format = num(j, "live_format", 0) == 1 ? LiveFormat::Hls : LiveFormat::Ts;
  const int b = num(j, "buffer", 1);
  c.buffer = (b >= 0 && b <= 2) ? static_cast<Buffer>(b) : Buffer::Normal;
  c.processor_only = num(j, "processor_only", 0) != 0;
  c.hide_adult = num(j, "hide_adult", 1) != 0;
  c.clock_24h = num(j, "clock_24h", 1) != 0;
  c.epg_offset_min = std::clamp(num(j, "epg_offset_min", 0), -720, 720);
  c.autoplay_next = num(j, "autoplay_next", 1) != 0;
  return c;
}

bool save(const std::string& dir, const Config& c) {
  json profiles = json::array();
  for (const auto& p : c.profiles) {
    profiles.push_back({{"id", p.id},
                        {"name", p.name},
                        {"type", static_cast<int>(p.type)},
                        {"server", p.server},
                        {"username", p.username},
                        {"password", p.password},
                        {"m3u_url", p.m3u_url},
                        {"epg_url", p.epg_url},
                        {"user_agent", p.user_agent}});
  }
  json j = {{"profiles", profiles},
            {"active_profile", c.active_profile},
            {"volume", c.volume},
            {"output", static_cast<int>(c.output)},
            {"hdmi_sound", c.hdmi_sound_on_monitor ? 1 : 0},
            {"live_format", static_cast<int>(c.live_format)},
            {"buffer", static_cast<int>(c.buffer)},
            {"processor_only", c.processor_only ? 1 : 0},
            {"hide_adult", c.hide_adult ? 1 : 0},
            {"clock_24h", c.clock_24h ? 1 : 0},
            {"epg_offset_min", c.epg_offset_min},
            {"autoplay_next", c.autoplay_next ? 1 : 0}};
  return write_atomic(dir + "/config.json", j.dump(2, ' ', false, json::error_handler_t::replace));
}

// ---------- Library ----------

Library::Library(std::string dir, std::string profile_id) {
  // Ids are random hex; keep anything else out of the file name anyway.
  std::string safe;
  for (char ch : profile_id) if (std::isalnum(static_cast<unsigned char>(ch))) safe += ch;
  path_ = dir + "/library-" + (safe.empty() ? "default" : safe) + ".json";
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
      iptv::Entry e;
      if (entry_parse(x, e)) favorites_.push_back(std::move(e));
    }
  }
  auto h = j.find("history");
  if (h != j.end() && h->is_array()) {
    for (const auto& x : *h) {
      HistoryItem it;
      auto ej = x.find("entry");
      if (ej == x.end() || !entry_parse(*ej, it.entry)) continue;
      it.position_s = dbl(x, "pos");
      it.duration_s = dbl(x, "dur");
      it.when = static_cast<time_t>(dbl(x, "when"));
      history_.push_back(std::move(it));
    }
  }
}

bool Library::is_favorite(const iptv::Entry& e) const {
  const std::string k = e.key();
  return std::any_of(favorites_.begin(), favorites_.end(), [&k](const iptv::Entry& f) { return f.key() == k; });
}

bool Library::toggle_favorite(const iptv::Entry& e) {
  const std::string k = e.key();
  auto it = std::find_if(favorites_.begin(), favorites_.end(), [&k](const iptv::Entry& f) { return f.key() == k; });
  bool now;
  if (it != favorites_.end()) {
    favorites_.erase(it);
    now = false;
  } else {
    iptv::Entry copy = e;
    copy.plot.clear();  // the details are fetched again when opened; keep the file small
    copy.cast.clear();
    copy.director.clear();
    favorites_.push_back(std::move(copy));
    now = true;
  }
  save();
  return now;
}

std::vector<iptv::Entry> Library::favorites(iptv::Kind kind) const {
  std::vector<iptv::Entry> out;
  for (const auto& f : favorites_) if (f.kind == kind) out.push_back(f);
  return out;
}

void Library::record(const iptv::Entry& e, double position_s, double duration_s) {
  const std::string k = e.key();
  history_.erase(std::remove_if(history_.begin(), history_.end(), [&k](const HistoryItem& h) { return h.entry.key() == k; }),
                 history_.end());
  HistoryItem it;
  it.entry = e;
  it.entry.plot.clear();
  it.entry.cast.clear();
  it.entry.director.clear();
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

const HistoryItem* Library::last_episode(const std::string& series_id) const {
  for (const auto& h : history_) {
    if (h.entry.kind == iptv::Kind::Episode && h.entry.series_id == series_id) return &h;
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
  for (const auto& f : favorites_) fav.push_back(entry_json(f));
  json hist = json::array();
  for (const auto& h : history_) {
    hist.push_back({{"entry", entry_json(h.entry)}, {"pos", h.position_s}, {"dur", h.duration_s}, {"when", static_cast<double>(h.when)}});
  }
  json j = {{"favorites", fav}, {"history", hist}};
  return write_atomic(path_, j.dump(1, ' ', false, json::error_handler_t::replace));
}

std::string entry_to_json(const iptv::Entry& e) { return entry_json(e).dump(-1, ' ', false, json::error_handler_t::replace); }

bool entry_from_json(const std::string& text, iptv::Entry& out) {
  const json j = json::parse(text, nullptr, false);
  return !j.is_discarded() && entry_parse(j, out);
}

std::string new_profile_id() {
  std::random_device rd;
  std::mt19937_64 g(rd());
  char buf[20];
  std::snprintf(buf, sizeof(buf), "%012llx", static_cast<unsigned long long>(g() & 0xFFFFFFFFFFFFull));
  return buf;
}

}  // namespace smartzeros::store
