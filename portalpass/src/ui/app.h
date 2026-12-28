#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/worker.h"
#include "lvgl.h"
#include "platform/keys.h"
#include "portal/engine.h"
#include "store/config.h"
#include "ui/widgets.h"

namespace portalpass::ui {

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
  Fonts fonts;
  std::string dir;      // settings, log, crash reports
  std::string reports;  // ~/PortalPass
  store::Config config;
  Worker* work = nullptr;  // the engine lives on this thread
  Navigator* nav = nullptr;
  Toast* toast = nullptr;
  uint32_t now = 0;
  bool demo = false;

  portal::State state;
  bool checked = false;          // state holds a result
  std::vector<std::string> browser_log;
  portal::Values typed;          // the last values, to try again after an error
  std::string report_path;

  net::Dns dns;         // the Wi-Fi's own name servers
  std::shared_ptr<portal::Engine> engine;

  void use_demo(bool on);
  void save() { store::save(dir, config); }
  void info(const std::string& text) { toast->show(text, Toast::Kind::Info, 2500); }
  void error(const std::string& text) { toast->show(text, Toast::Kind::Error, 4500); }
  void confirm(const std::string& question, const std::string& detail, std::function<void()> yes, bool danger = false);
  void show_text(const std::string& title, std::vector<std::string> lines);
  // Writes ~/PortalPass/report-<start of the app>.txt from the current state.
  void write_report();
  store::Login* saved_login();   // for the form on screen
};

std::unique_ptr<Screen> make_main_screen(App& app);
// The portal's own form with our widgets. `error` is shown at the bottom.
std::unique_ptr<Screen> make_sign_in_screen(App& app, const std::string& error, std::function<void(portal::State)> done);
std::unique_ptr<Screen> make_settings_screen(App& app);
std::unique_ptr<Screen> make_browser_screen(App& app, std::function<void()> closed);

int run();

}  // namespace portalpass::ui
