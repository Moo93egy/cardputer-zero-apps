#pragma once

#include <string>
#include <vector>

#include "core/http.h"
#include "core/models.h"

namespace podshelf {

// Parses the JSON of the Apple Podcasts directory search (itunes.apple.com/search). No key needed.
std::vector<Podcast> parse_itunes_results(const std::string& json);
std::string itunes_search_url(const std::string& term);

// Searches the directory. Returns false and sets `error` on failure.
bool search_podcasts(Http& http, const std::string& term, std::vector<Podcast>& out, std::string& error);

}  // namespace podshelf
