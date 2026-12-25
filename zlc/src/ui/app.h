#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/worker.h"
#include "lvgl.h"
#include "media/drives.h"
#include "media/files.h"
#include "media/playlist.h"
#include "net/http.h"
#include "platform/keys.h"
#include "video/player.h"
#include "store/config.h"
#include "ui/images.h"
#include "ui/widgets.h"

namespace zlc::ui {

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
  // Screens with a text field get raw letters; others get f x z c as arrows.
  virtual bool shows_video() const { return false; }  // messages go to the top, off the subtitles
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

struct Track {
  int id = 0;
  std::string type;   // "video", "audio", "sub"
  std::string label;  // "English, AC-3 5.1"
  bool selected = false;
  bool external = false;
};

// What is playing, shared by the player page, the lists and the media keys. Everything VLC does to a playing file.
class Playback {
 public:
  Playback(App& app, std::unique_ptr<player::Player> engine);
  ~Playback();

  static constexpr double kResume = -1;
  // Plays list[index] and then the rest. `start_s` kResume: where it was left, if the settings say so.
  void play(media::ItemList list, int index, double start_s = kResume);
  void enqueue(const media::Item& item);  // after everything else
  void remove(int place);                 // from the queue
  void stop(bool closed = false);         // `closed`: waits a moment until the file is closed
  // `by_itself`: the file ended (repeat one then plays it again).
  void next(bool by_itself = false);
  void prev();
  void jump_to(int place);  // in the queue
  void toggle_pause();
  void seek(double seconds);
  void seek_to(double seconds);
  void change_volume(int delta);
  void toggle_mute();
  // Plays the current video again from the same spot on the other screen (LCD <-> HDMI).
  void switch_output();

  // Speed, 0.25 to 4.
  void set_speed(double speed);
  void step_speed(int direction, bool fine);
  double speed() const { return speed_; }
  void frame_step();
  void set_repeat(store::Repeat r);
  void cycle_repeat();
  void toggle_shuffle();
  void chapter(int delta);
  void loop_ab();
  void snapshot();
  void toggle_record();
  bool recording() const { return !record_.empty(); }

  const std::vector<Track>& tracks() const { return tracks_; }
  void select_track(const std::string& type, int id);  // 0: none
  void cycle_track(const std::string& type, int direction);
  void toggle_subtitles();
  void add_subtitle(const std::string& path);
  void lift_subtitles(bool on);  // above the bar at the bottom of the small screen
  void change_sub_delay(double by);
  void change_audio_delay(double by);
  void change_sub_size(int by);
  double sub_delay() const { return sub_delay_; }
  double audio_delay() const { return audio_delay_; }

  static const std::vector<const char*>& aspects();
  static const std::vector<const char*>& crops();
  void set_aspect(int i);
  void set_crop(int i);
  int aspect() const { return aspect_; }
  int crop() const { return crop_; }
  void set_zoom(double z);  // in steps of the power of two; 0 fits the screen
  double zoom() const { return zoom_; }
  void toggle_deinterlace();
  bool deinterlace() const { return deinterlace_; }
  void apply_audio_filters();  // after the equalizer in the settings changed

  void set_sleep(int minutes);  // 0: off; -1: at the end of this file
  int sleep_minutes_left() const;

  bool active() const { return active_; }
  // A live channel. Some name a length: that of the last pieces.
  bool live() const { return active_ && live_; }
  bool on_hdmi() const { return active_ && out_.hdmi; }
  const media::Item& current() const;
  std::string title() const;    // the song's own title when it has one
  std::string subtitle() const; // artist and album, the programme on a radio station, or the group
  int place() const { return place_; }
  // The last channel did not play, and the list goes on after it.
  bool can_skip() const { return dead_ && !active_ && place_ + 1 < count(); }
  int count() const { return static_cast<int>(order_.size()); }
  const media::Item& at(int place) const { return (*list_)[static_cast<size_t>(order_[static_cast<size_t>(place)])]; }
  const player::State& state() const { return state_; }
  std::vector<std::pair<std::string, std::string>> info();
  bool render(uint8_t* buf, int w, int h, size_t stride);
  void tick(uint32_t now);

 private:
  void start_current(double start_s);
  void restart_at(double at);  // the same file with the same choices, e.g. on the other screen
  void make_order(int first);
  void save_progress(bool finished = false);
  void read_tracks();
  void loaded();
  void say(const std::string& text);
  std::vector<std::pair<std::string, std::string>> properties() const;
  // Keeps the monitor covered as long as the output setting includes it, and follows it being plugged in and out.
  void watch_monitor();
  bool guess_live(const media::Item& item) const;

  App& app_;
  std::unique_ptr<player::Player> engine_;
  media::ItemList list_;
  std::vector<int> order_;
  int place_ = 0;
  bool active_ = false;
  player::VideoOut out_;
  bool processor_ = false;  // the hardware decoder failed on this one
  bool decoder_again_ = false;  // it had its second chance
  bool heavy_told_ = false;
  player::State state_;
  // For this file:
  bool was_loaded_ = false;
  bool live_ = false;
  bool keep_choices_ = false;
  std::vector<Track> tracks_;
  int audio_ = 0, subtitle_ = -1;
  std::vector<std::string> extra_subs_;
  double sub_delay_ = 0, audio_delay_ = 0, zoom_ = 0;
  int aspect_ = 0, crop_ = 0;
  bool deinterlace_ = false;
  std::string record_;
  std::string tag_title_, tag_artist_, tag_album_;
  int failures_ = 0;  // in a row, to not run through a whole list of dead files
  int retries_ = 0;
  bool dead_ = false;
  int monitor_retries_ = 0;  // no picture on the monitor: once more before giving up
  uint32_t opened_at_ = 0;
  // For all files:
  double speed_ = 1;
  bool muted_ = false;
  uint32_t sleep_at_ = 0;
  bool sleep_at_end_ = false;

