#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "cap/capture.h"
#include "cap/filter.h"
#include "cap/packets.h"
#include "cap/system.h"
#include "cap/tap.h"
#include "core/worker.h"
#include "lvgl.h"
#include "platform/keys.h"
#include "store/config.h"
#include "ui/widgets.h"

namespace zeroshark::ui {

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
  void replace(std::unique_ptr<Screen> s);
  void reset(std::unique_ptr<Screen> s);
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

// Everything the screens share: the capture, the packets kept, the display filter, statistics.
class App {
 public:
  Fonts fonts;
  std::string dir;   // settings, logs, crash reports
  std::string home;  // the person's home folder (SD card captures go to home/Captures)
  store::Config config;
  Navigator* nav = nullptr;
  Toast* toast = nullptr;
  Worker* io = nullptr;  // file saving, mounting
  uint32_t now = 0;

  cap::Capture capture;
  cap::Tap tap;                      // network tap: two ports bridged, captured on the bridge
  bool tap_capture = false;          // the capture runs on the tap's bridge
  cap::PacketStore packets;
  cap::Stats stats;
  cap::Filter display;               // display filter
  std::vector<uint64_t> shown;       // numbers of the packets that pass the display filter
  bool from_file = false;            // packets come from a saved file
  std::string source;                // "eth0", or the file name
  int64_t first_ts_us = 0;           // time of packet 1 (relative times)
  int generation = 0;                // bumped when packets arrive or the filter changes

  // Takes new packets from the capture (call every frame).
  void pump();
  std::string start_capture();   // "" or an error (also shown)
  // Captures on the running tap's bridge (both directions between the two ports).
  std::string start_tap_capture();
  // Stops the capture on the tap (if any), then the tap; the ports go back as they were.
  void stop_tap();
  void stop_capture();
  std::string open_file(const std::string& path);
  bool set_display_filter(const std::string& expr, std::string& error);
  const cap::Packet* packet(uint64_t number) const;

  // Where captures are saved now (falls back to the SD card when the chosen drive is gone).
  cap::Volume save_volume() const;
  std::vector<cap::Volume> volumes() const;

  void save();
  // Applies config.theme_choice to the colours and the screen background.
  void apply_theme();
  void info(const std::string& text);
  void error(const std::string& text);
  void confirm(const std::string& question, const std::string& detail, std::function<void()> yes, bool danger = false);
  void pick(const std::string& title, std::vector<std::string> options, std::function<void(int)> chosen, int selected = 0);
  void show_text(const std::string& title, std::vector<std::string> lines, bool mono = true);
  // Asks for a filter. `presets` are shown under the field; Enter calls `done` with the text.
  // `check` returns "" when the text is fine, else the error to show.
  void ask_filter(const std::string& title, const std::string& initial, std::vector<std::string> presets,
                  std::function<std::string(const std::string&)> check, std::function<void(const std::string&)> done);

  // Time column text for a packet, as chosen in Settings.
  std::string time_text(const cap::Packet& p, const cap::Packet* previous) const;

 private:
  std::string last_reported_;
  uint32_t last_guard_ = 0;
  std::string start_on(const std::string& iface, const std::string& label, bool promiscuous);
};

// Screens (screens/*.cpp).
std::unique_ptr<Screen> make_start_screen(App& app);
std::unique_ptr<Screen> make_interfaces_screen(App& app);
std::unique_ptr<Screen> make_storage_screen(App& app);
std::unique_ptr<Screen> make_settings_screen(App& app);
std::unique_ptr<Screen> make_capture_screen(App& app);
std::unique_ptr<Screen> make_detail_screen(App& app, uint64_t number);
std::unique_ptr<Screen> make_stats_screen(App& app);
std::unique_ptr<Screen> make_files_screen(App& app);
std::unique_ptr<Screen> make_tap_screen(App& app);
// Follow stream: opens the conversation `p` belongs to (or says why it cannot).
void follow_packet(App& app, const cap::Packet& p);
std::unique_ptr<Screen> make_filter_screen(App& app, const std::string& title, const std::string& initial,
                                           std::vector<std::string> presets,
                                           std::function<std::string(const std::string&)> check,
                                           std::function<void(const std::string&)> done);

// Saves the packets (all, or only the displayed ones) to a .pcap on the chosen volume.
void save_packets(App& app, bool displayed_only);

int run();

}  // namespace zeroshark::ui
