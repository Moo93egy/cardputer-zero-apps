#pragma once

#include <string>
#include <vector>

#include "media/models.h"

namespace zerostream::source {

// Somewhere films and series come from. Every call blocks (use a Worker) and never throws.
class Source {
 public:
  virtual ~Source() = default;
  virtual std::string id() const = 0;    // stays the same across starts; part of every saved title
  virtual std::string name() const = 0;
  virtual std::string language() const { return {}; }
  // The names of the parts of the home page. Each is loaded on its own, so the first shows early.
  virtual std::vector<std::string> sections() const = 0;
  virtual media::Result<std::vector<media::Row>> home(int section) = 0;
  virtual media::Result<std::vector<media::Entry>> search(const std::string& query) = 0;
  // The page of a title.
  virtual media::Result<media::Details> open(const media::Entry& e) = 0;
  // Where to stream a film, an episode or a channel from (needs e.data).
  virtual media::Result<media::Links> links(const media::Entry& e) = 0;
};

}  // namespace zerostream::source
