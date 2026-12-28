#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/files.h"
#include "core/settings.h"
#include "core/worker.h"
#include "lvgl.h"
#include "platform/keys.h"
#include "esp/board.h"
#include "ui/widgets.h"

namespace esp32flasher::ui {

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
  virtual bool wants_raw_keys() const { return false; }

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
  void remove(Screen* s);  // also when another page is already on top of it
  void replace(std::unique_ptr<Screen> s);
  void reset(std::unique_ptr<Screen> s);
  Screen* top() const { return stack_.empty() ? nullptr : stack_.back().get(); }
  size_t depth() const { return stack_.size(); }
  void apply();

 private:
  enum class Op { Push, Pop, Replace, Reset, Remove };
  struct Pending {
    Op op;
    std::unique_ptr<Screen> screen;
    Screen* which = nullptr;
  };
  void show_top();
  lv_obj_t* parent_;
  std::vector<std::unique_ptr<Screen>> stack_;
  std::vector<Pending> pending_;
};

// What the screens share: the configuration that runs, and helpers for questions and messages.
class App {
 public:
  Fonts fonts;
  std::string dir;           // settings, logs and crash reports
  Navigator* nav = nullptr;
  Toast* toast = nullptr;
  Worker* io = nullptr;      // everything that talks to a board
  uint32_t now = 0;
  Settings settings;

  std::unique_ptr<esp::Board> board;    // the board that is open. Only its job touches it while one runs.
  std::shared_ptr<esp::Progress> job;   // the running job, if any

  // Connects first when needed (the serial monitor lets go of the board), then goes on.
  void with_board(std::function<void()> then);

  void info(const std::string& text);
  void error(const std::string& text);
  void confirm(const std::string& question, const std::string& detail, std::function<void()> yes, bool danger = false);
  void pick(const std::string& title, std::vector<std::string> options, std::function<void(int)> chosen, int selected = 0);
  void show_text(const std::string& title, std::vector<std::string> lines, bool mono = true);
  // Asks for one line of text. `done` returns "" when it is fine, else the error to show.
  void ask(const std::string& title, const std::string& label, const std::string& initial, const std::string& hint,
           std::function<std::string(const std::string&)> done);
  // Asks where to save (SD card or a USB drive) and mounts the drive if needed.
  void choose_volume(const std::string& title, std::function<void(const Volume&)> chosen);
};

// Screens (screens/*.cpp).
std::unique_ptr<Screen> make_home_screen(App& app);
std::unique_ptr<Screen> make_board_screen(App& app);
std::unique_ptr<Screen> make_files_screen(App& app, std::function<void(const std::string& path)> chosen);
std::unique_ptr<Screen> make_plan_screen(App& app, esp::Plan plan);
std::unique_ptr<Screen> make_partitions_screen(App& app);
std::unique_ptr<Screen> make_restore_screen(App& app);
void open_settings(App& app);
// `restart`: start the board's program first, to see its boot messages.
std::unique_ptr<Screen> make_monitor_screen(App& app, const esp::UsbPort& port, bool restart);
// Runs a job with a progress bar. With `show_result` the end stays on screen until a key is pressed.
std::unique_ptr<Screen> make_job_screen(App& app, const std::string& title, std::function<std::string(esp::Progress&)> work,
                                        std::function<void(bool ok)> done, bool show_result = true, const std::string& result = "");
// Asks for a firmware file and opens the page to write it. `address`: for one partition only.
void choose_firmware(App& app, const esp::Partition* only = nullptr);
void save_flash(App& app, uint32_t offset, uint32_t size, const std::string& what);
std::string chip_short(const esp::Chip& c);  // "S3", "32", "8266"
uint32_t part_color(const esp::Partition& p);
std::vector<FlashMap::Segment> flash_segments(const std::vector<esp::Partition>& table);
std::string board_name(const App& app);  // "ESP32-S3, 8 MB, 34:85:..."

int run();

}  // namespace esp32flasher::ui
