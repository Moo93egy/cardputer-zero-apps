#pragma once

#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace zerostream::media {

enum class ErrorKind { None, Network, NotFound, Http, Parse, Invalid, Source };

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
  static Result fail(Error e) {
    Result r;
    r.error = std::move(e);
    return r;
  }
  static Result of(T v) {
    Result r;
    r.value = std::move(v);
    return r;
  }
};

// Episode only appears inside a series.
enum class Kind { Live = 0, Movie = 1, Series = 2, Episode = 3 };
const char* kind_name(Kind k);  // "live", "movie", "series", "episode"
bool kind_from_name(const std::string& s, Kind& out);

// "Name: value" lines that go with a request.
using Headers = std::vector<std::string>;

// A film, a show, a live channel or an episode. One shape for all of them, so rows, the library and
// the player all take the same thing.
struct Entry {
  Kind kind = Kind::Movie;
  std::string source;       // which source it comes from ("archive", "ext:<jar>/<name>")
  std::string id;           // what the source needs to open it again (often its page address)
  std::string name;
  std::string image;        // poster or still (absolute URL)
  Headers image_headers;
  std::string data;         // what the source needs to find the video; empty until the page was opened
  double rating = 0;        // 0..10
  int year = 0;
  std::string plot;
  std::string genre;
  std::string cast;
  int duration_s = 0;
  // Episodes
  std::string series_id;    // the id of the show
  std::string series_name;
  int season = -1;
  int episode = -1;

  // A key that is the same for the same item across reloads. Without the kind: a row and
  // the title's page can disagree on it.
  std::string key() const { return source + "|" + id; }
};

struct Season {
  int number = 0;
  std::string name;
  std::vector<Entry> episodes;
};

// A title's page.
struct Details {
  Entry entry;  // with plot, cast, data, ... filled in; its kind may differ from what the row said
  std::vector<Season> seasons;
  std::vector<Entry> similar;
  bool coming_soon = false;
};

// A row on the home page.
struct Row {
  std::string name;
  std::vector<Entry> items;
};

// One place to stream a video from.
struct Link {
  std::string name;
  std::string url;
  int height = 0;  // lines of the picture; 0: unknown
  Headers headers;
  std::vector<std::string> audio;  // separate sound tracks
};

struct Subtitle {
  std::string lang;
  std::string url;
};

struct Links {
  std::vector<Link> links;
  std::vector<Subtitle> subtitles;
};

// The order to try the links in: the best picture up to `max_height` first, then the ones of unknown
// size, then the bigger ones, smallest first (decoding a big picture is hard work for the Zero).
void sort_links(std::vector<Link>& links, int max_height);

// ---- Helpers ----
std::string xml_unescape(const std::string& s);
std::string html_strip(const std::string& s);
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
// Is a source's name for a language ("English", "en-US", "English (automatic)") the language `code` ("en")?
bool same_language(const std::string& name, const std::string& code);
// "en" -> "English"; other texts stay as they are.
std::string language_name(const std::string& name);
// The languages the settings offer: code and English name.
struct Language {
  const char* code;
  const char* name;
};
const std::vector<Language>& languages();

}  // namespace zerostream::media
