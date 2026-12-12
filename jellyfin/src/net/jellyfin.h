#pragma once

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "net/http.h"
#include "net/models.h"

namespace finch::jf {

struct ClientInfo {
  std::string client = "Finch";
  std::string device = "Cardputer Zero";
  std::string device_id;
  std::string version;
};

// What to list. Turned into query parameters.
struct ItemQuery {
  std::string parent_id;
  std::string include_types;  // "Movie", "Series", "MusicAlbum", ...
  std::string sort_by = "SortName";
  std::string sort_order = "Ascending";
  std::string search;
  std::string filters;        // "IsFavorite", "IsResumable", ...
  std::string artist_id;      // albums of one artist
  bool recursive = false;
  int start = 0;
  int limit = 100;
};

// What the player should stream. Stream URLs carry the token as ApiKey (the legacy api_key is
// refused by Jellyfin 12+), and the player also sends stream_auth_header() on every request.
struct StreamOptions {
  int max_width = 320;
  int max_height = 0;      // 0: no limit
  int max_framerate = 0;   // 0: no limit
  int h264_level = 40;
  int video_bitrate = 600000;
  int audio_bitrate = 192000;
  int audio_stream_index = -1;
  int subtitle_stream_index = -1;  // burned in by the server (the LCD is too small for mpv's renderer to matter)
};

// Jellyfin REST API. Every method blocks (call it on a Worker) and never throws.
// Thread safe: the session is guarded by a mutex, the transport is thread safe.
class Client {
 public:
  Client(net::Http& http, ClientInfo info, std::string base_url);

  const std::string& base_url() const { return base_; }
  void set_session(const Session& s);
  Session session() const;

  // Server
  Result<PublicInfo> public_info(long timeout_ms = 4000);

  // Sign in
  Result<Session> authenticate(const std::string& user, const std::string& password);
  Result<QuickConnectState> quick_connect_initiate();
  Result<QuickConnectState> quick_connect_check(const std::string& secret);
  Result<Session> quick_connect_authenticate(const std::string& secret);
  void logout();  // best effort

  // Browse
  Result<ItemPage> views();
  Result<ItemPage> resume(int limit = 20);
  Result<ItemPage> next_up(int limit = 20, const std::string& series_id = "");
  // Newest items of one library (Jellyfin groups new episodes under their show).
  Result<ItemPage> latest(const std::string& parent_id, int limit = 16);
  Result<ItemPage> items(const ItemQuery& q);
  Result<Item> item(const std::string& id);

  // Artwork: a JPEG of about w x h pixels (the server keeps the aspect ratio; the caller crops).
  Result<std::string> image(const ImageRef& ref, int w, int h);

  // Playback
  Result<PlaybackInfo> playback_info(const std::string& item_id);
  std::string video_url(const Item& item, const PlaybackInfo& pb, const StreamOptions& o) const;
  std::string audio_url(const Item& item, const std::string& play_session_id, const StreamOptions& o) const;
  void report_start(const std::string& item_id, const std::string& media_source_id, const std::string& session_id,
                    int64_t position_ticks, bool audio);
  void report_progress(const std::string& item_id, const std::string& media_source_id,
                       const std::string& session_id, int64_t position_ticks, bool paused, bool audio);
  void report_stopped(const std::string& item_id, const std::string& media_source_id,
                      const std::string& session_id, int64_t position_ticks);
  void set_played(const std::string& item_id, bool played);
  void set_favorite(const std::string& item_id, bool favorite);

  std::string auth_header() const;

 private:
  net::HttpResponse get(const std::string& path_and_query, long timeout_ms = 12000,
                        const char* accept = "application/json");
  net::HttpResponse post(const std::string& path_and_query, const std::string& body, long timeout_ms = 12000);
  net::HttpResponse del(const std::string& path_and_query);
  // Tries the current API route first, then the legacy /Users/{id}/... route on 404 (servers
  // older than 10.9 lack the new ones; very new servers may drop the old ones).
  net::HttpResponse get_with_fallback(const std::string& modern, const std::string& legacy);
  template <typename T>
  Result<T> check(const net::HttpResponse& r, Result<T> (*parse)(const std::string&));

  net::Http& http_;
  ClientInfo info_;
  std::string base_;
  mutable std::mutex mutex_;
  Session session_;
  std::atomic<int> legacy_routes_{-1};  // -1 unknown, 0 modern works, 1 legacy needed
};

// Makes a random hex id (device id, play session id).
std::string random_hex(int bytes);

// Finds servers on the LAN with the Jellyfin UDP discovery (port 7359). Blocks up to timeout_ms.
std::vector<std::pair<std::string, std::string>> discover_servers(int timeout_ms);  // (name, address)

}  // namespace finch::jf
