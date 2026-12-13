#include "core/search.h"

#include <nlohmann/json.hpp>

#include "core/text.h"

namespace podshelf {

using nlohmann::json;

std::string itunes_search_url(const std::string& term, const std::string& country) {
  std::string url = "https://itunes.apple.com/search?media=podcast&entity=podcast&limit=40&term=" + url_encode(trim(term));
  if (!country.empty()) url += "&country=" + country;
  return url;
}

bool has_arabic_letters(const std::string& s) {
  for (size_t i = 0; i + 1 < s.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c >= 0xD8 && c <= 0xDB) return true;  // U+0600..U+06FF
  }
  return false;
}

std::vector<Podcast> parse_itunes_results(const std::string& text) {
  std::vector<Podcast> out;
  const json j = json::parse(text, nullptr, false);
  if (j.is_discarded() || !j.contains("results") || !j["results"].is_array()) return out;
  for (const auto& r : j["results"]) {
    Podcast p;
    p.feed_url = r.value("feedUrl", "");
    if (p.feed_url.empty()) continue;  // some results have no public feed
    p.title = r.value("collectionName", r.value("trackName", ""));
    p.author = r.value("artistName", "");
    p.artwork_url = r.value("artworkUrl100", "");
    p.genre = r.value("primaryGenreName", "");
    p.episode_count = r.value("trackCount", 0);
    out.push_back(std::move(p));
  }
  return out;
}

bool search_podcasts(Http& http, const std::string& term, std::vector<Podcast>& out, std::string& error) {
  const HttpResponse r = http.get(itunes_search_url(term));
  if (!r.ok()) {
    error = describe_failure(r);
    return false;
  }
  out = parse_itunes_results(r.body);
  if (has_arabic_letters(term)) {
    // Arabic shows rank far better in the Arabic storefronts; add their results after the US ones.
    for (const char* country : {"sa", "eg", "ae"}) {
      const HttpResponse more = http.get(itunes_search_url(term, country));
      if (!more.ok()) continue;
      for (Podcast& p : parse_itunes_results(more.body)) {
        bool seen = false;
        for (const Podcast& q : out) seen = seen || q.feed_url == p.feed_url;
        if (!seen) out.push_back(std::move(p));
      }
    }
  }
  return true;
}

LinkKind classify_link(const std::string& text) {
  const std::string t = to_lower(trim(text));
  const bool url = starts_with(t, "http://") || starts_with(t, "https://");
  auto has = [&](const char* host) { return t.find(host) != std::string::npos; };
  if (has("youtube.com/") || has("youtu.be/") || starts_with(t, "youtube.com") || starts_with(t, "www.youtube.com")) {
    return LinkKind::YouTube;
  }
  if (has("open.spotify.com/") || starts_with(t, "open.spotify.com")) return LinkKind::Spotify;
  if ((has("podcasts.apple.com/") || has("itunes.apple.com/")) && !apple_podcast_id(t).empty()) return LinkKind::ApplePodcasts;
  return url ? LinkKind::Feed : LinkKind::None;
}

std::string apple_podcast_id(const std::string& url) {
  const std::string u = to_lower(url);
  size_t p = u.find("/id");
  while (p != std::string::npos) {
    size_t e = p + 3;
    while (e < u.size() && u[e] >= '0' && u[e] <= '9') ++e;
    if (e > p + 3) return u.substr(p + 3, e - p - 3);
    p = u.find("/id", p + 1);
  }
  if ((p = u.find("?id=")) != std::string::npos || (p = u.find("&id=")) != std::string::npos) {
    size_t e = p + 4;
    while (e < u.size() && u[e] >= '0' && u[e] <= '9') ++e;
    if (e > p + 4) return u.substr(p + 4, e - p - 4);
  }
  return {};
}

std::string itunes_lookup_url(const std::string& id) {
  return "https://itunes.apple.com/lookup?entity=podcast&id=" + url_encode(id);
}

bool lookup_apple_podcast(Http& http, const std::string& id, Podcast& out, std::string& error) {
  const HttpResponse r = http.get(itunes_lookup_url(id));
  if (!r.ok()) {
    error = describe_failure(r);
    return false;
  }
  const std::vector<Podcast> found = parse_itunes_results(r.body);
  if (found.empty()) {
    error = "Apple Podcasts has no public feed for this show";
    return false;
  }
  out = found.front();
  return true;
}

const std::vector<Topic>& language_topics() {
  static const std::vector<Topic> topics = {
      {"Arabic", "learn arabic"},     {"Chinese", "learn chinese"},       {"Dutch", "learn dutch"},
      {"English", "learn english"},   {"French", "learn french"},         {"German", "learn german"},
      {"Greek", "learn greek"},       {"Hindi", "learn hindi"},           {"Italian", "learn italian"},
      {"Japanese", "learn japanese"}, {"Korean", "learn korean"},         {"Norwegian", "learn norwegian"},
      {"Polish", "learn polish"},
      {"Portuguese", "learn portuguese"}, {"Russian", "learn russian"},   {"Spanish", "learn spanish"},
      {"Swedish", "learn swedish"},   {"Turkish", "learn turkish"},       {"Ukrainian", "learn ukrainian"},
  };
  return topics;
}

}  // namespace podshelf
