#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/worker.h"
#include "iptv/source.h"
#include "lvgl.h"
#include "platform/keys.h"
#include "video/player.h"
#include "store/config.h"
#include "ui/images.h"
#include "ui/widgets.h"

namespace smartzeros::ui {

class App;

// A full-screen page. The Navigator owns screens; screens never delete themselves or others
// directly (they ask the Navigator, which applies the change after the current key is handled).
class Screen {
 public:
  explicit Screen(App& app);
  virtual ~Screen();
  Screen(const Screen&) = delete;
  Screen& operator=(const Screen&) = delete;

  lv_obj_t* root() const { return root_; }
  // Return true when the key was used.
  virtual bool on_key(const KeyEvent& k) = 0;
  virtual void on_show() {}
  virtual void tick(uint32_t now) { (void)now; }
  // Screens with a text field get raw letters; others get F/X/Z/C as arrows.
  virtual bool wants_text() const { return false; }

 protected:
  App& app_;
  lv_obj_t* root_;
  Worker::Alive alive_;  // results of background jobs for a closed screen are dropped
};

class Navigator {
 public:
  explicit Navigator(lv_obj_t* parent) : parent_(parent) {}
  ~Navigator();
  lv_obj_t* parent() const { return parent_; }
  void push(std::unique_ptr<Screen> s);
  void pop();
  void replace(std::unique_ptr<Screen> s);  // swaps the top screen
  void reset(std::unique_ptr<Screen> s);    // clears the stack
  Screen* top() const { return stack_.empty() ? nullptr : stack_.back().get(); }
  size_t depth() const { return stack_.size(); }
  // Applies queued changes. Called by the main loop, never from inside a screen's handler.
  void apply();

 private:
  enum class Op { Push, Pop, Replace, Reset };
  struct Pending {
    Op op;
    std::unique_ptr<Screen> screen;
  };
  void show_top();
  lv_obj_t* parent_;
  std::vector<std::unique_ptr<Screen>> stack_;
  std::vector<Pending> pending_;
};

// What is playing, shared by the player page, the dashboard and the media keys.
class Playback {
 public:
  Playback(App& app, std::unique_ptr<player::Player> engine);
  ~Playback();

  // Plays queue[index]. Live channels: the queue is the channel list (Up/Down zaps through it).
  // Films and episodes: the queue plays on (the rest of the season).
  void play(std::vector<iptv::Entry> queue, int index, double start_s = 0);
  // A past programme of a channel (catch-up).
  void play_catchup(const iptv::Entry& channel, const iptv::Programme& programme);
  void stop();
  void next();
  void prev();
  // Live: the next / previous channel in the list.
  void zap(int delta);
  // Live: back to the last channel watched.
  void zap_back();
  void toggle_pause();
  void seek(double seconds);
  void change_volume(int delta);
  // Plays the current video again from the same spot on the other screen (LCD <-> HDMI).
  void switch_output();

  bool active() const { return active_; }
  bool is_live() const { return active_ && current().kind == iptv::Kind::Live && !catchup_; }
  bool is_catchup() const { return active_ && catchup_; }
  bool on_hdmi() const { return active_ && out_.hdmi; }
  const iptv::Entry& current() const;
  const iptv::Programme& catchup_programme() const { return programme_; }
  int index() const { return index_; }
  int count() const { return static_cast<int>(queue_.size()); }
  const player::State& state() const { return state_; }
  bool render(uint8_t* buf, int w, int h, size_t stride);
  void tick(uint32_t now);
  // Why the channel does not play; the page stays, so that another one can be chosen. Empty: it plays or is on its way.
  const std::string& dead() const { return dead_; }
  // The guide for the playing channel (now, next), refreshed in the background.
  const std::vector<iptv::Programme>& guide() const { return guide_; }

 private:
  // The one at index_, from the beginning of its tries.
  void tune(double start_s);
  void start_current(double start_s);
  // The same again from this spot: another screen, or another way to decode.
  void restart_at(double at);
  void give_up(const std::string& why);
  double position() const { return is_live() ? 0 : state_.position_s; }
  void save_progress();
  void refresh_guide();
  // Keeps the monitor covered as long as the output setting includes it, and follows it being plugged in and out.
  void watch_monitor();

