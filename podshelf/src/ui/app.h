#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/abs.h"
#include "core/downloads.h"
#include "core/http.h"
#include "core/models.h"
#include "core/state.h"
#include "lvgl.h"
#include "platform/keys.h"
#include "platform/platform.h"
#include "player/player.h"

namespace podshelf::app {

struct Fonts {
  const lv_font_t* small = nullptr;   // 12 px
  const lv_font_t* small_bold = nullptr;  // 12 px bold (key hints)
  const lv_font_t* normal = nullptr;  // 14 px
  const lv_font_t* bold = nullptr;    // 14 px bold
  const lv_font_t* title = nullptr;   // 18 px bold
};

class App;

// One full screen. The App keeps a stack of them; only the top one is shown and gets keys.
class Screen {
 public:
  explicit Screen(App& app) : app_(app), alive_(std::make_shared<bool>(true)) {}
  virtual ~Screen();

  // Creates the widgets inside `root` (320x170, already styled).
  virtual void build(lv_obj_t* root) = 0;
  // Returns true when the key was used. Esc that is not used goes back.
  virtual bool key(const ui::KeyEvent& e) = 0;
  // Every frame while on top.
  virtual void tick() {}
  // When the screen comes back on top after the one above it closed.
  virtual void resumed() {}
  // Screens with a text field get the letters F X Z C as text, not as arrows.
  virtual bool takes_text() const { return false; }
  // The tab this screen is the root of (Tab enum), or -1. Tab roots switch tabs with Left/Right.
  virtual int tab() const { return -1; }
  // Overlays (menus) draw on top of the screen below, which stays visible.
  virtual bool overlay() const { return false; }

  lv_obj_t* root() const { return root_; }
  void set_root(lv_obj_t* r) { root_ = r; }

 protected:
  // Runs `job` on the worker thread. The function it returns runs on the UI thread afterwards,
  // but only if this screen still exists.
  void async(std::function<std::function<void()>()> job);
  // Audiobookshelf work with the saved account; the returned function runs only if this screen exists.
  void abs(std::function<std::function<void()>(AbsClient&)> job);

  App& app_;

 private:
  lv_obj_t* root_ = nullptr;
  std::shared_ptr<bool> alive_;
};

// What is playing now.
struct NowPlaying {
  bool active = false;
  PlayItem item;
  std::vector<Chapter> chapters;
  std::string abs_session;     // Audiobookshelf playback session id
  double listened = 0;         // seconds listened since the last Audiobookshelf sync
  double last_position = 0;
  uint32_t last_save_ms = 0;
  bool was_paused = false;
};

class App {
 public:
  App(platform::Platform& platform, State& state, Http& http, Player& player, Downloads& downloads, bool demo);
  ~App();

  int run();
  void quit() { quit_ = true; }

  void push(std::unique_ptr<Screen> screen);
  void pop();
  void pop_to_root();
  // Shows a root tab (Tab enum), closing every screen.
  void open_tab(int tab);

  State& state() { return state_; }
  Http& http() { return http_; }
  Player& player() { return player_; }
  Downloads& downloads() { return downloads_; }
  const Fonts& fonts() const { return fonts_; }
  bool demo() const { return demo_; }
  void toast(const std::string& text, bool error = false);
  void save_state();

  // Work on the worker thread; the returned function runs on the UI thread.
  void run_async(std::function<std::function<void()>()> job);

  // Audiobookshelf work on the worker thread with a copy of the account. New tokens are saved.
  // The job's returned function runs on the UI thread afterwards.
  void abs_async(std::function<std::function<void()>(AbsClient&)> job, std::weak_ptr<bool> alive = {});

  // Runs `fn` on the UI thread soon. Safe from any thread.
  void post_ui(std::function<void()> fn);

  // Downloads. Each checks the free space first and says what happened in a toast.
  void download_episode(const Podcast& podcast, const Episode& episode);
  // Queues every episode in `episodes` that is not downloaded yet; `what` names them in the toast.
  void download_episodes(const Podcast& podcast, const std::vector<Episode>& episodes, const std::string& what);
  // Turns auto-download on (downloading the newest few now) or off for a subscribed show.
  void set_auto_download(const Podcast& podcast, const std::vector<Episode>& episodes, bool on);
  // Fetches every subscribed feed in the background, saves it for offline use and starts the
  // auto-downloads. Runs at start and every hour; `manual` shows the result in a toast.
  void refresh_feeds(bool manual);
  bool refreshing() const { return refreshing_.load(); }
  // Changes when the saved feeds were refreshed, so the Listen tab can reload them.
  unsigned feeds_generation() const { return feeds_generation_; }

  // Playback.
  void play_podcast(const Podcast& podcast, const Episode& episode, double start = -1);
  void play_abs(const std::string& item_id, const std::string& episode_id, const std::string& title,
                const std::string& subtitle, double start = -1);
  void resume_last();
  void stop_playback();
  const NowPlaying& now() const { return now_; }
  void skip(double seconds);
  void cycle_speed();
  void change_volume(int delta);
  // Sleep timer: minutes from now, 0 turns it off, -1 means at the end of the episode or chapter.
  void cycle_sleep();
  std::string sleep_label() const;
  // Chapter at the current position, -1 when none.
  int current_chapter() const;
  void open_now_playing();

 private:
  void load_fonts();
  void handle_key(ui::KeyEvent e);
  void tick_playback();
  void save_progress(bool force);
  void finish_session(bool blocking);
  void worker_loop();
  void drain_ui_queue();
  void tick_downloads();
  void apply_auto_download(const Podcast& podcast, const Feed& feed);

  platform::Platform& platform_;
  State& state_;
  Http& http_;
  Player& player_;
  Downloads& downloads_;
  bool demo_;
  bool quit_ = false;
  Fonts fonts_;
  std::vector<std::unique_ptr<Screen>> stack_;
  lv_obj_t* toast_ = nullptr;
  uint32_t toast_until_ = 0;

  NowPlaying now_;
  int sleep_minutes_ = 0;      // 0 off, -1 end of item/chapter
  uint32_t sleep_deadline_ = 0;
  int sleep_chapter_ = -1;

  std::thread worker_;
  std::mutex mu_;
  std::condition_variable cv_;
  std::deque<std::function<void()>> jobs_;
  std::deque<std::function<void()>> ui_queue_;
  bool stopping_ = false;

  std::thread refresher_;
  std::atomic<bool> refreshing_{false};
  unsigned feeds_generation_ = 0;
  uint32_t next_refresh_ms_ = 0;
  int last_pending_ = 0;
};

}  // namespace podshelf::app
