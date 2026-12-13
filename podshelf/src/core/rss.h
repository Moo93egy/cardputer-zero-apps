#pragma once

#include <string>

#include "core/models.h"

namespace podshelf {

// Parses a podcast RSS (or Atom-ish) feed. Returns false and sets `error` when the text is not a feed.
// Only items with an audio enclosure become episodes.
bool parse_feed(const std::string& xml, const std::string& feed_url, Feed& out, std::string& error);

}  // namespace podshelf
