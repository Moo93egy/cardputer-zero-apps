#include "iptv/source.h"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <regex>
#include <set>

#include "core/log.h"
#include "net/url.h"

namespace smartzeros::iptv {
namespace {

constexpr size_t kBigList = 48u * 1024 * 1024;
constexpr time_t kEpgKeep = 5 * 60;  // seconds a channel's guide is reused

std::string path_part(const std::string& s) {
  // User names and passwords go into URL paths: encode what would break the path.
  std::string out;
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '@' || c == '!' || c == '$' || c == '*' ||
        c == '+' || c == ',' || c == ';' || c == '=' || c == ':') {
      out += static_cast<char>(c);
    } else {
      char buf[4];
      std::snprintf(buf, sizeof(buf), "%%%02X", c);
      out += buf;
    }
  }
  return out;
}

std::string key_of(Kind k, const std::string& cat) { return std::string(kind_name(k)) + "/" + cat; }

const char* list_action(Kind k) {
  switch (k) {
    case Kind::Live: return "get_live_streams";
    case Kind::Movie: return "get_vod_streams";
    default: return "get_series";
  }
}

const char* category_action(Kind k) {
  switch (k) {
    case Kind::Live: return "get_live_categories";
    case Kind::Movie: return "get_vod_categories";
    default: return "get_series_categories";
  }
}

std::string replace_all(std::string s, const std::string& from, const std::string& to) {
  if (from.empty()) return s;
  size_t p = 0;
  while ((p = s.find(from, p)) != std::string::npos) {
    s.replace(p, from.size(), to);
    p += to.size();
  }
  return s;
}

// Streams a gzip or plain body into the XMLTV parser.
class GuideSink {
 public:
  explicit GuideSink(XmltvParser& p) : parser_(p) {}
  ~GuideSink() {
    if (inflating_) inflateEnd(&z_);
  }
  bool feed(const char* data, size_t n) {
    if (first_) {
      first_ = false;
      if (n >= 2 && static_cast<unsigned char>(data[0]) == 0x1f && static_cast<unsigned char>(data[1]) == 0x8b) {
        std::memset(&z_, 0, sizeof(z_));
        if (inflateInit2(&z_, 16 + MAX_WBITS) != Z_OK) return false;
        inflating_ = true;
      }
    }
    if (!inflating_) {
      parser_.feed(data, n);
      return true;
    }
    z_.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data));
    z_.avail_in = static_cast<uInt>(n);
    char out[32768];
    while (z_.avail_in > 0) {
      z_.next_out = reinterpret_cast<Bytef*>(out);
      z_.avail_out = sizeof(out);
      const int rc = inflate(&z_, Z_NO_FLUSH);
      if (rc != Z_OK && rc != Z_STREAM_END && rc != Z_BUF_ERROR) return false;
      parser_.feed(out, sizeof(out) - z_.avail_out);
      if (rc == Z_STREAM_END) {
        // Concatenated gzip members are rare in guides; stop at the first end.
        return true;
      }
      if (rc == Z_BUF_ERROR) break;
    }
    return true;
  }

 private:
  XmltvParser& parser_;
  z_stream z_{};
  bool first_ = true;
  bool inflating_ = false;
};

}  // namespace

Source::Source(net::Http& http, store::Profile profile) : http_(http), profile_(std::move(profile)) {}

std::string Source::base() const {
  std::string b = net::normalize_base(profile_.server);
  if (b.find("://") == std::string::npos) b = "http://" + b;
  for (const char* tail : {"/player_api.php", "/get.php", "/panel_api.php"}) {
    const size_t p = b.find(tail);
    if (p != std::string::npos) b = b.substr(0, p);
  }
  while (!b.empty() && b.back() == '/') b.pop_back();
  return b;
}

std::string Source::api(const std::string& action, const std::string& extra) const {
  std::string url = base() + "/player_api.php?username=" + net::url_encode(profile_.username) +
                    "&password=" + net::url_encode(profile_.password);
  if (!action.empty()) url += "&action=" + action;
  return url + extra;
}

