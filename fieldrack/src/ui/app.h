#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/files.h"
#include "core/store.h"
#include "core/worker.h"
#include "lvgl.h"
#include "platform/keys.h"
#include "profinet/wire.h"
#include "sim/engine.h"
#include "ui/widgets.h"

namespace fieldrack::ui {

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
  std::string dir;           // logs and crash reports
  Navigator* nav = nullptr;
  Toast* toast = nullptr;
  Worker* io = nullptr;      // scans and searches
  uint32_t now = 0;

  // One configuration runs at a time. It keeps running while other pages are open.
  store::Entry running;
  std::unique_ptr<sim::Engine> engine;
  bool start(const store::Entry& e);   // shows the error when it fails
  void stop();
  bool runs(const store::Entry& e) const { return engine && running.path == e.path; }
  void pump();                         // keeps names and modules a PLC has set

  // Changes the signals of a configuration, at once also in the engine when it runs.
  // `from`: see Engine::set_signals.
  void change_signals(store::Entry& e, const std::vector<sim::Signal>& signals, const std::vector<int>& from);
  // Sets one value by hand and keeps it for the next start. "" or what is wrong.
  std::string set_value(store::Entry& e, size_t signal, double v);

  // Saves and shows an error if that fails.
  bool save(store::Entry& e);

  void info(const std::string& text);
  void error(const std::string& text);
  void confirm(const std::string& question, const std::string& detail, std::function<void()> yes, bool danger = false);
  void pick(const std::string& title, std::vector<std::string> options, std::function<void(int)> chosen, int selected = 0);
  void show_text(const std::string& title, std::vector<std::string> lines, bool mono = true);
  // Asks for one line of text. `done` returns "" when it is fine, else the error to show.
  void ask(const std::string& title, const std::string& label, const std::string& initial, const std::string& hint,
           std::function<std::string(const std::string&)> done);
  // Asks where to (SD card or a USB drive), writes the file there and says so.
  void export_file(const std::string& name, const std::string& text);
};

// Screens (screens/*.cpp).
std::unique_ptr<Screen> make_home_screen(App& app);
std::unique_ptr<Screen> make_config_screen(App& app, store::Entry e);
// The signals and their values, of the running configuration or of one at rest.
std::unique_ptr<Screen> make_signals_screen(App& app, const store::Entry& e);
// Starts a configuration after the questions it takes, then calls `then`.
void start_config(App& app, const store::Entry& e, std::function<void()> then);
// With `chosen`, Enter gives the station to it; without, it opens the station's page.
std::unique_ptr<Screen> make_stations_screen(App& app, const std::string& iface, std::function<void(const profinet::Station&)> chosen = nullptr);
// Chooses the device a controller talks to, and its modules. `done` gets the result.
void choose_device(App& app, const sim::Profile& p, std::function<void(const sim::PnStation&, const std::vector<sim::Signal>&)> done);
void edit_modules(App& app, const sim::Profile& p, std::function<void(const sim::PnStation&, const std::vector<sim::Signal>&)> done);
void scan_modbus_units(App& app, const sim::Profile& p, std::function<void(int unit)> chosen);

// One PROFINET device: its service data and what can be changed. `changed`: it has a new name or address.
// With `into`, the page reads the device's modules at once, puts them in that configuration (to control it, or to act as it) and gives it to `use`.
std::unique_ptr<Screen> make_device_screen(App& app, const std::string& iface, const profinet::Station& s, std::function<void()> changed,
                                           const sim::Profile* into = nullptr, std::function<void(const sim::Profile&)> use = nullptr);
// Looks through what a server offers and adds it to the signals.
std::unique_ptr<Screen> make_events_screen(App& app, const store::Entry& e);  // in place of the signals, for OPC AE
std::unique_ptr<Screen> make_browse_screen(App& app, const store::Entry& e);
std::string gsdml_dir();  // copies of the GSDML files in use

// "TCP", "RTU", "PN" or "UA" in the colour of the protocol.
std::string role_badge(sim::Role r);
uint32_t role_color(sim::Role r);
// True when FieldRack itself gives this signal its value.
bool simulated(sim::Role r, sim::Area a);
uint32_t level_color(sim::Status::Level l);

int run();

}  // namespace fieldrack::ui
