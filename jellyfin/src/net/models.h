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

  // Artwork and extra details (Jellyfin-style cards and detail pages).
  std::string primary_tag;           // ImageTags.Primary
  std::string thumb_tag;             // ImageTags.Thumb (16:9 art)
  std::string backdrop_tag;          // BackdropImageTags[0]
  std::string parent_backdrop_id;    // ParentBackdropItemId (episodes, seasons: the show)
  std::string parent_backdrop_tag;   // ParentBackdropImageTags[0]
  std::string parent_thumb_id;       // ParentThumbItemId
  std::string parent_thumb_tag;      // ParentThumbImageTag
  std::string series_primary_tag;    // SeriesPrimaryImageTag
  std::string album_id;              // AlbumId (tracks)
  std::string album_primary_tag;     // AlbumPrimaryImageTag
  double primary_aspect = 0;         // PrimaryImageAspectRatio (width / height)
  std::string official_rating;       // "PG-13", "TV-MA"
  double community_rating = 0;       // 0..10
  std::vector<std::string> genres;
  int end_year = 0;                  // shows: EndDate year
  std::string status;                // shows: "Continuing", "Ended"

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
std::string info_line(const Item& item);        // "2019 · PG-13 · 1h 52m · ★ 7.8" (detail pages, grids)
std::string runtime_text(int64_t ticks);        // "1h 52m", "42m"

// A picture on the server: /Items/{item_id}/Images/{type}?tag={tag}.
struct ImageRef {
  std::string item_id;
  std::string type;  // Primary, Thumb, Backdrop
  std::string tag;
  bool valid() const { return !item_id.empty() && !tag.empty(); }
  bool operator==(const ImageRef& o) const { return item_id == o.item_id && type == o.type && tag == o.tag; }
};

// Which picture to show for an item, Jellyfin style.
ImageRef poster_ref(const Item& item);     // 2:3 or square art (falls back to the show's or album's)
ImageRef landscape_ref(const Item& item);  // 16:9 art: thumb, episode still, backdrop
ImageRef backdrop_ref(const Item& item);   // wide background for detail pages

}  // namespace finch::jf
