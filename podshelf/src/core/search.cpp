#include "core/search.h"

#include <nlohmann/json.hpp>

#include "core/text.h"

namespace podshelf {

using nlohmann::json;

std::string itunes_search_url(const std::string& term) {
  return "https://itunes.apple.com/search?media=podcast&entity=podcast&limit=40&term=" + url_encode(trim(term));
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
  return true;
}

}  // namespace podshelf
