#pragma once

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "iptv/models.h"
#include "net/http.h"
#include "store/config.h"

namespace smartzeros::iptv {

// The id of the "everything" category in lists.
inline const char* kAllCategory = "*";

// One provider (an Xtream Codes account or an M3U playlist). Every method blocks (call it on a
// Worker), never throws and is thread safe. Lists are kept after the first load.
class Source {
 public:
  Source(net::Http& http, store::Profile profile);

  const store::Profile& profile() const { return profile_; }
  bool is_xtream() const { return profile_.type == store::Profile::Type::Xtream; }

  // Xtream: checks the account. M3U: downloads and reads the playlist.
  Result<Account> login();
  Account account() const;

  Result<std::vector<Category>> categories(Kind kind);
  // kAllCategory lists everything of that kind.
  Result<std::vector<Entry>> entries(Kind kind, const std::string& category_id);
  // Every list of this kind, loaded once (search, "Recently added").
  Result<std::vector<Entry>> all(Kind kind) { return entries(kind, kAllCategory); }

  // Downloads the categories of this kind again, and `category_id` when one is open (empty: none); its other lists
  // follow when they are opened. An M3U playlist is read again as a whole. On a failure the old lists stay.
  Result<bool> refresh(Kind kind, const std::string& category_id);
  // Goes up when the lists of this kind were replaced, so other screens can tell that theirs are old.
  int revision(Kind kind) const;

  Result<Entry> movie_info(const Entry& movie);
  Result<SeriesInfo> series_info(const Entry& show);

  // The guide for a channel from now on (`limit` programmes). Kept for a few minutes.
  Result<std::vector<Programme>> epg(const Entry& channel, int limit = 6);
  // Everything the server keeps for catch-up (past programmes with has_archive) and today.
  Result<std::vector<Programme>> archive(const Entry& channel);
  // The cached now/next for a channel without asking the server (list rows). False if none yet.
  bool cached_epg(const Entry& channel, std::vector<Programme>& out) const;

  // M3U: reads the XMLTV guide (big; run on its own worker). No-op for Xtream.
  Result<int> load_xmltv();
  bool has_guide() const;

  std::string stream_url(const Entry& e, store::LiveFormat format) const;
  std::string catchup_url(const Entry& channel, const Programme& p) const;
  // A starting position for VOD; live streams start at 0.
  std::vector<std::string> http_headers() const;

  void set_epg_offset(int minutes) { epg_offset_s_ = minutes * 60; }

 private:
  std::string api(const std::string& action, const std::string& extra = "") const;
  Result<std::string> get(const std::string& url, size_t max_body = 8 * 1024 * 1024, long timeout_ms = 15000) const;
  std::string base() const;
  Result<std::vector<Category>> download_categories(Kind kind) const;
  Result<std::vector<Entry>> download_entries(Kind kind, const std::string& category_id) const;
  Result<std::vector<Entry>> m3u_entries(Kind kind, const std::string& category_id);
  void build_m3u_series();
  void shift(std::vector<Programme>& list) const;

  net::Http& http_;
  store::Profile profile_;
  mutable std::mutex mutex_;
  Account account_;
  bool logged_in_ = false;
  // Caches
  std::map<Kind, std::vector<Category>> categories_;
  std::map<std::string, std::vector<Entry>> lists_;  // "<kind>/<category>"
  std::map<Kind, int> revisions_;
  struct EpgCache {
    std::vector<Programme> list;
    time_t fetched = 0;
  };
  std::map<std::string, EpgCache> epg_;  // stream id
  // M3U
  Playlist playlist_;
  std::map<std::string, std::vector<Entry>> m3u_series_episodes_;  // series id -> episodes
  std::vector<Entry> m3u_series_;
  std::vector<Category> m3u_series_groups_;
  std::map<std::string, std::vector<Programme>> guide_;  // tvg-id -> programmes
  std::map<std::string, std::string> guide_by_name_;     // lower display name -> tvg-id
  bool guide_loaded_ = false;
  int epg_offset_s_ = 0;
};

}  // namespace smartzeros::iptv