Result<std::string> Source::get(const std::string& url, size_t max_body, long timeout_ms) const {
  net::HttpRequest req;
  req.url = url;
  req.max_body = max_body;
  req.timeout_ms = timeout_ms;
  req.connect_timeout_ms = 8000;
  req.user_agent = profile_.user_agent;
  net::HttpResponse r = http_.send(req);
  if (r.status == 0) return Result<std::string>::fail(ErrorKind::Network, r.error.empty() ? "no answer" : r.error);
  if (r.status == 401 || r.status == 403) return Result<std::string>::fail(ErrorKind::Unauthorized, "The server refused the login", r.status);
  if (r.status == 404) return Result<std::string>::fail(ErrorKind::NotFound, "Not found on the server", r.status);
  if (r.status >= 400) return Result<std::string>::fail(ErrorKind::Http, "Server error " + std::to_string(r.status), r.status);
  return Result<std::string>::of(std::move(r.body));
}

Result<Account> Source::login() {
  if (is_xtream()) {
    if (profile_.server.empty() || profile_.username.empty()) return Result<Account>::fail(ErrorKind::Invalid, "Enter the server, user name and password");
    auto body = get(api(""), 1024 * 1024, 15000);
    if (!body.ok()) return Result<Account>::fail(body.error.kind, body.error.message, body.error.status);
    auto acc = parse_xtream_account(body.value);
    if (acc.ok() || acc.error.kind == ErrorKind::Expired) {
      std::lock_guard<std::mutex> lock(mutex_);
      account_ = acc.value;
      logged_in_ = acc.ok();
    }
    return acc;
  }
  if (profile_.m3u_url.empty()) return Result<Account>::fail(ErrorKind::Invalid, "Enter the playlist address");
  std::string url = profile_.m3u_url;
  if (url.find("://") == std::string::npos) url = "http://" + url;
  net::HttpRequest req;
  req.url = url;
  req.max_body = 96u * 1024 * 1024;
  req.timeout_ms = 180000;
  req.low_speed_s = 30;
  req.connect_timeout_ms = 8000;
  req.user_agent = profile_.user_agent;
  net::HttpResponse r = http_.send(req);
  if (r.status == 0) return Result<Account>::fail(ErrorKind::Network, r.error.empty() ? "no answer" : r.error);
  if (r.status >= 400) return Result<Account>::fail(r.status == 401 || r.status == 403 ? ErrorKind::Unauthorized : ErrorKind::Http,
                                                    "The playlist address answered " + std::to_string(r.status), r.status);
  auto pl = parse_m3u(r.body);
  r.body.clear();
  r.body.shrink_to_fit();
  if (!pl.ok()) return Result<Account>::fail(pl.error.kind, pl.error.message);
  Account a;
  a.status = "Playlist";
  a.live_count = static_cast<int>(pl.value.live.size());
  a.movie_count = static_cast<int>(pl.value.movies.size());
  {
    std::lock_guard<std::mutex> lock(mutex_);
    playlist_ = std::move(pl.value);
    build_m3u_series();
    a.series_count = static_cast<int>(m3u_series_.size());
    account_ = a;
    logged_in_ = true;
    categories_.clear();
    lists_.clear();
  }
  log::info("playlist: %d channels, %d films, %d shows", a.live_count, a.movie_count, a.series_count);
  return Result<Account>::of(a);
}

