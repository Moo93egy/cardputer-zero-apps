#pragma once

#include <string>
#include <vector>

#include "core/http.h"
#include "core/models.h"

namespace podshelf {

// Parses the JSON of the Apple Podcasts directory search (itunes.apple.com/search). No key needed.
std::vector<Podcast> parse_itunes_results(const std::string& json);
std::string itunes_search_url(const std::string& term, const std::string& country = "");
// True when the text holds Arabic letters (an Arabic search also asks the Arabic storefronts).
bool has_arabic_letters(const std::string& s);

// Searches the directory. Returns false and sets `error` on failure.
bool search_podcasts(Http& http, const std::string& term, std::vector<Podcast>& out, std::string& error);

// What a pasted address points to.
enum class LinkKind { None, Feed, ApplePodcasts, YouTube, Spotify };
LinkKind classify_link(const std::string& text);
// The show id in an Apple Podcasts link ("https://podcasts.apple.com/us/podcast/name/id1482297423"), or "".
std::string apple_podcast_id(const std::string& url);
std::string itunes_lookup_url(const std::string& id);
// Finds the RSS feed of an Apple Podcasts show.
bool lookup_apple_podcast(Http& http, const std::string& id, Podcast& out, std::string& error);

// Ready-made searches for the "Browse" list: a label and the search term behind it.
struct Topic {
  const char* label;
  const char* term;
};
// Language-learning shows, one search per language.
const std::vector<Topic>& language_topics();

}  // namespace podshelf
