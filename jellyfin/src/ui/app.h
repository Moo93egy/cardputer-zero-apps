#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/worker.h"
#include "lvgl.h"
#include "net/jellyfin.h"
#include "platform/keys.h"
#include "player/player.h"
#include "store/config.h"
#include "ui/rows.h"
#include "ui/widgets.h"

namespace finch::ui {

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
  void replace(std::unique_ptr<Screen> s);          // swaps the top screen
  void reset(std::unique_ptr<Screen> s);            // clears the stack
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

// Playback state shared by the player screen, the home screen ("Now playing") and the media keys.
class Playback {
 public:
  Playback(App& app, std::unique_ptr<player::Player> engine);
  ~Playback();

  // Plays queue[index]. start_ticks applies to the first item only.
  void play(std::vector<jf::Item> queue, int index, int64_t start_ticks, int audio_index = -1,
            int subtitle_index = -1);
  void stop();
  void next();
  void prev();
  void toggle_pause();
  void seek(double seconds);
  void change_volume(int delta);
  void set_tracks(int audio_index, int subtitle_index);  // restarts the current video at the same spot

  // Plays the current video again from the same spot on the other screen (LCD <-> HDMI).
  void switch_output();

  bool active() const { return active_; }
  bool is_video() const { return active_ && !current().is_audio(); }
  bool on_hdmi() const { return is_video() && out_.hdmi; }
  const jf::Item& current() const;
  int index() const { return index_; }
  int count() const { return static_cast<int>(queue_.size()); }
  const player::State& state() const { return state_; }
  const jf::PlaybackInfo& info() const { return info_; }
  bool render(uint8_t* buf, int w, int h, size_t stride);
  void tick(uint32_t now);
  bool loading() const { return loading_; }

 private:
  void start_current(int64_t start_ticks);
  void report_stop();
  int64_t position_ticks() const;

  App& app_;
  std::unique_ptr<player::Player> engine_;
  std::vector<jf::Item> queue_;
  int index_ = 0;
  bool active_ = false;
  bool loading_ = false;
  jf::PlaybackInfo info_;
  jf::StreamOptions stream_;
  player::VideoOut out_;
  bool force_lcd_ = false;  // the monitor failed or was unplugged: stay on the LCD for this queue
  player::State state_;
  uint32_t last_report_ = 0;
  uint32_t now_ = 0;
  bool reported_start_ = false;
  Worker::Alive alive_;
  int generation_ = 0;
};

// Everything the screens share.
class App {
 public:
  Fonts fonts;
  std::string dir;  // settings, logs, crash reports
  store::Config config;
  net::Http* http = nullptr;
  std::shared_ptr<jf::Client> client;
  Worker* api = nullptr;      // browsing requests (in order)
  Worker* reports = nullptr;  // playback reports, so a slow server never delays browsing
  Navigator* nav = nullptr;
  Toast* toast = nullptr;
  Playback* playback = nullptr;
  ImageCache* images = nullptr;
  bool demo = false;
  uint32_t now = 0;

  void save();
  std::shared_ptr<jf::Client> make_client(const std::string& url) const;
  void signed_in(const std::string& url, const std::string& server_name, const jf::Session& s);
  void sign_out();
  // An Unauthorized answer: the token expired or was revoked on the server.
  void session_expired();
  void error(const jf::Error& e);
  jf::StreamOptions stream_options(bool hdmi = false) const;
  // Where the next video goes, from the Output setting and the HDMI port ($FINCH_OUTPUT=lcd|hdmi overrides).
  player::VideoOut video_out() const;
  bool monitor_connected() const;
  std::string hdmi_description() const;  // "720p · sound on the monitor"
};

// Screens (screens/*.cpp).
std::unique_ptr<Screen> make_server_screen(App& app);
std::unique_ptr<Screen> make_login_screen(App& app);
std::unique_ptr<Screen> make_home_screen(App& app);
std::unique_ptr<Screen> make_settings_screen(App& app);
std::unique_ptr<Screen> make_search_screen(App& app);
std::unique_ptr<Screen> make_player_screen(App& app);

using Loader = std::function<jf::Result<jf::ItemPage>(jf::Client&, int start, int limit)>;
std::unique_ptr<Screen> make_browse_screen(App& app, const std::string& title, Loader loader);
// Movies, episodes and shows: backdrop, poster, actions, overview, seasons / more episodes.
std::unique_ptr<Screen> make_detail_screen(App& app, const jf::Item& item);
// A poster wall (libraries, collections, favorites, an artist's albums).
std::unique_ptr<Screen> make_grid_screen(App& app, const std::string& title, Loader loader, Shape shape);
std::unique_ptr<Screen> make_episodes_screen(App& app, const jf::Item& season);
std::unique_ptr<Screen> make_album_screen(App& app, const jf::Item& album);

// Opens an item the way its type wants: a folder lists its children, a video opens its details,
// audio starts playing with the rest of `siblings` queued.
void open_item(App& app, const jf::Item& item, const std::vector<jf::Item>& siblings, int index);

// Entry point.
int run();

}  // namespace finch::ui
