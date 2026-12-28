#pragma once

#include <cstdint>
#include <ctime>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace smartzeros::iptv {

enum class ErrorKind { None, Network, Unauthorized, NotFound, Http, Parse, Invalid, Expired };

struct Error {
  ErrorKind kind = ErrorKind::None;
  std::string message;
  long status = 0;
};

// Either a value or an error. Never throws.
template <typename T>
struct Result {
  T value{};
  Error error;
  bool ok() const { return error.kind == ErrorKind::None; }
  static Result fail(ErrorKind k, std::string msg, long status = 0) {
    Result r;
    r.error = Error{k, std::move(msg), status};
    return r;
  }
  static Result of(T v) {
    Result r;
    r.value = std::move(v);
    return r;
  }
};

// What a list holds. Episode only appears inside a series.
enum class Kind { Live = 0, Movie = 1, Series = 2, Episode = 3 };
const char* kind_name(Kind k);  // "live", "movie", "series", "episode"
bool kind_from_name(const std::string& s, Kind& out);

struct Category {
  std::string id;
  std::string name;
  int count = -1;  // -1: unknown
};

// Providers send any number they like. A longer archive than this is a mistake on their side.
constexpr int kMaxArchiveDays = 3650;

// A channel, a film, a show or an episode. One shape for all of them, so lists, favorites, the
// history and the player all take the same thing.
struct Entry {
  Kind kind = Kind::Live;
  std::string id;           // stream_id, series_id or episode id (M3U: a hash of the URL)
  std::string name;
  std::string image;        // logo, poster or still (absolute URL)
  std::string category_id;
  std::string url;          // direct stream URL (M3U entries); Xtream URLs are built from the id
  std::string ext;          // container_extension ("mkv", "mp4", "ts")
  int num = 0;              // channel number
  // Live
  std::string epg_id;       // epg_channel_id / tvg-id
  bool archive = false;     // catch-up available
  int archive_days = 0;     // 0..kMaxArchiveDays
  std::string catchup;         // M3U catchup type: default, append, shift, flussonic
  std::string catchup_source;  // M3U catchup-source template
  // Films and shows
  double rating = 0;        // 0..10
  int year = 0;
  std::string plot;
  std::string genre;
  std::string cast;
  std::string director;
  int duration_s = 0;
  std::string added;        // unix time as text (Xtream "added"), newest first in "Recently added"
  // Episodes
  std::string series_id;
  std::string series_name;
  int season = -1;
  int episode = -1;

  bool is_video_on_demand() const { return kind == Kind::Movie || kind == Kind::Episode; }
  // A key that is the same for the same item across reloads ("live:123").
  std::string key() const { return std::string(kind_name(kind)) + ":" + id; }
};

struct Season {
  int number = 0;
  std::string name;
  std::vector<Entry> episodes;
};

struct SeriesInfo {
  Entry show;  // with plot, cast, ... filled in
  std::vector<Season> seasons;
};

// One programme in the guide.
struct Programme {
  std::string title;
  std::string description;
  time_t start = 0;
  time_t end = 0;
  bool has_archive = false;
  std::string server_start;  // Xtream: "2026-12-12 20:00:00" in the server's time (catch-up URLs)
  bool live_at(time_t now) const { return start <= now && now < end; }
};

struct Account {
  std::string status;        // "Active", "Expired", "Banned", "Disabled" (Xtream); "Playlist" (M3U)
  time_t expires = 0;        // 0: never / unknown
  int max_connections = 0;
  int active_connections = 0;
  bool trial = false;
  std::string server_url;    // where streams come from (Xtream server_info)
  std::string timezone;
  std::string message;
  int live_count = 0, movie_count = 0, series_count = 0;  // M3U: known after loading
};

// ---- Parsers. They never throw; a bad body gives an ErrorKind::Parse result. ----

// Xtream Codes player_api.php answers.
Result<Account> parse_xtream_account(const std::string& body);
Result<std::vector<Category>> parse_xtream_categories(const std::string& body);
// `base` makes relative artwork absolute.
Result<std::vector<Entry>> parse_xtream_streams(const std::string& body, Kind kind);
Result<Entry> parse_xtream_vod_info(const std::string& body, const Entry& base);
Result<SeriesInfo> parse_xtream_series_info(const std::string& body, const Entry& show);
// get_short_epg and get_simple_data_table (titles are base64 there).
Result<std::vector<Programme>> parse_xtream_epg(const std::string& body);

// An M3U / M3U8 playlist (#EXTM3U with #EXTINF lines). Films and episodes from Xtream panels are
// told apart by their URL (/movie/, /series/); everything else is a channel.
struct Playlist {
  std::vector<Entry> live, movies, series_episodes;
  std::vector<Category> live_groups, movie_groups;
  std::string epg_url;  // url-tvg / x-tvg-url from the header
};
Result<Playlist> parse_m3u(const std::string& body);

// XMLTV guide, fed in chunks as it downloads (the files run to tens of MB; only what is needed is
// kept). Keeps programmes for the wanted channels between `from` and `to`.
class XmltvParser {
 public:
  XmltvParser(std::function<bool(const std::string& channel)> wanted, time_t from, time_t to);
  void feed(const char* data, size_t n);
  void finish();
  std::map<std::string, std::vector<Programme>>& result() { return out_; }
  // Display names of <channel id="..."> (matched against channel names when tvg-id is missing).
  std::map<std::string, std::string>& names() { return names_; }
  size_t count() const { return count_; }

 private:
  void parse_element(const std::string& el);
  std::function<bool(const std::string&)> wanted_;
  time_t from_, to_;
  std::string buf_;
  std::map<std::string, std::vector<Programme>> out_;
  std::map<std::string, std::string> names_;
  size_t count_ = 0;
};
time_t parse_xmltv_time(const std::string& s);  // "20261212200000 +0100"

// ---- Helpers ----
std::string base64_decode(const std::string& in);
std::string xml_unescape(const std::string& s);
std::string html_strip(const std::string& s);
time_t parse_server_time(const std::string& s);  // "2026-12-12 20:00:00" as UTC
std::string clock_text(time_t t, bool h24 = true);  // "20:05" / "8:05 PM" (local time)
std::string day_text(time_t t, time_t now);          // "Today", "Yesterday", "Mon 8 Dec"
std::string duration_text(int seconds);               // "1h 52m", "42m"
std::string format_time(double seconds);              // "1:02:03" or "4:05"
std::string info_line(const Entry& e);                // "2019 · ★ 7.8 · 1h 52m · Drama"
std::string episode_label(const Entry& e);            // "S1 E3 · Title"
std::string fnv_hex(const std::string& s);
std::string lower(std::string s);
// A title or a typed search made comparable: small letters, no accents, one form for the Arabic letters that people
// write in different ways (أ إ آ ا, ة ه, ى ي), no Arabic vowel marks.
std::string fold(const std::string& text);
// For a search as it is typed: which of these folded titles have every word of `query`, in any order. Titles that
// start with the query come first. An empty query finds all.
std::vector<int> search_titles(const std::vector<std::string>& folded, const std::string& query);
// True for "adult", "xxx", "18+" categories (hidden when Settings asks).
bool looks_adult(const std::string& name);

}  // namespace smartzeros::iptv