void Source::build_m3u_series() {
  // "Show Name S01 E02", "Show.Name.S01E02.Title": group the episodes into shows.
  static const std::regex re(R"(^(.*?)[\s._\-]*[Ss](\d{1,2})[\s._\-]*[Ee](\d{1,4})\b\s*(.*)$)");
  m3u_series_.clear();
  m3u_series_episodes_.clear();
  m3u_series_groups_.clear();
  std::map<std::string, std::string> group_ids;
  std::map<std::string, int> group_count;
  for (auto& ep : playlist_.series_episodes) {
    std::smatch m;
    std::string show = ep.name;
    int season = 1, number = -1;
    std::string title;
    if (std::regex_match(ep.name, m, re)) {
      show = m[1].str();
      season = std::atoi(m[2].str().c_str());
      number = std::atoi(m[3].str().c_str());
      title = m[4].str();
    }
    while (!show.empty() && (show.back() == ' ' || show.back() == '-' || show.back() == '.')) show.pop_back();
    if (show.empty()) show = ep.name;
    const std::string sid = fnv_hex("series:" + show);
    if (!m3u_series_episodes_.count(sid)) {
      Entry s;
      s.kind = Kind::Series;
      s.id = sid;
      s.name = show;
      s.image = ep.image;
      const std::string group = ep.category_id;  // the group name, see parse_m3u
      auto g = group_ids.find(group);
      if (g == group_ids.end()) {
        const std::string id = "s" + std::to_string(group_ids.size() + 1);
        group_ids[group] = id;
        m3u_series_groups_.push_back({id, group, 0});
        g = group_ids.find(group);
      }
      s.category_id = g->second;
      ++group_count[s.category_id];
      m3u_series_.push_back(std::move(s));
    }
    Entry e = ep;
    e.series_id = sid;
    e.series_name = show;
    e.season = season;
    e.episode = number;
    e.name = title.empty() ? ep.name : title;
    m3u_series_episodes_[sid].push_back(std::move(e));
  }
  for (auto& g : m3u_series_groups_) g.count = group_count[g.id];
  playlist_.series_episodes.clear();
  playlist_.series_episodes.shrink_to_fit();
}

Account Source::account() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return account_;
}

Result<std::vector<Category>> Source::categories(Kind kind) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = categories_.find(kind);
    if (it != categories_.end()) return Result<std::vector<Category>>::of(it->second);
    if (!is_xtream()) {
      std::vector<Category> list = kind == Kind::Live    ? playlist_.live_groups
                                   : kind == Kind::Movie ? playlist_.movie_groups
                                                         : m3u_series_groups_;
      categories_[kind] = list;
      return Result<std::vector<Category>>::of(list);
    }
  }
  auto r = download_categories(kind);
  if (r.ok()) {
    std::lock_guard<std::mutex> lock(mutex_);
    categories_[kind] = r.value;
  }
  return r;
}

Result<std::vector<Category>> Source::download_categories(Kind kind) const {
  auto body = get(api(category_action(kind)), 4 * 1024 * 1024);
  if (!body.ok()) return Result<std::vector<Category>>::fail(body.error.kind, body.error.message, body.error.status);
  return parse_xtream_categories(body.value);
}

Result<bool> Source::refresh(Kind kind, const std::string& category_id) {
  if (!is_xtream()) {
    auto r = login();  // replaces the playlist only when the new one could be read
    if (!r.ok()) return Result<bool>::fail(r.error.kind, r.error.message, r.error.status);
    std::lock_guard<std::mutex> lock(mutex_);
    for (Kind k : {Kind::Live, Kind::Movie, Kind::Series}) ++revisions_[k];
    return Result<bool>::of(true);
  }
  auto cats = download_categories(kind);
  if (!cats.ok()) return Result<bool>::fail(cats.error.kind, cats.error.message, cats.error.status);
  Result<std::vector<Entry>> list;
  if (!category_id.empty()) {
    list = download_entries(kind, category_id);
    if (!list.ok()) return Result<bool>::fail(list.error.kind, list.error.message, list.error.status);
  }
  std::lock_guard<std::mutex> lock(mutex_);
  const std::string prefix = key_of(kind, "");
  for (auto it = lists_.begin(); it != lists_.end();) {
    if (it->first.rfind(prefix, 0) == 0) it = lists_.erase(it);
    else ++it;
  }
  categories_[kind] = std::move(cats.value);
  if (!category_id.empty()) lists_[key_of(kind, category_id)] = std::move(list.value);
  ++revisions_[kind];
  return Result<bool>::of(true);
}

int Source::revision(Kind kind) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = revisions_.find(kind);
  return it == revisions_.end() ? 0 : it->second;
}