  uint32_t last_save_ = 0;
  uint32_t last_look_ = 0;
  uint32_t now_ = 0;
  uint32_t monitor_at_ = 0;
  bool monitor_there_ = false;
  bool monitor_seen_ = false;  // monitor_there_ holds a first answer
  int monitor_gone_ = 0;       // checks in a row without it: a TV that changes its input blinks
  bool move_to_monitor_ = false;
};

// Everything the screens share.
class App {
 public:
  Fonts fonts;
  std::string dir;  // settings, logs, crash reports
  store::Config config;
  std::unique_ptr<store::Library> library;
  net::Http* http = nullptr;
  Worker* files = nullptr;  // reading folders and playlists
  Worker* web = nullptr;    // downloads
  Worker* scanner = nullptr;
  Navigator* nav = nullptr;
  Toast* toast = nullptr;
  Playback* playback = nullptr;
  ImageCache* images = nullptr;
  media::DriveWatch* drives = nullptr;
  uint32_t now = 0;
  bool quit = false;

  // The films and songs found, and whether the search still goes on.
  std::shared_ptr<const media::Library> found = std::make_shared<media::Library>();
  bool scanning = false;
  int found_generation = 0;
  void rescan();

  void save();
  void error(const std::string& text);
  void info(const std::string& text);
  // Where the next video goes, from the Output setting and the HDMI port ($ZLC_OUTPUT=lcd|hdmi overrides).
  player::VideoOut video_out(bool any = false) const;
  bool monitor_connected() const;
  bool is_sd(const std::string& path) const;
  std::string home() const;

  // Plays it and shows the player.
  void play(media::ItemList list, int index, double start_s = Playback::kResume);
  // Whatever it is: plays a file, opens a folder or a playlist.
  void open(const media::Item& item);
  std::atomic<bool> stop_scan{false};
};

ListView::Row row_of(App& app, const media::Item& item);
ImageRef image_of(const media::Item& item);
const char* icon_of(media::Kind kind);

// ---------- screens (screens/*.cpp) ----------

std::unique_ptr<Screen> make_home_screen(App& app);
std::unique_ptr<Screen> make_player_screen(App& app);

// A list of files or channels with search, categories and sorting.
struct ListSpec {
  std::string title;
  std::string folder;  // set: shows this folder, and the folders in it open in place
  std::string root;    // the folder where Esc leaves the page
  // Otherwise, the items; runs on a worker.
  std::function<std::vector<media::Item>(std::string& error)> load;
  bool from_web = false;
  bool subtitles = false;  // shows subtitle files
  bool search = false;     // starts with the search box open
  std::string start_text;  // already typed into it
  std::string empty = "Nothing here";
  std::function<void(const media::Item&)> pick;  // set: Enter hands the file over instead of playing it
};
std::unique_ptr<Screen> make_list_screen(App& app, ListSpec spec);
ListSpec playlist_spec(App& app, const media::Item& playlist);
std::unique_ptr<Screen> make_countries_screen(App& app);
std::unique_ptr<Screen> make_queue_screen(App& app);

struct Question {
  std::string title;
  std::vector<std::string> labels;  // one or two boxes
  std::vector<std::string> values;
  std::string hint;
  // Empty: done. Otherwise what is wrong with the answer.
  std::function<std::string(const std::vector<std::string>&)> answer;
};
std::unique_ptr<Screen> make_question_screen(App& app, Question q);

// Menus: rows with a value on the right that Left/Right change. Used for the settings and over the video.
struct Menu {
  struct Row {
    std::string text;
    std::string value;
    std::function<void()> enter;      // may be empty
    std::function<void(int)> change;  // Left -1, Right +1; may be empty
    bool marked = false;
  };
  std::string title;
  std::function<std::vector<Row>()> rows;  // asked again after every key
};
// Draws a menu and the ones opened from it.
class MenuView {
 public:
  MenuView(lv_obj_t* parent, const Fonts& f, int x, int y, int w, int h);
  void open(Menu m);   // on top of the others
  bool close();        // the top one; false when none is left
  void close_all();
  bool is_open() const { return !stack_.empty(); }
  bool on_key(const KeyEvent& k);
  void refresh();

 private:
  struct Level {
    Menu menu;
    int selected = 0;
  };
  lv_obj_t* box_;
  lv_obj_t* title_;
  std::unique_ptr<ListView> list_;
  std::vector<Menu::Row> rows_;
  std::vector<Level> stack_;
  int w_;
};
Menu player_menu(App& app, MenuView& view);
Menu equalizer_menu(App& app);
Menu subtitle_menu(App& app, MenuView& view);
Menu audio_menu(App& app);
Menu info_menu(App& app);
std::unique_ptr<Screen> make_settings_screen(App& app);
std::unique_ptr<Screen> make_help_screen(App& app);
std::unique_ptr<Screen> make_time_screen(App& app);

// Entry point.
int run(const std::vector<std::string>& files);

}  // namespace zlc::ui
