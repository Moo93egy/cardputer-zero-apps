// Settings, history, favorites and saved playlists: ~/.config/zlc/*.json
#pragma once

#include <array>
#include <ctime>
#include <string>
#include <vector>

#include "media/item.h"

namespace zlc::store {

enum class Output { Lcd = 0, Hdmi = 1, Auto = 2 };
enum class Repeat { Off = 0, All = 1, One = 2 };

struct Config {
  int volume = 80;  // percent, up to 200
  Output output = Output::Auto;
  bool hdmi_sound_on_monitor = true;
  bool processor_only = false;
  bool resume = true;
  bool shuffle = false;
  Repeat repeat = Repeat::Off;
  int buffer = 1;            // for streams: 0 small, 1 normal, 2 large
  std::string sub_lang;      // "ar", "" for the file's own choice
  std::string audio_lang;
  bool subs_on = true;
  int sub_size = 100;        // percent
  int eq_preset = 0;         // 0: off, see ui/equalizer
  std::array<int, 10> eq{};  // dB, the custom preset
  bool night = false;        // evens out loud and quiet
  int sort = 0;
  std::vector<media::Item> playlists;  // url: a file or an address
};

struct Seen {
  media::Item item;
  double position_s = 0, duration_s = 0;
  std::time_t when = 0;
  int audio = 0, subtitle = -1;  // chosen tracks: 0 automatic, subtitle -1 automatic and 0 off
  bool finished() const { return duration_s > 0 && position_s > duration_s * 0.95; }
  int percent() const { return duration_s > 0 ? static_cast<int>(position_s * 100 / duration_s) : 0; }
};

std::string config_dir();
std::string cache_dir();
Config load(const std::string& dir, bool* damaged = nullptr);
bool save(const std::string& dir, const Config& c);

class Library {
 public:
  explicit Library(const std::string& dir);
  const std::vector<Seen>& history() const { return history_; }
  const Seen* find(const std::string& url) const;
  void record(const Seen& s);
  void forget(const std::string& url);
  void clear_history();
  const std::vector<media::Item>& favorites() const { return favorites_; }
  bool is_favorite(const std::string& url) const;
  bool toggle_favorite(const media::Item& item);  // the new state

 private:
  bool save() const;
  std::string path_;
  std::vector<Seen> history_;
  std::vector<media::Item> favorites_;
};

bool write_atomic(const std::string& path, const std::string& text);

}  // namespace zlc::store
