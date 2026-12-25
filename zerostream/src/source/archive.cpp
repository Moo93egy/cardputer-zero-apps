#include "source/archive.h"

#include <algorithm>
#include <cstdlib>
#include <map>

#include "media/json.h"
#include "net/url.h"

namespace zerostream::source {
namespace {

using media::Entry;
using media::ErrorKind;
using media::Kind;
using media::Result;

// The address of the Archive. $ZEROSTREAM_ARCHIVE stands in for it in tests.
std::string site() {
  const char* v = std::getenv("ZEROSTREAM_ARCHIVE");
  return v && *v ? v : "https://archive.org";
}

struct Section {
  const char* name;
  const char* collection;
};
const Section kSections[] = {
    {"Popular films", "feature_films"}, {"Comedy", "Comedy_Films"},          {"Sci-fi and horror", "SciFi_Horror"},
    {"Film noir", "Film_Noir"},         {"Classic TV", "classic_tv"},        {"Silent films", "silent_films"},
    {"Cartoons", "animationandcartoons"},
};
// With a file that plays: of some titles only the description is left.
const char* const kPublicDomain = "mediatype:movies AND licenseurl:*publicdomain* AND format:(h.264 OR \"512Kb MPEG4\" OR MPEG4 OR \"h.264 IA\")";

// Some fields are a text in one item and a list in the next.
std::string text(const json& j, const char* key) {
  const json& list = jarr(j, key);
  if (list.empty()) return jstr(j, key);
  std::string out;
  for (const auto& x : list) {
    if (!x.is_string()) continue;
    if (!out.empty()) out += key == std::string("description") ? "\n" : ", ";
    out += x.get<std::string>();
  }
  return out;
}

// "5504.57", "91:44" or "1:31:44".
int seconds(const std::string& s) {
  double total = 0;
  const char* p = s.c_str();
  while (*p) {
    char* end = nullptr;
    const double v = std::strtod(p, &end);
    if (end == p) break;
    total = total * 60 + v;
    p = *end == ':' ? end + 1 : "";
  }
  return total > 0 && total < 1e6 ? static_cast<int>(total) : 0;
}

bool ends_with(const std::string& s, const std::string& tail) {
  return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

std::string path_escape(const std::string& path) {
  std::string out;
  size_t at = 0;
  for (;;) {
    const size_t slash = path.find('/', at);
    out += net::url_encode(path.substr(at, slash == std::string::npos ? slash : slash - at));
    if (slash == std::string::npos) return out;
    out += '/';
    at = slash + 1;
  }
}

// A film in the sizes it comes in: "x.mp4", "x_512kb.mp4" and "x.ia.mp4" are one video "x".
struct Video {
  std::string stem;
  std::string title;
  int seconds = 0;
  std::vector<media::Link> links;
};

std::vector<Video> videos(const json& item, const std::string& id) {
  std::vector<Video> out;
  std::map<std::string, size_t> place;
  for (const auto& f : jarr(item, "files")) {
    const std::string name = jstr(f, "name");
    const std::string low = media::lower(name);
    if (!ends_with(low, ".mp4") && !ends_with(low, ".m4v") && !ends_with(low, ".webm")) continue;
    std::string stem = name.substr(0, name.rfind('.'));
    for (const char* tail : {"_512kb", ".ia", "_edit"}) if (ends_with(media::lower(stem), tail)) stem.erase(stem.size() - std::string(tail).size());
    auto [it, fresh] = place.emplace(stem, out.size());
    if (fresh) out.push_back({stem, "", 0, {}});
    Video& v = out[it->second];
    if (v.title.empty()) v.title = jstr(f, "title");
    if (v.seconds == 0) v.seconds = seconds(jstr(f, "length"));
    media::Link link;
    link.height = jint(f, "height");
    link.name = "Internet Archive " + (link.height > 0 ? std::to_string(link.height) + "p" : jstr(f, "format"));
    link.url = site() + "/download/" + net::url_encode(id) + "/" + path_escape(name);
    v.links.push_back(std::move(link));
  }
  return out;
}

}  // namespace

std::vector<std::string> Archive::sections() const {
  std::vector<std::string> out;
  for (const auto& s : kSections) out.emplace_back(s.name);
  return out;
}

Result<std::string> Archive::get(const std::string& url) {
  net::HttpRequest r;
  r.url = url;
  r.timeout_ms = 25000;
  net::HttpResponse a = http_.send(r);
  if (a.status == 0) return Result<std::string>::fail(ErrorKind::Network, a.error);
  if (a.status != 200)
    return Result<std::string>::fail(ErrorKind::Http, "The Internet Archive answered with error " + std::to_string(a.status), a.status);
  return Result<std::string>::of(std::move(a.body));
}

Result<std::vector<Entry>> Archive::query(const std::string& q, int rows) {
  std::string url = site() + "/advancedsearch.php?output=json&rows=" + std::to_string(rows) + "&sort%5B%5D=downloads%20desc&q=" + net::url_encode(q);
  for (const char* field : {"identifier", "title", "year", "avg_rating", "runtime"}) url += std::string("&fl%5B%5D=") + field;
  auto body = get(url);
  if (!body.ok()) return Result<std::vector<Entry>>::fail(body.error);
  return parse_search(body.value);
}

Result<std::vector<Entry>> Archive::parse_search(const std::string& body) {
  const json j = json::parse(body, nullptr, false);
  if (!j.is_object() || !j.contains("response")) return Result<std::vector<Entry>>::fail(ErrorKind::Parse, "The Internet Archive gave a wrong answer");
  std::vector<Entry> out;
  for (const auto& d : jarr(j["response"], "docs")) {
    Entry e;
    e.kind = Kind::Movie;
    e.source = "archive";
    e.id = jstr(d, "identifier");
    e.name = text(d, "title");
    if (e.id.empty() || e.name.empty()) continue;
    e.image = site() + "/services/img/" + net::url_encode(e.id);
    e.year = jint(d, "year");
    e.duration_s = seconds(text(d, "runtime"));
    // Five stars there, ten here.
    if (auto it = d.find("avg_rating"); it != d.end() && it->is_number()) e.rating = it->get<double>() * 2;
    out.push_back(std::move(e));
  }
  return Result<std::vector<Entry>>::of(std::move(out));
}

Result<std::vector<media::Row>> Archive::home(int section) {
  using R = Result<std::vector<media::Row>>;
  if (section < 0 || section >= static_cast<int>(std::size(kSections))) return R::fail(ErrorKind::Invalid, "No such section");
  const Section& s = kSections[section];
  auto list = query(std::string(kPublicDomain) + " AND collection:" + s.collection, 30);
  if (!list.ok()) return R::fail(list.error);
  return R::of({{s.name, std::move(list.value)}});
}

Result<std::vector<Entry>> Archive::search(const std::string& typed) {
  // Quotes, brackets and the like are commands in the Archive's search.
  std::string words;
  for (char c : typed) words += static_cast<unsigned char>(c) >= 0x80 || std::isalnum(static_cast<unsigned char>(c)) ? c : ' ';
  if (words.find_first_not_of(' ') == std::string::npos) return Result<std::vector<Entry>>::of({});
  return query(std::string(kPublicDomain) + " AND title:(" + words + ")", 40);
}

Result<media::Details> Archive::open(const Entry& e) {
  auto body = get(site() + "/metadata/" + net::url_encode(e.id));
  if (!body.ok()) return Result<media::Details>::fail(body.error);
  return parse_item(body.value, e);
}

Result<media::Details> Archive::parse_item(const std::string& body, const Entry& known) {
  using R = Result<media::Details>;
  const json j = json::parse(body, nullptr, false);
  if (!j.is_object() || !j.contains("metadata")) return R::fail(ErrorKind::NotFound, "The Internet Archive no longer has this title");
  const json& m = j["metadata"];
  media::Details d;
  Entry& e = d.entry;
  e = known;
  if (const std::string t = text(m, "title"); !t.empty()) e.name = t;
  e.plot = media::html_strip(text(m, "description"));
  e.cast = text(m, "director");
  if (!e.cast.empty()) e.cast = "Dir. " + e.cast;
  if (e.year == 0) e.year = jint(m, "year");
  if (e.duration_s == 0) e.duration_s = seconds(text(m, "runtime"));
  std::vector<Video> list = videos(j, e.id);
  if (list.empty()) return R::fail(ErrorKind::NotFound, "This title has no video that plays here");
  if (list.size() == 1) {
    e.kind = Kind::Movie;
    e.data = e.id + "/" + list[0].stem;
    if (e.duration_s == 0) e.duration_s = list[0].seconds;
    return R::of(std::move(d));
  }
  e.kind = Kind::Series;
  std::sort(list.begin(), list.end(), [](const Video& a, const Video& b) { return a.stem < b.stem; });
  media::Season s;
  s.number = 1;
  s.name = "Videos";
  for (const Video& v : list) {
    Entry ep;
    ep.kind = Kind::Episode;
    ep.source = e.source;
    ep.data = e.id + "/" + v.stem;
    ep.id = ep.data;
    ep.name = v.title.empty() ? v.stem.substr(v.stem.rfind('/') + 1) : v.title;
    ep.image = e.image;
    ep.duration_s = v.seconds;
    ep.series_id = e.id;
    ep.series_name = e.name;
    ep.episode = static_cast<int>(s.episodes.size()) + 1;
    s.episodes.push_back(std::move(ep));
  }
  d.seasons.push_back(std::move(s));
  return R::of(std::move(d));
}

Result<media::Links> Archive::links(const Entry& e) {
  auto body = get(site() + "/metadata/" + net::url_encode(e.data.substr(0, e.data.find('/'))));
  if (!body.ok()) return Result<media::Links>::fail(body.error);
  return parse_links(body.value, e.data);
}

Result<media::Links> Archive::parse_links(const std::string& body, const std::string& data) {
  using R = Result<media::Links>;
  const json j = json::parse(body, nullptr, false);
  const size_t slash = data.find('/');
  if (!j.is_object() || slash == std::string::npos) return R::fail(ErrorKind::Parse, "The Internet Archive gave a wrong answer");
  const std::string id = data.substr(0, slash), stem = data.substr(slash + 1);
  media::Links out;
  for (Video& v : videos(j, id)) if (v.stem == stem) out.links = std::move(v.links);
  if (out.links.empty()) return R::fail(ErrorKind::NotFound, "This title has no video that plays here");
  for (const auto& f : jarr(j, "files")) {
    const std::string name = jstr(f, "name");
    if (!ends_with(name, ".srt") || name.rfind(stem, 0) != 0) continue;
    // "film.asr.srt": made by speech recognition; "film.en.srt": a language.
    std::string lang = name.substr(stem.size(), name.size() - stem.size() - 4);
    while (!lang.empty() && (lang.front() == '.' || lang.front() == '_')) lang.erase(0, 1);
    out.subtitles.push_back({lang.empty() ? "Subtitles" : lang == "asr" ? "English (automatic)" : lang,
                             site() + "/download/" + net::url_encode(id) + "/" + path_escape(name)});
  }
  return R::of(std::move(out));
}

}  // namespace zerostream::source
