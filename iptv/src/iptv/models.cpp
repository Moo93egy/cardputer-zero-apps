#include "iptv/models.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <nlohmann/json.hpp>
#include <set>

namespace smartzeros::iptv {
namespace {

using nlohmann::json;

constexpr long long kMaxTime = 253402300799;          // the end of the year 9999
constexpr long long kMaxDuration = 30LL * 24 * 3600;  // seconds; anything longer is not a real length
constexpr int kMaxChannelNumber = 999999999;

// Xtream panels send the same field as a string, a number, null or false depending on the panel.
std::string s_of(const json& j, const char* key) {
  auto it = j.find(key);
  if (it == j.end() || it->is_null()) return {};
  if (it->is_string()) return it->get<std::string>();
  if (it->is_number_integer()) return std::to_string(it->get<long long>());
  if (it->is_number_float()) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%g", it->get<double>());
    return buf;
  }
  return {};
}

long long i_of(const json& j, const char* key, long long fallback = 0) {
  auto it = j.find(key);
  if (it == j.end() || it->is_null()) return fallback;
  if (it->is_number_integer()) return it->get<long long>();
  if (it->is_number_float()) {
    const double v = it->get<double>();
    return std::abs(v) < 9e18 ? static_cast<long long>(v) : fallback;
  }
  if (it->is_boolean()) return it->get<bool>() ? 1 : 0;
  if (it->is_string()) {
    const std::string s = it->get<std::string>();
    char* end = nullptr;
    const long long v = std::strtoll(s.c_str(), &end, 10);
    return end != s.c_str() ? v : fallback;
  }
  return fallback;
}

int to_int(long long v) {
  return static_cast<int>(std::clamp<long long>(v, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
}

int int_of(const json& j, const char* key, int fallback = 0) { return to_int(i_of(j, key, fallback)); }

// Like atoi, but a number that is too big becomes the biggest int.
int int_from(const std::string& s) { return to_int(std::strtoll(s.c_str(), nullptr, 10)); }

int archive_days_from(long long v) { return static_cast<int>(std::clamp<long long>(v, 0, kMaxArchiveDays)); }

// Unix time; 0 (unknown) for what cannot be a date, so that sums with it never overflow.
time_t time_of(const json& j, const char* key) {
  const long long v = i_of(j, key);
  return v > 0 && v <= kMaxTime ? static_cast<time_t>(v) : 0;
}

// Seconds; 0 (unknown) for what cannot be a length.
int length_of(long long secs) { return secs > 0 && secs <= kMaxDuration ? static_cast<int>(secs) : 0; }
int length_of_minutes(long long mins) { return mins > 0 && mins <= kMaxDuration / 60 ? static_cast<int>(mins * 60) : 0; }

double d_of(const json& j, const char* key) {
  auto it = j.find(key);
  if (it == j.end() || it->is_null()) return 0;
  if (it->is_number()) return it->get<double>();
  if (it->is_string()) {
    const std::string s = it->get<std::string>();
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    return (end != s.c_str() && std::isfinite(v)) ? v : 0;
  }
  return 0;
}

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

int year_of(const std::string& s) {
  // "2019-05-01", "2019", "01/05/2019"
  for (size_t i = 0; i + 4 <= s.size(); ++i) {
    if (std::isdigit(static_cast<unsigned char>(s[i])) && std::isdigit(static_cast<unsigned char>(s[i + 1])) &&
        std::isdigit(static_cast<unsigned char>(s[i + 2])) && std::isdigit(static_cast<unsigned char>(s[i + 3])) &&
        (i + 4 == s.size() || !std::isdigit(static_cast<unsigned char>(s[i + 4])))) {
      const int y = std::atoi(s.substr(i, 4).c_str());
      if (y > 1880 && y < 2100) return y;
    }
  }
  return 0;
}

// "01:52:00" or "112 min" -> seconds
int duration_of(const json& info) {
  const int secs = length_of(i_of(info, "duration_secs"));
  if (secs > 0) return secs;
  const std::string d = s_of(info, "duration");
  int h = 0, m = 0, s = 0;
  if (std::sscanf(d.c_str(), "%d:%d:%d", &h, &m, &s) == 3) return length_of(h * 3600LL + m * 60LL + s);
  return length_of_minutes(i_of(info, "episode_run_time"));
}

// Keeps only the keys a list needs, so a 40 000-film catalogue does not build a huge JSON tree.
json parse_filtered(const std::string& body, const std::set<std::string>& keep) {
  json::parser_callback_t cb = [&keep](int depth, json::parse_event_t event, json& parsed) {
    if (event == json::parse_event_t::key && depth == 2) return keep.count(parsed.get<std::string>()) > 0;
    return true;
  };
  return json::parse(body, cb, false);
}

const json* first_array(const json& j) {
  if (j.is_array()) return &j;
  return nullptr;
}

}  // namespace

const char* kind_name(Kind k) {
  switch (k) {
    case Kind::Live: return "live";
    case Kind::Movie: return "movie";
    case Kind::Series: return "series";
    case Kind::Episode: return "episode";
  }
  return "live";
}

bool kind_from_name(const std::string& s, Kind& out) {
  if (s == "live") out = Kind::Live;
  else if (s == "movie") out = Kind::Movie;
  else if (s == "series") out = Kind::Series;
  else if (s == "episode") out = Kind::Episode;
  else return false;
  return true;
}

// ---------- Xtream ----------

Result<Account> parse_xtream_account(const std::string& body) {
  const json j = json::parse(body, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return Result<Account>::fail(ErrorKind::Parse, "The server did not answer like an Xtream Codes panel");
  auto ui = j.find("user_info");
  if (ui == j.end() || !ui->is_object()) return Result<Account>::fail(ErrorKind::Parse, "The server did not answer like an Xtream Codes panel");
  if (i_of(*ui, "auth", 1) == 0) return Result<Account>::fail(ErrorKind::Unauthorized, "Wrong user name or password");
  Account a;
  a.status = s_of(*ui, "status");
  a.expires = time_of(*ui, "exp_date");
  a.max_connections = int_of(*ui, "max_connections");
  a.active_connections = int_of(*ui, "active_cons");
  a.trial = i_of(*ui, "is_trial") != 0;
  a.message = html_strip(s_of(*ui, "message"));
  auto si = j.find("server_info");
  if (si != j.end() && si->is_object()) {
    const std::string url = s_of(*si, "url");
    const std::string proto = s_of(*si, "server_protocol");
    std::string port = proto == "https" ? s_of(*si, "https_port") : s_of(*si, "port");
    if (!url.empty()) {
      a.server_url = (proto.empty() ? "http" : proto) + "://" + url;
      if (!port.empty() && port != "80" && port != "443") a.server_url += ":" + port;
    }
    a.timezone = s_of(*si, "timezone");
  }
  if (!a.status.empty() && a.status != "Active") {
    Result<Account> r = Result<Account>::fail(ErrorKind::Expired, "Account " + lower(a.status));
    r.value = a;
    return r;
  }
  return Result<Account>::of(std::move(a));
}

Result<std::vector<Category>> parse_xtream_categories(const std::string& body) {
  const json j = json::parse(body, nullptr, false);
  if (j.is_discarded()) return Result<std::vector<Category>>::fail(ErrorKind::Parse, "Bad category list");
  std::vector<Category> out;
  if (!j.is_array()) return Result<std::vector<Category>>::of(out);  // some panels send {} for none
  for (const auto& c : j) {
    if (!c.is_object()) continue;
    Category cat;
    cat.id = s_of(c, "category_id");
    cat.name = trim(s_of(c, "category_name"));
    if (cat.id.empty()) continue;
    if (cat.name.empty()) cat.name = "Category " + cat.id;
    out.push_back(std::move(cat));
  }
  return Result<std::vector<Category>>::of(std::move(out));
}

Result<std::vector<Entry>> parse_xtream_streams(const std::string& body, Kind kind) {
  static const std::set<std::string> keep = {
      "num", "name", "title", "stream_id", "series_id", "stream_icon", "cover", "category_id", "epg_channel_id",
      "tv_archive", "tv_archive_duration", "container_extension", "rating", "rating_5based", "year", "releaseDate",
      "release_date", "plot", "genre", "cast", "director", "added", "last_modified", "episode_run_time"};
  const json j = parse_filtered(body, keep);
  if (j.is_discarded()) return Result<std::vector<Entry>>::fail(ErrorKind::Parse, "Bad list from the server");
  std::vector<Entry> out;
  const json* arr = first_array(j);
  if (!arr) return Result<std::vector<Entry>>::of(out);
  out.reserve(arr->size());
  for (const auto& s : *arr) {
    if (!s.is_object()) continue;
    Entry e;
    e.kind = kind;
    e.id = s_of(s, kind == Kind::Series ? "series_id" : "stream_id");
    if (e.id.empty()) continue;
    e.name = trim(s_of(s, "name"));
    if (e.name.empty()) e.name = trim(s_of(s, "title"));
    e.image = s_of(s, kind == Kind::Series ? "cover" : "stream_icon");
    e.category_id = s_of(s, "category_id");
    e.num = int_of(s, "num");
    e.ext = s_of(s, "container_extension");
    if (kind == Kind::Live) {
      e.epg_id = s_of(s, "epg_channel_id");
      e.archive = i_of(s, "tv_archive") != 0;
      e.archive_days = archive_days_from(i_of(s, "tv_archive_duration"));
    } else {
      e.rating = d_of(s, "rating");
      if (e.rating <= 0) e.rating = d_of(s, "rating_5based") * 2;
      e.rating = std::clamp(e.rating, 0.0, 10.0);
      e.year = int_of(s, "year");
      if (e.year <= 0) e.year = year_of(s_of(s, "releaseDate"));
      if (e.year <= 0) e.year = year_of(s_of(s, "release_date"));
      if (e.year <= 0) e.year = year_of(e.name);
      e.plot = s_of(s, "plot");
      e.genre = s_of(s, "genre");
      e.cast = s_of(s, "cast");
      e.director = s_of(s, "director");
      e.added = s_of(s, kind == Kind::Series ? "last_modified" : "added");
      e.duration_s = length_of_minutes(i_of(s, "episode_run_time"));
    }
    out.push_back(std::move(e));
  }
  return Result<std::vector<Entry>>::of(std::move(out));
}

Result<Entry> parse_xtream_vod_info(const std::string& body, const Entry& base) {
  const json j = json::parse(body, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return Result<Entry>::fail(ErrorKind::Parse, "Bad film details");
  Entry e = base;
  auto info = j.find("info");
  if (info != j.end() && info->is_object()) {
    auto pick = [&](std::string& field, const char* key) {
      const std::string v = trim(s_of(*info, key));
      if (!v.empty()) field = v;
    };
    pick(e.plot, "plot");
    if (e.plot.empty()) pick(e.plot, "description");
    pick(e.cast, "cast");
    if (e.cast.empty()) pick(e.cast, "actors");
    pick(e.director, "director");
    pick(e.genre, "genre");
    std::string img;
    pick(img, "movie_image");
    if (img.empty()) pick(img, "cover_big");
    if (!img.empty() && e.image.empty()) e.image = img;
    const double r = d_of(*info, "rating");
    if (r > 0) e.rating = std::min(10.0, r);
    const int y = year_of(s_of(*info, "releasedate"));
    if (y > 0) e.year = y;
    const int d = duration_of(*info);
    if (d > 0) e.duration_s = d;
  }
  auto md = j.find("movie_data");
  if (md != j.end() && md->is_object()) {
    const std::string ext = s_of(*md, "container_extension");
    if (!ext.empty()) e.ext = ext;
    if (e.name.empty()) e.name = s_of(*md, "name");
  }
  return Result<Entry>::of(std::move(e));
}

Result<SeriesInfo> parse_xtream_series_info(const std::string& body, const Entry& show) {
  const json j = json::parse(body, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return Result<SeriesInfo>::fail(ErrorKind::Parse, "Bad series details");
  SeriesInfo si;
  si.show = show;
  auto info = j.find("info");
  if (info != j.end() && info->is_object()) {
    const std::string plot = trim(s_of(*info, "plot"));
    if (!plot.empty()) si.show.plot = plot;
    if (si.show.cast.empty()) si.show.cast = s_of(*info, "cast");
    if (si.show.director.empty()) si.show.director = s_of(*info, "director");
    if (si.show.genre.empty()) si.show.genre = s_of(*info, "genre");
    if (si.show.image.empty()) si.show.image = s_of(*info, "cover");
    const double r = d_of(*info, "rating");
    if (r > 0) si.show.rating = std::min(10.0, r);
    if (si.show.year <= 0) si.show.year = year_of(s_of(*info, "releaseDate"));
  }
  std::map<int, std::string> season_names;
  auto seasons = j.find("seasons");
  if (seasons != j.end() && seasons->is_array()) {
    for (const auto& s : *seasons) {
      if (!s.is_object()) continue;
      const int n = int_of(s, "season_number", -1);
      if (n >= 0) season_names[n] = trim(s_of(s, "name"));
    }
  }
  std::map<int, std::vector<Entry>> by_season;
  auto add_episode = [&](const json& ep, int season_hint) {
    if (!ep.is_object()) return;
    Entry e;
    e.kind = Kind::Episode;
    e.id = s_of(ep, "id");
    if (e.id.empty()) return;
    e.name = trim(s_of(ep, "title"));
    e.ext = s_of(ep, "container_extension");
    e.season = int_of(ep, "season", season_hint);
    e.episode = int_of(ep, "episode_num", -1);
    e.series_id = show.id;
    e.series_name = show.name;
    e.category_id = show.category_id;
    auto in = ep.find("info");
    if (in != ep.end() && in->is_object()) {
      e.plot = trim(s_of(*in, "plot"));
      e.image = s_of(*in, "movie_image");
      e.rating = std::clamp(d_of(*in, "rating"), 0.0, 10.0);
      e.duration_s = duration_of(*in);
      e.year = year_of(s_of(*in, "releasedate"));
    }
    if (e.image.empty()) e.image = show.image;
    by_season[e.season].push_back(std::move(e));
  };
  auto eps = j.find("episodes");
  if (eps != j.end()) {
    if (eps->is_object()) {
      for (auto it = eps->begin(); it != eps->end(); ++it) {
        const int hint = int_from(it.key());
        if (it->is_array()) for (const auto& ep : *it) add_episode(ep, hint);
      }
    } else if (eps->is_array()) {
      for (const auto& group : *eps) {
        if (group.is_array()) for (const auto& ep : group) add_episode(ep, 1);
        else add_episode(group, 1);
      }
    }
  }
  for (auto& [n, list] : by_season) {
    std::stable_sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) { return a.episode < b.episode; });
    Season s;
    s.number = n;
    auto nm = season_names.find(n);
    s.name = (nm != season_names.end() && !nm->second.empty()) ? nm->second : "Season " + std::to_string(n);
    s.episodes = std::move(list);
    si.seasons.push_back(std::move(s));
  }
  return Result<SeriesInfo>::of(std::move(si));
}

Result<std::vector<Programme>> parse_xtream_epg(const std::string& body) {
  const json j = json::parse(body, nullptr, false);
  if (j.is_discarded()) return Result<std::vector<Programme>>::fail(ErrorKind::Parse, "Bad guide data");
  std::vector<Programme> out;
  const json* list = nullptr;
  if (j.is_object()) {
    auto it = j.find("epg_listings");
    if (it != j.end() && it->is_array()) list = &*it;
  } else if (j.is_array()) {
    list = &j;
  }
  if (!list) return Result<std::vector<Programme>>::of(out);
  for (const auto& p : *list) {
    if (!p.is_object()) continue;
    Programme g;
    g.title = trim(base64_decode(s_of(p, "title")));
    g.description = trim(base64_decode(s_of(p, "description")));
    g.start = time_of(p, "start_timestamp");
    g.end = time_of(p, "stop_timestamp");
    g.server_start = s_of(p, "start");
    if (g.start <= 0) g.start = parse_server_time(g.server_start);
    if (g.end <= 0) g.end = parse_server_time(s_of(p, "end"));
    g.has_archive = i_of(p, "has_archive") != 0;
    if (g.title.empty() || g.end <= g.start) continue;
    out.push_back(std::move(g));
  }
  std::sort(out.begin(), out.end(), [](const Programme& a, const Programme& b) { return a.start < b.start; });
  return Result<std::vector<Programme>>::of(std::move(out));
}

// ---------- M3U ----------

namespace {

// Reads key="value" pairs from an #EXTINF line (up to the title comma outside quotes).
std::map<std::string, std::string> extinf_attrs(const std::string& line, std::string& title) {
  std::map<std::string, std::string> a;
  size_t i = line.find(':');
  if (i == std::string::npos) return a;
  ++i;
  // Skip the duration.
  while (i < line.size() && (std::isdigit(static_cast<unsigned char>(line[i])) || line[i] == '-' || line[i] == '.')) ++i;
  while (i < line.size()) {
    while (i < line.size() && line[i] == ' ') ++i;
    if (i >= line.size()) break;
    if (line[i] == ',') {
      title = trim(line.substr(i + 1));
      return a;
    }
    size_t eq = line.find('=', i);
    size_t comma = line.find(',', i);
    if (eq == std::string::npos || (comma != std::string::npos && comma < eq)) {
      if (comma == std::string::npos) break;
      i = comma;
      continue;
    }
    std::string key = lower(trim(line.substr(i, eq - i)));
    size_t v = eq + 1;
    std::string value;
    if (v < line.size() && (line[v] == '"' || line[v] == '\'')) {
      const char q = line[v];
      size_t end = line.find(q, v + 1);
      if (end == std::string::npos) end = line.size();
      value = line.substr(v + 1, end - v - 1);
      i = end + 1;
    } else {
      size_t end = v;
      while (end < line.size() && line[end] != ' ' && line[end] != ',') ++end;
      value = line.substr(v, end - v);
      i = end;
    }
    a[key] = value;
  }
  return a;
}

std::string url_ext(const std::string& url) {
  std::string path = url.substr(0, url.find('?'));
  const size_t slash = path.rfind('/');
  const size_t dot = path.rfind('.');
  if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
  return lower(path.substr(dot + 1));
}

}  // namespace

Result<Playlist> parse_m3u(const std::string& body) {
  Playlist pl;
  size_t pos = 0;
  if (body.compare(0, 3, "\xEF\xBB\xBF") == 0) pos = 3;
  bool seen_header = false, seen_entry = false;
  std::string pending_extinf, pending_group;
  std::map<std::string, std::string> live_groups, movie_groups;  // name -> id
  std::vector<std::string> live_order, movie_order;
  std::map<std::string, int> live_count, movie_count;
  auto group_id = [](std::map<std::string, std::string>& groups, std::vector<std::string>& order, const std::string& name) {
    auto it = groups.find(name);
    if (it != groups.end()) return it->second;
    const std::string id = "g" + std::to_string(groups.size() + 1);
    groups[name] = id;
    order.push_back(name);
    return id;
  };
  int number = 0;
  while (pos < body.size()) {
    size_t nl = body.find('\n', pos);
    if (nl == std::string::npos) nl = body.size();
    std::string line = body.substr(pos, nl - pos);
    pos = nl + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    line = trim(line);
    if (line.empty()) continue;
    if (line.rfind("#EXTM3U", 0) == 0) {
      seen_header = true;
      std::string t;
      auto a = extinf_attrs("#EXTM3U:0 " + line.substr(7) + ",", t);
      if (a.count("url-tvg")) pl.epg_url = a["url-tvg"];
      else if (a.count("x-tvg-url")) pl.epg_url = a["x-tvg-url"];
      const size_t c = pl.epg_url.find(',');
      if (c != std::string::npos) pl.epg_url = pl.epg_url.substr(0, c);  // several guides: the first
      continue;
    }
    if (line.rfind("#EXTINF", 0) == 0) {
      pending_extinf = line;
      continue;
    }
    if (line.rfind("#EXTGRP:", 0) == 0) {
      pending_group = trim(line.substr(8));
      continue;
    }
    if (line[0] == '#') continue;
    // A URL line.
    if (line.find("://") == std::string::npos) {
      pending_extinf.clear();
      continue;
    }
    seen_entry = true;
    std::string title;
    auto a = extinf_attrs(pending_extinf, title);
    Entry e;
    e.url = line;
    e.id = fnv_hex(line);
    e.name = !title.empty() ? title : (a.count("tvg-name") ? a["tvg-name"] : "Channel");
    e.image = a.count("tvg-logo") ? a["tvg-logo"] : "";
    e.epg_id = a.count("tvg-id") ? a["tvg-id"] : "";
    std::string group = a.count("group-title") ? trim(a["group-title"]) : pending_group;
    if (group.empty()) group = "Other";
    const std::string lurl = lower(line);
    const bool movie = lurl.find("/movie/") != std::string::npos;
    const bool episode = lurl.find("/series/") != std::string::npos;
    e.ext = url_ext(line);
    if (movie) {
      e.kind = Kind::Movie;
      e.category_id = group_id(movie_groups, movie_order, group);
      ++movie_count[e.category_id];
      e.year = year_of(e.name);
      pl.movies.push_back(std::move(e));
    } else if (episode) {
      e.kind = Kind::Episode;
      e.category_id = group;
      pl.series_episodes.push_back(std::move(e));
    } else {
      e.kind = Kind::Live;
      e.num = a.count("tvg-chno") ? int_from(a["tvg-chno"]) : 0;
      if (e.num <= 0 || e.num > kMaxChannelNumber) e.num = number + 1;
      number = std::max(number, e.num);
      const std::string cu = a.count("catchup") ? a["catchup"] : (a.count("catchup-type") ? a["catchup-type"] : "");
      if (!cu.empty() || a.count("timeshift") || a.count("tvg-rec") || a.count("catchup-days")) {
        e.archive = true;
        e.catchup = cu.empty() ? "default" : lower(cu);
        e.catchup_source = a.count("catchup-source") ? a["catchup-source"] : "";
        e.archive_days = archive_days_from(int_from(a.count("catchup-days") ? a["catchup-days"] : (a.count("timeshift") ? a["timeshift"] : "1")));
        if (e.archive_days <= 0) e.archive_days = 1;
      }
      e.category_id = group_id(live_groups, live_order, group);
      ++live_count[e.category_id];
      pl.live.push_back(std::move(e));
    }
    pending_extinf.clear();
    pending_group.clear();
  }
  if (!seen_header && !seen_entry) return Result<Playlist>::fail(ErrorKind::Parse, "This is not an M3U playlist");
  for (const auto& n : live_order) pl.live_groups.push_back({live_groups[n], n, live_count[live_groups[n]]});
  for (const auto& n : movie_order) pl.movie_groups.push_back({movie_groups[n], n, movie_count[movie_groups[n]]});
  return Result<Playlist>::of(std::move(pl));
}

// ---------- XMLTV ----------

time_t parse_xmltv_time(const std::string& s) {
  int Y, M, D, h, m, sec = 0;
  if (s.size() < 12 || std::sscanf(s.c_str(), "%4d%2d%2d%2d%2d", &Y, &M, &D, &h, &m) != 5) return 0;
  if (s.size() >= 14 && std::isdigit(static_cast<unsigned char>(s[12]))) sec = std::atoi(s.substr(12, 2).c_str());
  std::tm tm{};
  tm.tm_year = Y - 1900;
  tm.tm_mon = M - 1;
  tm.tm_mday = D;
  tm.tm_hour = h;
  tm.tm_min = m;
  tm.tm_sec = sec;
  time_t t = timegm(&tm);
  const size_t sp = s.find_first_of("+-", 12);
  if (sp != std::string::npos && sp + 5 <= s.size()) {
    const int sign = s[sp] == '-' ? -1 : 1;
    const int oh = std::atoi(s.substr(sp + 1, 2).c_str()), om = std::atoi(s.substr(sp + 3, 2).c_str());
    t -= sign * (oh * 3600 + om * 60);
  }
  return t;
}

XmltvParser::XmltvParser(std::function<bool(const std::string&)> wanted, time_t from, time_t to)
    : wanted_(std::move(wanted)), from_(from), to_(to) {}

namespace {
std::string attr(const std::string& el, const char* name) {
  const std::string key = std::string(name) + "=";
  size_t p = 0;
  while ((p = el.find(key, p)) != std::string::npos) {
    if (p > 0 && !std::isspace(static_cast<unsigned char>(el[p - 1]))) {
      p += key.size();
      continue;
    }
    p += key.size();
    if (p >= el.size()) return {};
    const char q = el[p];
    if (q != '"' && q != '\'') return {};
    const size_t end = el.find(q, p + 1);
    if (end == std::string::npos) return {};
    return xml_unescape(el.substr(p + 1, end - p - 1));
  }
  return {};
}

std::string inner(const std::string& el, const char* tag) {
  const std::string open = std::string("<") + tag;
  size_t p = el.find(open);
  while (p != std::string::npos) {
    const char c = p + open.size() < el.size() ? el[p + open.size()] : '\0';
    if (c == '>' || c == ' ' || c == '/') break;
    p = el.find(open, p + 1);
  }
  if (p == std::string::npos) return {};
  const size_t gt = el.find('>', p);
  if (gt == std::string::npos || el[gt - 1] == '/') return {};
  const size_t close = el.find(std::string("</") + tag, gt);
  if (close == std::string::npos) return {};
  std::string v = el.substr(gt + 1, close - gt - 1);
  if (v.rfind("<![CDATA[", 0) == 0 && v.size() >= 12) return v.substr(9, v.size() - 12);
  return xml_unescape(v);
}
}  // namespace

void XmltvParser::feed(const char* data, size_t n) {
  buf_.append(data, n);
  size_t pos = 0;
  for (;;) {
    const size_t p1 = buf_.find("<programme", pos);
    const size_t c1 = buf_.find("<channel", pos);
    size_t start = std::min(p1, c1);
    if (start == std::string::npos) {
      // Keep a little tail in case a tag is split between chunks.
      if (buf_.size() - pos > 32) pos = buf_.size() - 32;
      break;
    }
    const bool programme = start == p1;
    const char* close = programme ? "</programme>" : "</channel>";
    size_t end = buf_.find(close, start);
    if (end == std::string::npos) {
      // <channel id="x"/> has no closing tag.
      if (!programme) {
        const size_t gt = buf_.find('>', start);
        if (gt != std::string::npos && buf_[gt - 1] == '/') {
          pos = gt + 1;
          continue;
        }
      }
      pos = start;
      break;
    }
    end += std::strlen(close);
    parse_element(buf_.substr(start, end - start));
    pos = end;
  }
  buf_.erase(0, pos);
  if (buf_.size() > 1024 * 1024) buf_.clear();  // a broken file: never grow without end
}

void XmltvParser::finish() { buf_.clear(); }

void XmltvParser::parse_element(const std::string& el) {
  if (el.rfind("<channel", 0) == 0) {
    const std::string id = attr(el.substr(0, el.find('>')), "id");
    const std::string name = inner(el, "display-name");
    if (!id.empty() && !name.empty()) names_[id] = name;
    return;
  }
  const std::string head = el.substr(0, el.find('>'));
  const std::string ch = attr(head, "channel");
  if (ch.empty() || (wanted_ && !wanted_(ch))) return;
  Programme p;
  p.start = parse_xmltv_time(attr(head, "start"));
  p.end = parse_xmltv_time(attr(head, "stop"));
  if (p.end <= from_ || p.start >= to_ || p.end <= p.start) return;
  p.title = trim(inner(el, "title"));
  p.description = trim(inner(el, "desc"));
  if (p.description.size() > 600) p.description = p.description.substr(0, 600) + "...";
  if (p.title.empty()) return;
  out_[ch].push_back(std::move(p));
  ++count_;
}

// ---------- helpers ----------

std::string base64_decode(const std::string& in) {
  static const std::string chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  // Some panels send plain text: only decode what looks like base64.
  if (in.empty()) return in;
  for (char c : in) {
    if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '/' || c == '=' || c == '\n' || c == '\r')) return in;
  }
  if (in.size() % 4 != 0) return in;
  std::string out;
  uint32_t val = 0;  // unsigned: the bits already written run out at the top
  int bits = -8;
  for (char c : in) {
    if (c == '=' || c == '\n' || c == '\r') continue;
    const size_t p = chars.find(c);
    if (p == std::string::npos) return in;
    val = (val << 6) + static_cast<uint32_t>(p);
    bits += 6;
    if (bits >= 0) {
      out.push_back(static_cast<char>((val >> bits) & 0xFF));
      bits -= 8;
    }
  }
  return out;
}

std::string xml_unescape(const std::string& s) {
  if (s.find('&') == std::string::npos) return s;
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '&') {
      out += s[i];
      continue;
    }
    const size_t semi = s.find(';', i);
    if (semi == std::string::npos || semi - i > 10) {
      out += s[i];
      continue;
    }
    const std::string ent = s.substr(i + 1, semi - i - 1);
    if (ent == "amp") out += '&';
    else if (ent == "lt") out += '<';
    else if (ent == "gt") out += '>';
    else if (ent == "quot") out += '"';
    else if (ent == "apos") out += '\'';
    else if (!ent.empty() && ent[0] == '#') {
      long cp = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X') ? std::strtol(ent.c_str() + 2, nullptr, 16)
                                                                   : std::strtol(ent.c_str() + 1, nullptr, 10);
      if (cp <= 0 || cp > 0x10FFFF) cp = '?';
      if (cp < 0x80) out += static_cast<char>(cp);
      else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
      } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
      } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
      }
    } else {
      out += s.substr(i, semi - i + 1);
    }
    i = semi;
  }
  return out;
}