Result<std::vector<Entry>> Source::m3u_entries(Kind kind, const std::string& category_id) {
  // Called with the lock held.
  const std::vector<Entry>& src = kind == Kind::Live ? playlist_.live : kind == Kind::Movie ? playlist_.movies : m3u_series_;
  if (category_id == kAllCategory) return Result<std::vector<Entry>>::of(src);
  std::vector<Entry> out;
  for (const auto& e : src) if (e.category_id == category_id) out.push_back(e);
  return Result<std::vector<Entry>>::of(std::move(out));
}

Result<std::vector<Entry>> Source::entries(Kind kind, const std::string& category_id) {
  const std::string key = key_of(kind, category_id);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = lists_.find(key);
    if (it != lists_.end()) return Result<std::vector<Entry>>::of(it->second);
    if (!is_xtream()) return m3u_entries(kind, category_id);
    // A category out of the full list when that is loaded already.
    auto all = lists_.find(key_of(kind, kAllCategory));
    if (all != lists_.end() && category_id != kAllCategory) {
      std::vector<Entry> out;
      for (const auto& e : all->second) if (e.category_id == category_id) out.push_back(e);
      lists_[key] = out;
      return Result<std::vector<Entry>>::of(std::move(out));
    }
  }
  auto r = download_entries(kind, category_id);
  if (!r.ok()) return r;
  std::lock_guard<std::mutex> lock(mutex_);
  // Keep at most a few category lists besides the full one (RAM).
  if (lists_.size() > 24) {
    for (auto it = lists_.begin(); it != lists_.end();) {
      if (it->first.find("/*") == std::string::npos) it = lists_.erase(it);
      else ++it;
    }
  }
  lists_[key] = r.value;
  return r;
}

Result<std::vector<Entry>> Source::download_entries(Kind kind, const std::string& category_id) const {
  const bool everything = category_id == kAllCategory;
  std::string extra;
  if (!everything) extra = "&category_id=" + net::url_encode(category_id);
  auto body = get(api(list_action(kind), extra), everything ? kBigList : 16u * 1024 * 1024, everything ? 90000 : 30000);
  if (!body.ok()) return Result<std::vector<Entry>>::fail(body.error.kind, body.error.message, body.error.status);
  auto r = parse_xtream_streams(body.value, kind);
  body.value.clear();
  body.value.shrink_to_fit();
  if (!r.ok()) return r;
  if (kind == Kind::Live) {
    std::stable_sort(r.value.begin(), r.value.end(), [](const Entry& a, const Entry& b) {
      if ((a.num > 0) != (b.num > 0)) return a.num > 0;
      return a.num < b.num;
    });
  }
  return r;
}

Result<Entry> Source::movie_info(const Entry& movie) {
  if (!is_xtream()) return Result<Entry>::of(movie);
  auto body = get(api("get_vod_info", "&vod_id=" + net::url_encode(movie.id)), 2 * 1024 * 1024);
  if (!body.ok()) return Result<Entry>::of(movie);  // the list already has the essentials
  auto r = parse_xtream_vod_info(body.value, movie);
  return r.ok() ? r : Result<Entry>::of(movie);
}

Result<SeriesInfo> Source::series_info(const Entry& show) {
  if (!is_xtream()) {
    std::lock_guard<std::mutex> lock(mutex_);
    SeriesInfo si;
    si.show = show;
    auto it = m3u_series_episodes_.find(show.id);
    if (it == m3u_series_episodes_.end()) return Result<SeriesInfo>::fail(ErrorKind::NotFound, "No episodes found");
    std::map<int, std::vector<Entry>> by;
    for (const auto& e : it->second) by[e.season].push_back(e);
    for (auto& [n, list] : by) {
      std::stable_sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) { return a.episode < b.episode; });
      si.seasons.push_back({n, "Season " + std::to_string(n), std::move(list)});
    }
    return Result<SeriesInfo>::of(std::move(si));
  }
  auto body = get(api("get_series_info", "&series_id=" + net::url_encode(show.id)), 8 * 1024 * 1024);
  if (!body.ok()) return Result<SeriesInfo>::fail(body.error.kind, body.error.message, body.error.status);
  return parse_xtream_series_info(body.value, show);
}

