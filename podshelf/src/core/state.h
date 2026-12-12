#pragma once

#include <ctime>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/models.h"

namespace podshelf {

struct EpisodeProgress {
  double position = 0;
  double duration = 0;
  bool played = false;
  std::time_t updated = 0;
};

struct Settings {
  int skip_back = 15;      // seconds
  int skip_forward = 30;   // seconds
  double speed = 1.0;
  int volume = 100;        // mpv volume, 0..130
  int auto_keep = 3;       // auto-download takes at most this many new episodes of a show at a time
  bool delete_finished = false;  // delete a downloaded episode once it has been played to the end
};

struct AbsAccount {
  std::string server;          // "http://192.168.1.5:13378"
  std::string username;
  std::string access_token;    // JWT (2.26+) or legacy token
  std::string refresh_token;   // 2.26+ only
  std::string api_key;         // used instead of a password when set
  bool signed_in() const { return !server.empty() && (!access_token.empty() || !api_key.empty()); }
  std::string bearer() const { return api_key.empty() ? access_token : api_key; }
};

// Everything PodShelf keeps between runs, in one JSON file (state.json, mode 600).
class State {
 public:
  // Directory for state.json and the feed cache. $PODSHELF_HOME, else $XDG_CONFIG_HOME/podshelf, else
  // ~/.config/podshelf.
  static std::string default_dir();

  explicit State(std::string dir = default_dir());

  bool load();
  bool save() const;
  const std::string& dir() const { return dir_; }

  // Subscriptions, in the order they were added.
  const std::vector<Podcast>& subscriptions() const { return subs_; }
  bool is_subscribed(const std::string& feed_url) const;
  void subscribe(const Podcast& p);
  void unsubscribe(const std::string& feed_url);
  void update_subscription(const Podcast& p);  // refresh title/author/art after a feed fetch
  // Turns auto-download on or off; `seen` is the newest episode date already handled.
  void set_auto_download(const std::string& feed_url, bool on, std::time_t seen);
  const Podcast* subscription(const std::string& feed_url) const;  // nullptr when not subscribed

  // Podcast episode progress, by guid.
  EpisodeProgress progress(const std::string& guid) const;
  void set_progress(const std::string& guid, double position, double duration);
  void set_played(const std::string& guid, bool played);

  // The last thing played, for Continue.
  const std::optional<PlayItem>& last_played() const { return last_; }
  void set_last_played(const PlayItem& item) { last_ = item; }

  Settings& settings() { return settings_; }
  const Settings& settings() const { return settings_; }
  AbsAccount& abs() { return abs_; }
  const AbsAccount& abs() const { return abs_; }

  // Feed cache: the last downloaded XML of a feed, so a podcast opens at once and works offline.
  std::string feed_cache_path(const std::string& feed_url) const;
  bool read_feed_cache(const std::string& feed_url, std::string& xml) const;
  void write_feed_cache(const std::string& feed_url, const std::string& xml) const;

 private:
  std::string dir_;
  std::vector<Podcast> subs_;
  std::map<std::string, EpisodeProgress> progress_;
  std::optional<PlayItem> last_;
  Settings settings_;
  AbsAccount abs_;
};

// "Played" when within the last 60 s or 97% of the episode.
bool is_finished(double position, double duration);

}  // namespace podshelf
