#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/files.h"
#include "core/worker.h"
#include "lvgl.h"
#include "platform/keys.h"
#include "net/session.h"
#include "store/profile.h"
#include "ui/widgets.h"

namespace zutty::ui {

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
  Worker* io = nullptr;      // slow work with files and programs
  uint32_t now = 0;
  Store store;
  std::vector<std::shared_ptr<net::Session>> sessions;  // the running ones, also those not on screen
  std::string clipboard;
  std::string last_dir;      // of the file page

  void start(std::shared_ptr<net::Session> s);          // keeps it running and shows it
  void start(const Profile& p, const std::string& saved_as = "", bool from_usb = false);
  void drop(const net::Session* s);
  void save_store();
  void remember_look(const net::Session& s);            // font, colours and speed changed while it runs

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
std::unique_ptr<Screen> make_terminal_screen(App& app, std::shared_ptr<net::Session> session);
std::unique_ptr<Screen> make_keys_screen(App& app);
// Lets the user pick a file. `wanted` says which names are shown.
std::unique_ptr<Screen> make_files_screen(App& app, const std::string& what, std::function<bool(const std::string& name)> wanted,
                                          std::function<void(const std::string& path)> chosen);
void new_session(App& app, Profile start);
void edit_session(App& app, const std::string& name);
void edit_usb(App& app);
void save_as(App& app, std::shared_ptr<net::Session> session);
std::vector<std::string> private_keys();  // file names in ~/.ssh
void terminal_size(const Profile& p, int& cols, int& rows);

int run();

}  // namespace zutty::ui
