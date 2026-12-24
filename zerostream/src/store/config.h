#pragma once

#include <ctime>
#include <string>
#include <vector>

#include "media/models.h"

namespace zerostream::store {

// Where videos play. Auto: on the HDMI monitor when one is plugged in, else on the built-in screen.
enum class Output { Lcd = 0, Hdmi = 1, Auto = 2 };
// How much the player buffers before it starts (live streams): quick to start vs. fewer stalls.
enum class Buffer { Small = 0, Normal = 1, Large = 2 };

// A CloudStream repository the person added.
struct RepositoryLink {
  std::string url;
  std::string name;
};

struct Config {
  std::vector<RepositoryLink> repositories;  // none until the person adds one
  std::string source = "archive";  // the source on the home page
  bool extensions_ok = false;      // the person read what extensions are and went on
  int quality = 0;                 // the biggest picture to pick: 0 fits the screen, else 360, 480, 720, 1080
  std::string subtitles;           // language to show by itself ("en", "ar", ...); empty: none
  int volume = 80;
  Output output = Output::Auto;
  bool hdmi_sound_on_monitor = true;
  Buffer buffer = Buffer::Normal;
  bool hwdec = false;          // try the Pi's hardware H.264 decoder (off: software, the safe choice)
  bool clock_24h = true;
  bool autoplay_next = true;   // series: play the next episode
};

// The folder for settings, logs and crash reports: $ZEROSTREAM_HOME, else $HOME/.config/zerostream, else
// the home folder of the user from the password database, else /tmp/zerostream. Created if missing.
std::string config_dir();

// Loads config.json. A missing file gives defaults; a damaged one gives defaults and sets `damaged`.
Config load(const std::string& dir, bool* damaged);
// Writes config.json atomically (temp file, fsync, rename), mode 0600.
bool save(const std::string& dir, const Config& c);

// Favorites and what was watched, for all sources together.
struct HistoryItem {
  media::Entry entry;
  double position_s = 0;
  double duration_s = 0;
  time_t when = 0;
  bool finished() const { return duration_s > 0 && position_s >= duration_s * 0.92; }
  int percent() const { return duration_s > 0 ? static_cast<int>(position_s * 100 / duration_s) : 0; }
};

class Library {
 public:
  Library() = default;
  explicit Library(const std::string& dir);

  bool is_favorite(const media::Entry& e) const;
  // Returns the new state.
  bool toggle_favorite(const media::Entry& e);
  const std::vector<media::Entry>& favorites() const { return favorites_; }

  // Newest first. Live channels, films, episodes.
  const std::vector<HistoryItem>& history() const { return history_; }
  void record(const media::Entry& e, double position_s, double duration_s);
  const HistoryItem* find(const std::string& key) const;
  // The newest episode watched of a show.
  const HistoryItem* last_episode(const std::string& source, const std::string& series_id) const;
  void remove_history(const std::string& key);
  void clear_history();

  bool save() const;

 private:
  std::string path_;
  std::vector<media::Entry> favorites_;
  std::vector<HistoryItem> history_;
};

}  // namespace zerostream::store
