#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/worker.h"
#include "lvgl.h"
#include "platform/keys.h"
#include "ui/link.h"
#include "ui/widgets.h"

namespace zerorouter::ui {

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

// Everything the screens share.
class App {
 public:
  using json = nlohmann::json;
  Fonts fonts;
  std::string dir;         // log, crash reports
  Worker* work = nullptr;  // requests to the background service run on this thread
  Navigator* nav = nullptr;
  Toast* toast = nullptr;
  uint32_t now = 0;
  std::shared_ptr<Link> link;
  json status;             // the last answers of the service
  json config;

  void info(const std::string& text) { toast->show(text, Toast::Kind::Info, 2500); }
  void error(const std::string& text) { toast->show(text, Toast::Kind::Error, 4500); }
  void confirm(const std::string& question, const std::string& detail, std::function<void()> yes, bool danger = false);
  void show_text(const std::string& title, const std::string& text);  // wraps the lines

  // Asks the service in the background. `done` gets its answer; {"ok": false, "error": ...} when it can't be reached.
  void ask(const Worker::Alive& alive, json request, std::function<void(json)> done);
  // Changes the newest settings. `edit` runs on the worker thread, so it must own what it uses. `done` gets "" or
  // what is wrong.
  void change(const Worker::Alive& alive, std::function<void(json&)> edit, std::function<void(std::string)> done);
  // Fetches status and settings. `done` gets false when the service can't be reached.
  void refresh(const Worker::Alive& alive, std::function<void(bool)> done);
  // The helper that passes our port settings to NetworkManager runs in the person's session.
  void start_helper(const Worker::Alive& alive);
  bool demo = false;
  bool advanced() const { return config.is_object() && config.value("advanced", false); }
  std::string web_password;  // chosen for the person in this session, to show it to them
};

std::string wrap_text(const std::string& text, size_t width);
std::string ago(int64_t then, int64_t now);  // "3 min ago"
std::string clock_text(int64_t unix_time, const char* format);  // local time, as strftime

std::unique_ptr<Screen> make_home_screen(App& app);
std::unique_ptr<Screen> make_ports_screen(App& app);
std::unique_ptr<Screen> make_networks_screen(App& app);
std::unique_ptr<Screen> make_machines_screen(App& app);
std::unique_ptr<Screen> make_rules_screen(App& app);
std::unique_ptr<Screen> make_routes_screen(App& app);
std::unique_ptr<Screen> make_settings_screen(App& app);
std::unique_ptr<Screen> make_setup_screen(App& app);
std::unique_ptr<Screen> make_connect_screen(App& app);  // the web page: address, QR code, password
std::unique_ptr<Screen> make_traffic_screen(App& app);
std::unique_ptr<Screen> make_events_screen(App& app);
std::unique_ptr<Screen> make_remote_screen(App& app);  // access from home

int run();

}  // namespace zerorouter::ui