  App& app_;
  std::unique_ptr<player::Player> engine_;
  std::vector<iptv::Entry> queue_;
  int index_ = 0;
  int previous_index_ = -1;
  bool active_ = false;
  std::string dead_;
  bool catchup_ = false;
  iptv::Programme programme_;
  player::VideoOut out_;
  bool processor_ = false;      // the hardware decoder failed on this one
  bool decoder_again_ = false;  // it had its second chance
  bool heavy_told_ = false;
  int monitor_retries_ = 0;     // no picture on the monitor: once more before giving up
  uint32_t started_ms_ = 0;
  uint32_t retry_at_ = 0;       // when to tune in again, 0: not waiting for that
  player::State state_;
  uint32_t last_save_ = 0;
  uint32_t now_ = 0;
  uint32_t guide_at_ = 0;
  int retries_ = 0;
  uint32_t monitor_at_ = 0;
  bool monitor_there_ = false;
  bool monitor_seen_ = false;  // monitor_there_ holds a first answer
  int monitor_gone_ = 0;       // checks in a row without it: a TV that changes its input blinks
  bool move_to_monitor_ = false;
  std::vector<iptv::Programme> guide_;
  Worker::Alive alive_;
};

// Everything the screens share.
class App {
 public:
  Fonts fonts;
  std::string dir;  // settings, logs, crash reports
  store::Config config;
  net::Http* http = nullptr;
  std::shared_ptr<iptv::Source> source;    // the active profile
  std::unique_ptr<store::Library> library; // its favorites and history
  iptv::Account account;
  Worker* api = nullptr;    // browsing requests (in order)
  Worker* guide = nullptr;  // guide requests, so a slow guide never delays browsing
  Worker* bulk = nullptr;   // big downloads (full catalogues for search, XMLTV)
  Navigator* nav = nullptr;
  Toast* toast = nullptr;
  Playback* playback = nullptr;
  ImageCache* images = nullptr;
  bool demo = false;
  uint32_t now = 0;

  void save();
  // Switches to a profile that has signed in (the dashboard opens).
  void use_profile(const store::Profile& p, const iptv::Account& acc, std::shared_ptr<iptv::Source> src);
  // Back to the profile list.
  void leave_profile();
  void error(const iptv::Error& e);
  // Where the next video goes, from the Output setting and the HDMI port ($SMARTZEROS_OUTPUT=lcd|hdmi overrides).
  // `any`: the monitor whenever there is one, whatever the setting says.
  player::VideoOut video_out(bool any = false) const;
  bool monitor_connected() const;
  player::Tuning tuning(bool live) const;
  bool hidden_category(const std::string& name) const { return config.hide_adult && iptv::looks_adult(name); }
  std::string clock(time_t t) const { return iptv::clock_text(t, config.clock_24h); }
};

// Screens (screens/*.cpp).
std::unique_ptr<Screen> make_profiles_screen(App& app);
std::unique_ptr<Screen> make_profile_edit_screen(App& app, const store::Profile* existing);
std::unique_ptr<Screen> make_dashboard_screen(App& app);
std::unique_ptr<Screen> make_live_screen(App& app, const std::string& category_id = "");
std::unique_ptr<Screen> make_guide_screen(App& app, const iptv::Entry& channel, std::vector<iptv::Entry> siblings);
std::unique_ptr<Screen> make_catchup_screen(App& app);
std::unique_ptr<Screen> make_categories_screen(App& app, iptv::Kind kind);
std::unique_ptr<Screen> make_grid_screen(App& app, iptv::Kind kind, const std::string& title, const std::string& category_id);
// A fixed list of films or shows (favorites, search results).
std::unique_ptr<Screen> make_grid_screen(App& app, const std::string& title, std::vector<iptv::Entry> items);
std::unique_ptr<Screen> make_movie_screen(App& app, const iptv::Entry& movie);
std::unique_ptr<Screen> make_series_screen(App& app, const iptv::Entry& show);
std::unique_ptr<Screen> make_favorites_screen(App& app);
std::unique_ptr<Screen> make_history_screen(App& app);
std::unique_ptr<Screen> make_search_screen(App& app);
std::unique_ptr<Screen> make_settings_screen(App& app);
std::unique_ptr<Screen> make_account_screen(App& app);
std::unique_ptr<Screen> make_player_screen(App& app);

// Opens an entry the way its kind wants: channels play, films and shows open their page, episodes play.
void open_entry(App& app, const iptv::Entry& e, const std::vector<iptv::Entry>& siblings, int index);
// Artwork for an entry: logos letterboxed, posters filled.
ImageRef image_of(const iptv::Entry& e);

// Entry point.
int run();

}  // namespace smartzeros::ui
