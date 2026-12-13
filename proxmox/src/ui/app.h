#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/worker.h"
#include "lvgl.h"
#include "platform/keys.h"
#include "pve/client.h"
#include "store/config.h"
#include "ui/widgets.h"

namespace proxzero::ui {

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
  // The console takes every key (Esc, Tab, Ctrl+letters go to the server).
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

// Follows the tasks the app started (start, backup, snapshot, ...) and says when they end.
class TaskWatcher {
 public:
  explicit TaskWatcher(App& app) : app_(app), alive_(Worker::make_alive()) {}
  ~TaskWatcher() { *alive_ = false; }
  void watch(const std::string& upid, const std::string& label, std::function<void(const pve::Task&)> done = {});
  void tick(uint32_t now);
  // Bumped when a task ends: screens refresh when it changes.
  int generation() const { return generation_; }
  int running() const { return static_cast<int>(items_.size()); }

 private:
  struct Item {
    std::string upid, node, label;
    std::function<void(const pve::Task&)> done;
    bool asking = false;
  };
  App& app_;
  std::vector<Item> items_;
  uint32_t next_ = 0;
  int generation_ = 0;
  Worker::Alive alive_;
};

// Everything the screens share.
class App {
 public:
  Fonts fonts;
  std::string dir;  // settings, logs, crash reports
  store::Config config;
  net::Http* http = nullptr;
  std::shared_ptr<pve::Client> client;  // the server signed in to
  std::vector<pve::Resource> resources;  // the last /cluster/resources
  uint32_t resources_at = 0;
  Worker* api = nullptr;   // requests the person waits for (in order)
  Worker* poll = nullptr;  // background refreshes and task polling
  Navigator* nav = nullptr;
  Toast* toast = nullptr;
  TaskWatcher* tasks = nullptr;
  bool demo = false;
  uint32_t now = 0;

  void save();
  // Saves the client's ticket and certificate pin into the config.
  void remember_session();
  void connect(const store::Server& s);
  void signed_in();
  void disconnect();
  void error(const pve::Error& e);
  void info(const std::string& text);

  // Asks first (when confirm_actions is on or `always`), then runs `work`, which starts a task;
  // the TaskWatcher reports its end. `after` runs on the UI thread when the task ends.
  void run_task(const std::string& label, std::function<pve::Result<std::string>()> work,
                const std::string& question = "", bool always_ask = false, std::function<void()> after = {});
  void confirm(const std::string& question, const std::string& detail, std::function<void()> yes, bool danger = false);
  void pick(const std::string& title, std::vector<std::string> options, std::function<void(int)> chosen, int selected = 0);
  void show_text(const std::string& title, std::vector<std::string> lines, bool mono = true);

  // Nodes known from the last resources list (online first).
  std::vector<std::string> nodes(bool online_only) const;
  const pve::Resource* guest(int vmid) const;
};

// Screens (screens/*.cpp).
std::unique_ptr<Screen> make_servers_screen(App& app);
std::unique_ptr<Screen> make_server_form(App& app, const store::Server* existing);
std::unique_ptr<Screen> make_connect_screen(App& app, const store::Server& server);
std::unique_ptr<Screen> make_settings_screen(App& app);
std::unique_ptr<Screen> make_home_screen(App& app);
std::unique_ptr<Screen> make_guest_screen(App& app, const pve::Resource& guest);
std::unique_ptr<Screen> make_node_screen(App& app, const std::string& node);
std::unique_ptr<Screen> make_graph_screen(App& app, const std::string& path, const std::string& title, bool is_node);
std::unique_ptr<Screen> make_tasks_screen(App& app, const std::string& node, int vmid, const std::string& title);
std::unique_ptr<Screen> make_task_log_screen(App& app, const pve::Task& task);
std::unique_ptr<Screen> make_snapshots_screen(App& app, const pve::Resource& guest);
std::unique_ptr<Screen> make_backups_screen(App& app, const pve::Resource& guest);
std::unique_ptr<Screen> make_storage_screen(App& app, const std::string& node, const std::string& storage);
std::unique_ptr<Screen> make_services_screen(App& app, const std::string& node);
std::unique_ptr<Screen> make_updates_screen(App& app, const std::string& node);
std::unique_ptr<Screen> make_log_screen(App& app, const std::string& node);  // node empty: cluster log
std::unique_ptr<Screen> make_config_screen(App& app, const pve::Resource& guest);
std::unique_ptr<Screen> make_terminal_screen(App& app, const std::string& path, const std::string& title);
std::unique_ptr<Screen> make_vnc_screen(App& app, const std::string& path, const std::string& title);

// Colour of a status dot.
uint32_t status_color(const std::string& status, bool is_template = false, const std::string& lock = "");
std::string guest_label(const pve::Resource& g);  // "100 home-assistant"

int run();

}  // namespace proxzero::ui
