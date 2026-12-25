#include "source/extension.h"

#include <algorithm>
#include <cstdlib>
#include <map>

namespace zerostream::source {
namespace {

using media::Entry;
using media::Kind;
using media::Result;

Kind kind_of(const std::string& type) {
  static const char* const kSeries[] = {"TvSeries", "Anime", "OVA", "Cartoon", "AsianDrama"};
  if (type == "Live") return Kind::Live;
  for (const char* s : kSeries) if (type == s) return Kind::Series;
  return Kind::Movie;
}

media::Headers headers(const json& j, const char* key) {
  media::Headers out;
  if (!j.is_object()) return out;
  auto it = j.find(key);
  if (it == j.end() || !it->is_object()) return out;
  for (const auto& [name, value] : it->items()) {
    if (!value.is_string()) continue;
    std::string line = name + ": " + value.get<std::string>();
    // One header each: a line break would add more.
    line.erase(std::remove_if(line.begin(), line.end(), [](char c) { return c == '\r' || c == '\n'; }), line.end());
    out.push_back(std::move(line));
  }
  return out;
}

std::string joined(const json& list, size_t max) {
  std::string out;
  for (const auto& x : list) {
    if (!x.is_string() || max-- == 0) break;
    if (!out.empty()) out += ", ";
    out += x.get<std::string>();
  }
  return out;
}

}  // namespace

Extension::Extension(std::shared_ptr<ext::Host> host, const json& p)
    : host_(std::move(host)), key_(jstr(p, "key")), name_(jstr(p, "name")), lang_(jstr(p, "lang")) {
  for (const auto& s : jarr(p, "sections")) sections_.push_back(s.is_string() ? s.get<std::string>() : "");
}

json Extension::describe() const { return {{"key", key_}, {"name", name_}, {"lang", lang_}, {"sections", sections_}}; }

Result<json> Extension::ask(json message) {
  message["provider"] = key_;
  return host_->request(std::move(message));
}

std::vector<Entry> Extension::parse_items(const json& items, const std::string& source) {
  std::vector<Entry> out;
  for (const auto& x : items) {
    Entry e;
    e.source = source;
    e.kind = kind_of(jstr(x, "type"));
    e.id = jstr(x, "url");
    e.name = jstr(x, "name");
    e.image = jstr(x, "poster");
    e.image_headers = headers(x, "posterHeaders");
    if (!e.id.empty()) out.push_back(std::move(e));
  }
  return out;
}

Result<std::vector<media::Row>> Extension::home(int section) {
  using R = Result<std::vector<media::Row>>;
  auto a = ask({{"cmd", "home"}, {"section", section}, {"page", 1}});
  if (!a.ok()) return R::fail(a.error);
  std::vector<media::Row> rows;
  for (const auto& r : jarr(a.value, "rows")) {
    media::Row row{jstr(r, "name"), parse_items(jarr(r, "items"), id())};
    if (row.name.empty()) row.name = section < static_cast<int>(sections_.size()) && !sections_[static_cast<size_t>(section)].empty()
                                         ? sections_[static_cast<size_t>(section)] : name_;
    if (!row.items.empty()) rows.push_back(std::move(row));
  }
  return R::of(std::move(rows));
}

Result<std::vector<Entry>> Extension::search(const std::string& query) {
  auto a = ask({{"cmd", "search"}, {"query", query}});
  if (!a.ok()) return Result<std::vector<Entry>>::fail(a.error);
  return Result<std::vector<Entry>>::of(parse_items(jarr(a.value, "items"), id()));
}

Result<media::Details> Extension::open(const Entry& e) {
  auto a = ask({{"cmd", "open"}, {"url", e.id}});
  if (!a.ok()) return Result<media::Details>::fail(a.error);
  return Result<media::Details>::of(parse_details(a.value, e));
}

media::Details Extension::parse_details(const json& a, const Entry& known) {
  media::Details d;
  Entry& e = d.entry;
  e = known;  // keeps the id, so the library recognises it
  if (const std::string n = jstr(a, "name"); !n.empty()) e.name = n;
  if (const std::string p = jstr(a, "poster"); !p.empty()) {
    e.image = p;
    e.image_headers = headers(a, "posterHeaders");
  }
  e.plot = media::html_strip(jstr(a, "plot"));
  e.year = jint(a, "year", e.year);
  e.duration_s = jint(a, "minutes") * 60;
  e.rating = std::atof(jstr(a, "score").c_str());
  e.genre = joined(jarr(a, "tags"), 3);
  e.cast = joined(jarr(a, "cast"), 6);
  e.data = jstr(a, "data");
  d.coming_soon = jbool(a, "comingSoon");
  d.similar = parse_items(jarr(a, "similar"), e.source);
  if (!a.contains("episodes")) {
    e.kind = jbool(a, "live") ? Kind::Live : Kind::Movie;
    return d;
  }
  e.kind = Kind::Series;
  std::map<int, std::string> names;
  for (const auto& s : jarr(a, "seasons")) names[jint(s, "season")] = jstr(s, "name");
  // Dubbed and subtitled versions are lists of their own.
  std::map<std::pair<std::string, int>, size_t> place;
  for (const auto& x : jarr(a, "episodes")) {
    Entry ep;
    ep.kind = Kind::Episode;
    ep.source = e.source;
    ep.data = jstr(x, "data");
    ep.id = ep.data;
    if (ep.id.empty()) continue;
    ep.name = jstr(x, "name");
    ep.plot = media::html_strip(jstr(x, "plot"));
    ep.image = jstr(x, "poster");
    if (ep.image.empty()) {
      ep.image = e.image;
      ep.image_headers = e.image_headers;
    }
    ep.season = jint(x, "season", -1);
    ep.episode = jint(x, "episode", -1);
    ep.duration_s = jint(x, "minutes") * 60;
    ep.series_id = e.id;
    ep.series_name = e.name;
    const std::string version = jstr(x, "version");
    auto [it, fresh] = place.emplace(std::make_pair(version, ep.season), d.seasons.size());
    if (fresh) {
      media::Season s;
      s.number = ep.season;
      s.name = !names[ep.season].empty() ? names[ep.season] : ep.season >= 0 ? "Season " + std::to_string(ep.season) : "Episodes";
      if (version == "Dubbed") s.name += " (dubbed)";
      if (version == "Subbed") s.name += " (subtitled)";
      d.seasons.push_back(std::move(s));
    }
    d.seasons[it->second].episodes.push_back(std::move(ep));
  }
  return d;
}

Result<media::Links> Extension::links(const Entry& e) {
  auto a = ask({{"cmd", "links"}, {"data", e.data}});
  if (!a.ok()) return Result<media::Links>::fail(a.error);
  return Result<media::Links>::of(parse_links(a.value));
}

media::Links Extension::parse_links(const json& a) {
  media::Links out;
  for (const auto& x : jarr(a, "links")) {
    media::Link l;
    l.name = jstr(x, "name");
    l.url = jstr(x, "url");
    if (l.url.rfind("http", 0) != 0) continue;  // never a file on the Zero
    l.height = jint(x, "quality");
    if (l.height == 400) l.height = 0;  // CloudStream's number for "unknown"
    l.headers = headers(x, "headers");
    for (const auto& t : jarr(x, "audio")) {
      const std::string url = jstr(t, "url");
      if (url.rfind("http", 0) == 0) l.audio.push_back(url);
    }
    out.links.push_back(std::move(l));
  }
  for (const auto& x : jarr(a, "subtitles")) {
    const std::string url = jstr(x, "url");
    if (url.rfind("http", 0) == 0) out.subtitles.push_back({jstr(x, "lang"), url});
  }
  return out;
}

}  // namespace zerostream::source
