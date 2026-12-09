#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace finch::jf {

enum class ErrorKind { None, Network, Unauthorized, NotFound, Http, Parse, Invalid };

struct Error {
  ErrorKind kind = ErrorKind::None;
  std::string message;
  long status = 0;
};

// Either a value or an error. Never throws.
template <typename T>
struct Result {
  T value{};
  Error error;
  bool ok() const { return error.kind == ErrorKind::None; }
  static Result fail(ErrorKind k, std::string msg, long status = 0) {
    Result r;
    r.error = Error{k, std::move(msg), status};
    return r;
  }
  static Result of(T v) {
    Result r;
    r.value = std::move(v);
    return r;
  }
};

struct UserData {
  int64_t position_ticks = 0;
  bool played = false;
  int unplayed_count = 0;
  double played_percentage = 0;
  bool favorite = false;
};

struct Item {
  std::string id;
  std::string name;
  std::string type;             // Movie, Series, Season, Episode, Audio, MusicAlbum, CollectionFolder, ...
  std::string collection_type;  // movies, tvshows, music, ... (libraries only)
  std::string media_type;       // Video, Audio, or empty
  std::string series_name;
  std::string series_id;
  std::string season_id;
  std::string album;
  std::string album_artist;
  std::string overview;
  std::vector<std::string> artists;
  int index_number = -1;         // episode or track number
  int parent_index_number = -1;  // season or disc number
  int year = 0;
  int64_t runtime_ticks = 0;
  bool is_folder = false;
  int child_count = -1;
  UserData user;

  bool playable() const;    // can be sent to the player
  bool is_audio() const;
};

struct ItemPage {
  std::vector<Item> items;
  int total = 0;
  int start = 0;
};

struct PublicInfo {
  std::string id;
  std::string name;
  std::string version;
};

struct Session {
  std::string token;
  std::string user_id;
  std::string user_name;
};

struct QuickConnectState {
  std::string secret;
  std::string code;
  bool authenticated = false;
};

struct MediaTrack {
  int index = -1;
  std::string type;   // Audio, Subtitle
  std::string label;  // display title
  bool is_default = false;
};

struct PlaybackInfo {
  std::string media_source_id;
  std::string play_session_id;
  std::vector<MediaTrack> audio;
  std::vector<MediaTrack> subtitles;
};

// Parsers. They never throw; a bad body gives an ErrorKind::Parse result.
Result<PublicInfo> parse_public_info(const std::string& body);
Result<Session> parse_auth(const std::string& body);
Result<ItemPage> parse_items(const std::string& body);  // {Items:[...], TotalRecordCount} or a bare array
Result<Item> parse_item(const std::string& body);
Result<QuickConnectState> parse_quick_connect(const std::string& body);
Result<PlaybackInfo> parse_playback_info(const std::string& body);

// Display helpers.
std::string format_ticks(int64_t ticks);        // "1:02:03" or "4:05"
std::string subtitle_line(const Item& item);    // "S1 E3 · 2019 · 42 min"
std::string list_label(const Item& item);       // title as shown in a list row

}  // namespace finch::jf
