#pragma once

#include <ctime>
#include <string>
#include <vector>

namespace podshelf {

// A podcast as found by search or saved as a subscription.
struct Podcast {
  std::string feed_url;
  std::string title;
  std::string author;
  std::string artwork_url;
  std::string genre;
  int episode_count = 0;  // from search, 0 when unknown
  bool auto_download = false;  // subscriptions only: download new episodes when they come out
  std::time_t auto_seen = 0;   // newest episode date already handled by auto-download
};

struct Episode {
  std::string guid;         // stable id: <guid>, else the enclosure URL
  std::string title;
  std::string audio_url;
  std::string mime;
  std::string description;  // plain text
  std::time_t published = 0;
  double duration = 0;      // seconds, 0 when the feed does not say
  unsigned long long size = 0;  // bytes, from the enclosure; 0 when the feed does not say
};

struct Feed {
  Podcast podcast;
  std::string description;
  std::vector<Episode> episodes;  // newest first
};

// What the player plays: one or more audio files back to back (an audiobook can be many files).
struct Track {
  std::string url;
  double offset = 0;    // where the file starts in the whole item, seconds
  double duration = 0;  // seconds, 0 when unknown
};

struct Chapter {
  std::string title;
  double start = 0;
  double end = 0;
};

// Something the user started, so Continue can resume it later.
struct PlayItem {
  enum class Source { Podcast, Abs };
  Source source = Source::Podcast;
  std::string id;          // Podcast: episode guid. Abs: library item id
  std::string episode_id;  // Abs podcast episode id, empty for books
  std::string title;
  std::string subtitle;    // show or author
  std::string feed_url;    // Podcast only
  std::string audio_url;   // Podcast only
  double duration = 0;
};

}  // namespace podshelf
