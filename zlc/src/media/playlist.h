// Playlists: M3U / M3U8 (with the tags of IPTV lists and VLC), PLS and XSPF.
#pragma once

#include <string>
#include <vector>

#include "media/item.h"

namespace zlc::media {

// Reads an M3U piece by piece as it downloads, so even a very long list needs little memory.
class M3uReader {
 public:
  // `base`: folder or address of the list, for entries that are relative to it.
  explicit M3uReader(std::string base, size_t limit = 60000);
  bool feed(const char* data, size_t size);  // false: enough, stop
  std::vector<Item> finish();
  // An HLS stream is an M3U too, but its lines are pieces of one video: play the address itself.
  bool is_hls() const { return hls_; }

 private:
  void line(std::string text);
  std::string base_, rest_;
  size_t limit_;
  std::vector<Item> items_;
  Item next_;
  bool hls_ = false, first_ = true;
};

// Any of the kinds, told apart by the content.
std::vector<Item> parse_playlist(const std::string& text, const std::string& base, bool* hls = nullptr);
std::vector<Item> read_playlist_file(const std::string& path, std::string& error);
std::string write_m3u(const std::vector<Item>& items);

// `entry` as written in a list that lies at `base`.
std::string resolve(const std::string& base, const std::string& entry);

struct Country {
  std::string code, name;
};
// The country list of iptv-org (countries.json).
std::vector<Country> parse_countries(const std::string& json);

}  // namespace zlc::media
