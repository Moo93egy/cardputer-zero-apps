#pragma once

#include <ctime>
#include <string>
#include <vector>

#include "iptv/models.h"

namespace smartzeros::store {

// Where videos play. Auto: on the HDMI monitor when one is plugged in, else on the built-in screen.
enum class Output { Lcd = 0, Hdmi = 1, Auto = 2 };
enum class LiveFormat { Ts = 0, Hls = 1 };
// How much the player buffers before it starts (live streams): quick to start vs. fewer stalls.
enum class Buffer { Small = 0, Normal = 1, Large = 2 };

// One provider: an Xtream Codes account or an M3U playlist.
struct Profile {
  enum class Type { Xtream = 0, M3u = 1 };
  std::string id;
  std::string name;
  Type type = Type::Xtream;
  std::string server;    // Xtream: http://host:port
  std::string username;
  std::string password;
  std::string m3u_url;   // M3U: the playlist
  std::string epg_url;   // optional XMLTV guide (M3U); empty: the playlist's url-tvg
  std::string user_agent;  // optional, some providers ask for one
};

struct Config {
  std::vector<Profile> profiles;
  std::string active_profile;  // id; empty: show the profile list
  int volume = 80;
  Output output = Output::Auto;
  bool hdmi_sound_on_monitor = true;
  LiveFormat live_format = LiveFormat::Ts;
  Buffer buffer = Buffer::Normal;
  bool hwdec = false;          // try the Pi's hardware H.264 decoder (off: software, the safe choice)
  bool hide_adult = true;      // hide adult categories
  bool clock_24h = true;
  int epg_offset_min = 0;      // shifts the guide when the provider's times are off
  bool autoplay_next = true;   // series: play the next episode

  const Profile* active() const;
  Profile* active();
};

// The folder for settings, logs and crash reports: $SMARTZEROS_HOME, else $HOME/.config/smartzeros, else
// the home folder of the user from the password database, else /tmp/smartzeros. Created if missing.
std::string config_dir();

// Loads config.json. A missing file gives defaults; a damaged one gives defaults and sets `damaged`.
Config load(const std::string& dir, bool* damaged);
// Writes config.json atomically (temp file, fsync, rename), mode 0600 (it holds passwords).
bool save(const std::string& dir, const Config& c);

// Favorites and what was watched, one file per profile.
struct HistoryItem {
  iptv::Entry entry;
  double position_s = 0;
  double duration_s = 0;
  time_t when = 0;
  bool finished() const { return duration_s > 0 && position_s >= duration_s * 0.92; }
  int percent() const { return duration_s > 0 ? static_cast<int>(position_s * 100 / duration_s) : 0; }
};

class Library {
 public:
  Library() = default;
  Library(std::string dir, std::string profile_id);

  bool is_favorite(const iptv::Entry& e) const;
  // Returns the new state.
  bool toggle_favorite(const iptv::Entry& e);
  std::vector<iptv::Entry> favorites(iptv::Kind kind) const;

  // Newest first. Live channels, films, episodes.
  const std::vector<HistoryItem>& history() const { return history_; }
  void record(const iptv::Entry& e, double position_s, double duration_s);
  const HistoryItem* find(const std::string& key) const;
  // The newest episode watched of a show.
  const HistoryItem* last_episode(const std::string& series_id) const;
  void remove_history(const std::string& key);
  void clear_history();

  bool save() const;

 private:
  std::string path_;
  std::vector<iptv::Entry> favorites_;
  std::vector<HistoryItem> history_;
};

// Entry <-> JSON text (what favorites and the history keep).
std::string entry_to_json(const iptv::Entry& e);
bool entry_from_json(const std::string& text, iptv::Entry& out);
std::string new_profile_id();

}  // namespace smartzeros::store
