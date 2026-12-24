// Pictures and facts about files for the lists: a frame of a film, the cover of a song, length, artist and album. Read
// by a second copy of this program ("zlc --probe"), so a damaged file cannot take the app down and all memory is
// given back.
#pragma once

#include <atomic>
#include <string>

namespace zlc::media {

struct Facts {
  bool known = false;
  double duration_s = 0;
  int width = 0, height = 0;
  std::string title, artist, album;
  bool picture = false;
};

// Runs the helper unless the answer is in `cache_dir` already. Blocks for up to 25 seconds.
Facts probe(const std::string& path, const std::string& cache_dir, const std::atomic<bool>& stop, std::string* jpeg_file);
// Only what is known already.
Facts known_facts(const std::string& path, const std::string& cache_dir);
// Deletes the oldest answers when there are more than `keep`.
void trim_cache(const std::string& cache_dir, size_t keep = 3000);

// The helper: writes <base>.json and, with a picture, <base>.jpg.
int probe_main(const std::string& path, const std::string& base);

}  // namespace zlc::media