void Source::shift(std::vector<Programme>& list) const {
  if (epg_offset_s_ == 0) return;
  for (auto& p : list) {
    p.start += epg_offset_s_;
    p.end += epg_offset_s_;
  }
}

Result<std::vector<Programme>> Source::epg(const Entry& channel, int limit) {
  const time_t now = std::time(nullptr);
  if (!is_xtream()) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Programme> out;
    std::string id = channel.epg_id;
    if (!guide_.count(id)) {
      auto n = guide_by_name_.find(lower(channel.name));
      if (n != guide_by_name_.end()) id = n->second;
    }
    auto it = guide_.find(id);
    if (it != guide_.end()) {
      std::vector<Programme> all = it->second;
      shift(all);
      for (const auto& p : all) {
        if (p.end <= now) continue;
        out.push_back(p);
        if (static_cast<int>(out.size()) >= limit) break;
      }
    }
    return Result<std::vector<Programme>>::of(std::move(out));
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = epg_.find(channel.id);
    if (it != epg_.end() && now - it->second.fetched < kEpgKeep) {
      std::vector<Programme> out;
      for (const auto& p : it->second.list) if (p.end > now) out.push_back(p);
      if (!out.empty() || now - it->second.fetched < 60) return Result<std::vector<Programme>>::of(std::move(out));
    }
  }
  auto body = get(api("get_short_epg", "&stream_id=" + net::url_encode(channel.id) + "&limit=" + std::to_string(limit)), 1024 * 1024, 10000);
  if (!body.ok()) return Result<std::vector<Programme>>::fail(body.error.kind, body.error.message, body.error.status);
  auto r = parse_xtream_epg(body.value);
  if (!r.ok()) return r;
  shift(r.value);
  std::vector<Programme> out;
  for (const auto& p : r.value) if (p.end > now) out.push_back(p);
  std::lock_guard<std::mutex> lock(mutex_);
  if (epg_.size() > 400) epg_.clear();
  epg_[channel.id] = {out, now};
  return Result<std::vector<Programme>>::of(std::move(out));
}

bool Source::cached_epg(const Entry& channel, std::vector<Programme>& out) const {
  const time_t now = std::time(nullptr);
  std::lock_guard<std::mutex> lock(mutex_);
  out.clear();
  if (is_xtream()) {
    auto it = epg_.find(channel.id);
    if (it == epg_.end()) return false;
    for (const auto& p : it->second.list) if (p.end > now) out.push_back(p);
    return true;
  }
  std::string id = channel.epg_id;
  if (!guide_.count(id)) {
    auto n = guide_by_name_.find(lower(channel.name));
    if (n != guide_by_name_.end()) id = n->second;
  }
  auto it = guide_.find(id);
  if (it == guide_.end()) return guide_loaded_;
  for (auto p : it->second) {
    p.start += epg_offset_s_;
    p.end += epg_offset_s_;
    if (p.end <= now) continue;
    out.push_back(p);
    if (out.size() >= 4) break;
  }
  return true;
}

Result<std::vector<Programme>> Source::archive(const Entry& channel) {
  const time_t now = std::time(nullptr);
  if (!is_xtream()) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string id = channel.epg_id;
    if (!guide_.count(id)) {
      auto n = guide_by_name_.find(lower(channel.name));
      if (n != guide_by_name_.end()) id = n->second;
    }
    std::vector<Programme> out;
    auto it = guide_.find(id);
    if (it != guide_.end()) {
      const time_t oldest = now - static_cast<time_t>(std::max(1, channel.archive_days)) * 86400;
      for (auto p : it->second) {
        p.start += epg_offset_s_;
        p.end += epg_offset_s_;
        if (p.start < oldest || p.start > now + 3 * 3600) continue;
        p.has_archive = channel.archive && p.end <= now;
        out.push_back(p);
      }
    }
    return Result<std::vector<Programme>>::of(std::move(out));
  }
  auto body = get(api("get_simple_data_table", "&stream_id=" + net::url_encode(channel.id)), 8 * 1024 * 1024, 20000);
  if (!body.ok()) return Result<std::vector<Programme>>::fail(body.error.kind, body.error.message, body.error.status);
  auto r = parse_xtream_epg(body.value);
  if (!r.ok()) return r;
  shift(r.value);
  // Past (with archive) and the next few hours; the table can hold weeks.
  std::vector<Programme> out;
  const time_t oldest = now - static_cast<time_t>(channel.archive_days > 0 ? channel.archive_days : 7) * 86400;
  for (auto& p : r.value) {
    if (p.start < oldest || p.start > now + 6 * 3600) continue;
    out.push_back(std::move(p));
  }
  return Result<std::vector<Programme>>::of(std::move(out));
}

