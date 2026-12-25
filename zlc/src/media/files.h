// Files and folders: what can be played, lists of folders, and the scan for the library.
#pragma once

#include <atomic>
#include <string>
#include <vector>

#include "media/item.h"

namespace zlc::media {

// What a file is, by its ending.
Kind kind_of(const std::string& path);
bool has_scheme(const std::string& url);  // "http://...", "rtsp://...", "smb://..."

bool is_network(const std::string& url);  // an address that a playlist may name
std::string base_name(const std::string& path);
std::string stem(const std::string& path);  // the name without folder and ending
std::string parent(const std::string& path);
std::string extension(const std::string& path);  // "mkv", lower case

// "Episode 2" before "Episode 10"; upper and lower case are the same.
bool natural_less(const std::string& a, const std::string& b);

Item item_of(const std::string& path_or_url);

enum class Sort { Name, Newest, Biggest };
// Folders first, then by the order asked for.
void sort_items(std::vector<Item>& items, Sort order);

// The folders, media files and playlists in `dir` (hidden ones left out). `error` is set when it cannot be read.
std::vector<Item> list_folder(const std::string& dir, std::string& error, bool subtitles = false);

struct Library {
  std::vector<Item> videos, songs, playlists;
  // One entry per folder with songs in it; size is the number of songs.
  std::vector<Item> albums() const;
};
// Looks through the folders. Stops at `limit` files, at 10 levels, and when `stop` becomes true.
Library scan(const std::vector<std::string>& roots, const std::atomic<bool>& stop, size_t limit = 20000);

// Lower case without accents, and one spelling for the Arabic letters people mix up: for searching.
std::string fold(const std::string& text);
// The places of the titles that have every word of the query, in any order.
std::vector<int> search(const std::vector<std::string>& folded_titles, const std::string& query);

std::string size_text(uint64_t bytes);    // "2.1 GB"
std::string time_text(double seconds);    // "1:02:03", "4:05"
// "1:02:03", "62:03", "90" (minutes), "1h20m", "45s". Negative: not a time.
double parse_time(const std::string& text);

}  // namespace zlc::media