std::string html_strip(const std::string& s) {
  std::string out;
  bool tag = false;
  for (char c : s) {
    if (c == '<') tag = true;
    else if (c == '>') tag = false;
    else if (!tag) out += c;
  }
  return trim(xml_unescape(out));
}

time_t parse_server_time(const std::string& s) {
  int Y, M, D, h, m, sec = 0;
  if (std::sscanf(s.c_str(), "%d-%d-%d %d:%d:%d", &Y, &M, &D, &h, &m, &sec) < 5) return 0;
  if (Y < 1900 || Y > 9999 || M < 1 || M > 12) return 0;
  std::tm tm{};
  tm.tm_year = Y - 1900;
  tm.tm_mon = M - 1;
  tm.tm_mday = D;
  tm.tm_hour = h;
  tm.tm_min = m;
  tm.tm_sec = sec;
  return timegm(&tm);
}

std::string clock_text(time_t t, bool h24) {
  std::tm tm{};
  localtime_r(&t, &tm);
  char buf[16];
  if (h24) std::snprintf(buf, sizeof(buf), "%02d:%02d", tm.tm_hour, tm.tm_min);
  else std::snprintf(buf, sizeof(buf), "%d:%02d %s", tm.tm_hour % 12 == 0 ? 12 : tm.tm_hour % 12, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
  return buf;
}

std::string day_text(time_t t, time_t now) {
  std::tm a{}, b{};
  localtime_r(&t, &a);
  localtime_r(&now, &b);
  std::tm a0 = a, b0 = b;
  a0.tm_hour = a0.tm_min = a0.tm_sec = 0;
  b0.tm_hour = b0.tm_min = b0.tm_sec = 0;
  a0.tm_isdst = b0.tm_isdst = -1;
  const long days = std::lround(std::difftime(std::mktime(&b0), std::mktime(&a0)) / 86400.0);
  if (days == 0) return "Today";
  if (days == 1) return "Yesterday";
  if (days == -1) return "Tomorrow";
  static const char* wd[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static const char* mo[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%s %d %s", wd[a.tm_wday], a.tm_mday, mo[a.tm_mon]);
  return buf;
}

std::string duration_text(int seconds) {
  if (seconds <= 0) return {};
  const int mins = seconds / 60 + (seconds % 60 >= 30 ? 1 : 0);
  if (mins < 60) return std::to_string(mins) + "m";
  return std::to_string(mins / 60) + "h " + std::to_string(mins % 60) + "m";
}

std::string format_time(double seconds) {
  if (!(seconds >= 0) || !std::isfinite(seconds)) seconds = 0;
  const long t = static_cast<long>(seconds);
  char buf[32];
  if (t >= 3600) std::snprintf(buf, sizeof(buf), "%ld:%02ld:%02ld", t / 3600, (t / 60) % 60, t % 60);
  else std::snprintf(buf, sizeof(buf), "%ld:%02ld", t / 60, t % 60);
  return buf;
}

std::string info_line(const Entry& e) {
  std::vector<std::string> parts;
  if (e.year > 0) parts.push_back(std::to_string(e.year));
  if (e.rating > 0) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "\xE2\x98\x85 %.1f", e.rating);
    parts.push_back(buf);
  }
  if (e.duration_s > 0) parts.push_back(duration_text(e.duration_s));
  if (!e.genre.empty()) {
    std::string g = e.genre;
    const size_t c = g.find_first_of(",/");
    if (c != std::string::npos) g = trim(g.substr(0, c));
    parts.push_back(g);
  }
  std::string out;
  for (const auto& p : parts) {
    if (!out.empty()) out += " \xC2\xB7 ";
    out += p;
  }
  return out;
}

std::string episode_label(const Entry& e) {
  std::string se;
  if (e.season >= 0) se += "S" + std::to_string(e.season);
  if (e.episode >= 0) se += (se.empty() ? "E" : " E") + std::to_string(e.episode);
  if (se.empty()) return e.name;
  return e.name.empty() ? se : se + " \xC2\xB7 " + e.name;
}

std::string fnv_hex(const std::string& s) {
  uint64_t h = 1469598103934665603ull;
  for (char c : s) h = (h ^ static_cast<uint8_t>(c)) * 1099511628211ull;
  char buf[20];
  std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
  return buf;
}

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::string fold(const std::string& text) {
  // U+00C0..U+00FF without their accents; a dot stands for "keep".
  static const char kLatin[] = "aaaaaaaceeeeiiiidnooooo.ouuuuypsaaaaaaaceeeeiiiidnooooo.ouuuuypy";
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    const auto c = static_cast<unsigned char>(text[i]);
    const auto d = i + 1 < text.size() ? static_cast<unsigned char>(text[i + 1]) : 0;
    if (c < 0xC2 || c > 0xDF || (d & 0xC0) != 0x80) {  // not a pair of bytes
      out += static_cast<char>(std::tolower(c));
      continue;
    }
    ++i;
    const unsigned u = (c & 0x1Fu) << 6 | (d & 0x3Fu);
    if (u >= 0xC0 && u <= 0xFF && kLatin[u - 0xC0] != '.') {
      out += kLatin[u - 0xC0];
    } else if (u == 0x622 || u == 0x623 || u == 0x625 || u == 0x671) {
      out += "\xD8\xA7";  // ا
    } else if (u == 0x629) {
      out += "\xD9\x87";  // ه
    } else if (u == 0x649) {
      out += "\xD9\x8A";  // ي
    } else if (u == 0x640 || (u >= 0x64B && u <= 0x652) || u == 0x670) {
      // stretching and vowel marks
    } else {
      out += static_cast<char>(c);
      out += static_cast<char>(d);
    }
  }
  return out;
}

std::vector<int> search_titles(const std::vector<std::string>& folded, const std::string& query) {
  const std::string q = fold(query);
  std::vector<std::string> words;
  for (size_t at = 0; at < q.size();) {
    const size_t end = std::min(q.find(' ', at), q.size());
    if (end > at) words.push_back(q.substr(at, end - at));
    at = end + 1;
  }
  std::vector<int> starts, others;
  for (size_t i = 0; i < folded.size(); ++i) {
    const std::string& t = folded[i];
    if (!std::all_of(words.begin(), words.end(), [&t](const std::string& w) { return t.find(w) != std::string::npos; })) continue;
    (!words.empty() && t.rfind(words.front(), 0) == 0 ? starts : others).push_back(static_cast<int>(i));
  }
  starts.insert(starts.end(), others.begin(), others.end());
  return starts;
}

bool looks_adult(const std::string& name) {
  const std::string n = lower(name);
  return n.find("adult") != std::string::npos || n.find("xxx") != std::string::npos || n.find("18+") != std::string::npos ||
         n.find("porn") != std::string::npos;
}

}  // namespace smartzeros::iptv