Result<int> Source::load_xmltv() {
  if (is_xtream()) return Result<int>::of(0);
  std::string url;
  std::set<std::string> ids, names;
  int days = 1;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    url = profile_.epg_url.empty() ? playlist_.epg_url : profile_.epg_url;
    for (const auto& c : playlist_.live) {
      if (!c.epg_id.empty()) ids.insert(c.epg_id);
      names.insert(lower(c.name));
      if (c.archive) days = std::max(days, std::min(c.archive_days, 7));
    }
  }
  if (url.empty()) {
    std::lock_guard<std::mutex> lock(mutex_);
    guide_loaded_ = true;
    return Result<int>::fail(ErrorKind::NotFound, "no guide address");
  }
  if (url.find("://") == std::string::npos) url = "http://" + url;
  const time_t now = std::time(nullptr);
  XmltvParser* pp = nullptr;
  XmltvParser parser(
      [&ids, &names, &pp](const std::string& ch) {
        if (ids.count(ch)) return true;
        auto n = pp->names().find(ch);
        return n != pp->names().end() && names.count(lower(n->second)) > 0;
      },
      now - days * 86400 - 3600, now + 26 * 3600);
  pp = &parser;
  GuideSink sink(parser);
  net::HttpRequest req;
  req.url = url;
  req.max_body = 1024u * 1024 * 1024;  // streamed, not kept
  req.timeout_ms = 300000;
  req.low_speed_s = 30;
  req.user_agent = profile_.user_agent;
  req.on_chunk = [&sink](const char* d, size_t n) { return sink.feed(d, n); };
  net::HttpResponse r = http_.send(req);
  parser.finish();
  if (r.status == 0 || r.status >= 400) {
    std::lock_guard<std::mutex> lock(mutex_);
    guide_loaded_ = true;
    return Result<int>::fail(ErrorKind::Network, r.error.empty() ? "guide answered " + std::to_string(r.status) : r.error);
  }
  auto& result = parser.result();
  for (auto& [id, list] : result) {
    std::sort(list.begin(), list.end(), [](const Programme& a, const Programme& b) { return a.start < b.start; });
  }
  std::lock_guard<std::mutex> lock(mutex_);
  guide_ = std::move(result);
  guide_by_name_.clear();
  for (const auto& [id, name] : parser.names()) {
    if (guide_.count(id)) guide_by_name_[lower(name)] = id;
  }
  guide_loaded_ = true;
  log::info("guide: %zu programmes for %zu channels", parser.count(), guide_.size());
  return Result<int>::of(static_cast<int>(parser.count()));
}

bool Source::has_guide() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return is_xtream() || !guide_.empty();
}

std::string Source::stream_url(const Entry& e, store::LiveFormat format) const {
  if (!e.url.empty()) return e.url;
  const std::string u = path_part(profile_.username), p = path_part(profile_.password);
  switch (e.kind) {
    case Kind::Live:
      return base() + "/live/" + u + "/" + p + "/" + e.id + (format == store::LiveFormat::Hls ? ".m3u8" : ".ts");
    case Kind::Movie: return base() + "/movie/" + u + "/" + p + "/" + e.id + "." + (e.ext.empty() ? "mp4" : e.ext);
    case Kind::Episode: return base() + "/series/" + u + "/" + p + "/" + e.id + "." + (e.ext.empty() ? "mp4" : e.ext);
    case Kind::Series: break;
  }
  return {};
}

