#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/worker.h"
#include "lvgl.h"
#include "media/models.h"
#include "platform/keys.h"
#include "video/player.h"
#include "source/catalog.h"
#include "store/config.h"
#include "ui/images.h"
#include "ui/widgets.h"

namespace zerostream::ui {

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

// What is playing, shared by the player page and the media keys. Starting a title first asks its
// source for the links, then tries them in turn until one plays.
class Playback {
 public:
  Playback(App& app, std::unique_ptr<player::Player> engine);
  ~Playback();

  // Plays queue[index]; episodes play on through the queue.
  void play(std::vector<media::Entry> queue, int index, double start_s = 0);
  void stop();
  void next();
  void prev();
  void toggle_pause();
  void seek(double seconds);
  void change_volume(int delta);
  // Plays the current video again from the same spot on the other screen (LCD <-> HDMI).
  void switch_output();
  // The next of the places to stream from.
  void next_link();
  // Off, then each of the subtitles.
  void cycle_subtitles();

  bool active() const { return active_; }
  bool is_live() const { return active_ && current().kind == media::Kind::Live; }
  bool on_hdmi() const { return active_ && out_.hdmi; }
  const media::Entry& current() const;
  int index() const { return index_; }
  int count() const { return static_cast<int>(queue_.size()); }
  const player::State& state() const { return state_; }
  bool render(uint8_t* buf, int w, int h, size_t stride);
  void tick(uint32_t now);
  // Waiting for the links.
  bool loading() const { return loading_; }
  // "720p Server A (1 of 4)"
  std::string link_text() const;

 private:
  void resolve(double start_s);
  void start_link(double start_s);
  // The link does not work: the next one, or the end when none is left.
  void link_failed(const std::string& why);
  void give_up(const std::string& why);
  void save_progress();
  void show_subtitle();
  // The same link again from this spot: another screen, or another way to decode.
  void restart_at(double at);
  // Where the video is, or will start.
  double position() const { return state_.started ? state_.position_s : start_s_; }
  // Keeps the monitor covered as long as the output setting includes it, and follows it being plugged in and out.
  void watch_monitor();

  App& app_;
  std::unique_ptr<player::Player> engine_;
  std::vector<media::Entry> queue_;
  int index_ = 0;
  media::Links links_;
  int link_ = 0;
  int subtitle_ = -1;       // -1: none
  bool subtitle_shown_ = false;
  bool active_ = false;
  bool loading_ = false;
  int ticket_ = 0;          // links for a title that was left are dropped
  player::VideoOut out_;
  bool processor_ = false;  // the hardware decoder failed on this title
  bool decoder_again_ = false;  // it had its second chance
  bool heavy_told_ = false;
  int monitor_retries_ = 0;  // no picture on the monitor: once more before giving up
  player::State state_;
  double start_s_ = 0;      // where the current link was asked to start
  uint32_t started_ms_ = 0;
  uint32_t last_save_ = 0;
  uint32_t now_ = 0;
  int retries_ = 0;
  uint32_t monitor_at_ = 0;
  bool monitor_there_ = false;
  bool monitor_seen_ = false;  // monitor_there_ holds a first answer
  int monitor_gone_ = 0;       // checks in a row without it: a TV that changes its input blinks
  bool move_to_monitor_ = false;
  Worker::Alive alive_;
};

// The home page of the chosen source. It outlives the screen, so coming back is instant.
struct Home {
  std::string source;
  std::vector<media::Row> rows;
  int next_section = 0;
  bool loading = false;
  std::string error;   // the last section that failed, when nothing loaded
  int revision = 0;    // changes with every news
  int ticket = 0;
  int row = 0, column = 0;  // what was selected
};

// Everything the screens share.
class App {
 public:
  Fonts fonts;
  std::string dir;  // settings, logs, crash reports
  store::Config config;
  net::Http* http = nullptr;
  std::unique_ptr<source::Catalog> catalog;
  std::unique_ptr<store::Library> library;
  Home home;
  Worker* api = nullptr;   // browsing requests (in order)
  Worker* bulk = nullptr;  // searches in many sources, downloads of extensions
  Navigator* nav = nullptr;
  Toast* toast = nullptr;
  Playback* playback = nullptr;
  ImageCache* images = nullptr;
  bool demo = false;
  uint32_t now = 0;

  void save();
  void error(const media::Error& e);
  // The source on the home page.
  std::shared_ptr<source::Source> source() const { return catalog->find(config.source); }
  void use_source(const std::string& id);
  // Loads the home page from the start, or its next section.
  void load_home();
  void load_more_home();
  // Starts the extensions again after one was added, updated or removed, and learns their sources.
  // `done` gets what went wrong, or nothing.
  void reload_extensions(std::function<void(const std::string&)> done);
  bool reloading_extensions = false;
  // Counts up when a running search should stop: a new one, or a video that needs the memory.
  std::shared_ptr<std::atomic<int>> search_ticket = std::make_shared<std::atomic<int>>(0);

  // Where the next video goes, from the Output setting and the HDMI port ($ZEROSTREAM_OUTPUT=lcd|hdmi overrides).
  player::VideoOut video_out(bool any = false) const;
  bool monitor_connected() const;
  std::string clock(time_t t) const { return media::clock_text(t, config.clock_24h); }
  bool toggle_favorite(const media::Entry& e);
  // How far this title (or the newest episode of this show) was watched, 0..100; 0 also when finished.
  int progress(const media::Entry& e) const;
};

// Screens (screens/*.cpp).
enum class Tab { Home, Search, Library, Extensions, Settings };
std::unique_ptr<Screen> make_tab_screen(App& app, Tab tab);
std::unique_ptr<Screen> make_home_screen(App& app);
std::unique_ptr<Screen> make_search_screen(App& app);
std::unique_ptr<Screen> make_library_screen(App& app);
std::unique_ptr<Screen> make_extensions_screen(App& app);
std::unique_ptr<Screen> make_settings_screen(App& app);
std::unique_ptr<Screen> make_sources_screen(App& app);
std::unique_ptr<Screen> make_details_screen(App& app, const media::Entry& e);
std::unique_ptr<Screen> make_rows_screen(App& app, const std::string& title, std::vector<media::Row> rows);
std::unique_ptr<Screen> make_text_screen(App& app, const std::string& title, const std::string& text);
std::unique_ptr<Screen> make_player_screen(App& app);

// Opens an entry the way its kind wants: an episode plays, everything else opens its page.
void open_entry(App& app, const media::Entry& e);
// Plays it and shows the player.
void play_entry(App& app, std::vector<media::Entry> queue, int index, double start_s);
// Artwork for an entry: logos letterboxed, posters filled.
ImageRef image_of(const media::Entry& e);

// Entry point.
int run();

}  // namespace zerostream::ui