std::string Source::catchup_url(const Entry& ch, const Programme& prog) const {
  const time_t start = prog.start - epg_offset_s_;
  const time_t end = prog.end - epg_offset_s_;
  const long minutes = std::max<long>(1, static_cast<long>((end - start + 59) / 60));
  if (is_xtream() && ch.url.empty()) {
    // /timeshift/user/pass/<minutes>/<YYYY-MM-DD:HH-MM>/<id>.ts, the start in the server's time.
    std::string when;
    if (prog.server_start.size() >= 16) {
      when = prog.server_start.substr(0, 10) + ":" + prog.server_start.substr(11, 2) + "-" + prog.server_start.substr(14, 2);
    } else {
      std::tm tm{};
      localtime_r(&start, &tm);
      char buf[32];
      std::strftime(buf, sizeof(buf), "%Y-%m-%d:%H-%M", &tm);
      when = buf;
    }
    return base() + "/timeshift/" + path_part(profile_.username) + "/" + path_part(profile_.password) + "/" +
           std::to_string(minutes) + "/" + when + "/" + ch.id + ".ts";
  }
  const time_t now = std::time(nullptr);
  auto fill = [&](std::string s) {
    std::tm tm{};
    gmtime_r(&start, &tm);
    char b[16];
    auto f2 = [&b](int v) {
      std::snprintf(b, sizeof(b), "%02d", v);
      return std::string(b);
    };
    const std::string st = std::to_string(static_cast<long long>(start));
    const std::string en = std::to_string(static_cast<long long>(end));
    const std::string nw = std::to_string(static_cast<long long>(now));
    const std::string dur = std::to_string(static_cast<long long>(end - start));
    for (const char* k : {"${start}", "{utc}", "{start}", "${timestamp}"}) s = replace_all(s, k, st);
    for (const char* k : {"${end}", "{utcend}", "{end}"}) s = replace_all(s, k, en);
    for (const char* k : {"${now}", "{lutc}", "{now}"}) s = replace_all(s, k, nw);
    for (const char* k : {"${duration}", "{duration}"}) s = replace_all(s, k, dur);
    s = replace_all(s, "${offset}", std::to_string(static_cast<long long>(now - start)));
    s = replace_all(s, "{offset}", std::to_string(static_cast<long long>(now - start)));
    s = replace_all(s, "{Y}", std::to_string(tm.tm_year + 1900));
    s = replace_all(s, "{m}", f2(tm.tm_mon + 1));
    s = replace_all(s, "{d}", f2(tm.tm_mday));
    s = replace_all(s, "{H}", f2(tm.tm_hour));
    s = replace_all(s, "{M}", f2(tm.tm_min));
    s = replace_all(s, "{S}", f2(tm.tm_sec));
    return s;
  };
  const std::string& type = ch.catchup;
  if (type == "append") return ch.url + fill(ch.catchup_source);
  if ((type == "default" || type.empty()) && !ch.catchup_source.empty()) {
    const std::string src = fill(ch.catchup_source);
    return src.find("://") != std::string::npos ? src : ch.url + src;
  }
  if (type == "flussonic" || type == "flussonic-hls" || type == "fs" || type == "flussonic-ts") {
    const size_t slash = ch.url.rfind('/');
    if (slash != std::string::npos) {
      const std::string head = ch.url.substr(0, slash + 1);
      const std::string last = ch.url.substr(slash + 1);
      const std::string st = std::to_string(static_cast<long long>(start)), dur = std::to_string(static_cast<long long>(end - start));
      if (last.find(".m3u8") != std::string::npos) return head + "index-" + st + "-" + dur + ".m3u8";
      return head + "timeshift_abs/" + st;
    }
  }
  // shift / timeshift / unknown: the common ?utc=&lutc= form.
  return ch.url + (ch.url.find('?') == std::string::npos ? "?" : "&") + "utc=" + std::to_string(static_cast<long long>(start)) +
         "&lutc=" + std::to_string(static_cast<long long>(now));
}

std::vector<std::string> Source::http_headers() const {
  std::vector<std::string> h;
  if (!profile_.user_agent.empty()) h.push_back("User-Agent: " + profile_.user_agent);
  return h;
}

}  // namespace smartzeros::iptv
