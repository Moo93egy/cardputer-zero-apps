// Small things that several screens share.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ui/app.h"
#include "ui/form.h"

namespace zerorouter::ui {

using nlohmann::json;

std::string speed_text(double bytes_per_second);  // "12.4 Mbit/s"
std::string short_speed(double bytes_per_second);  // "12.4 M"
std::string size_text(double bytes);               // "3.4 GB"
std::string new_password();                       // easy to type: "k7mp-4xwt"
Icon port_icon(const json& port);
// USB Wi-Fis that are plugged in but did not start: their lines below the ports, and what to do about them.
void add_asleep(const App& app, std::vector<ListView::Row>& rows);
void explain_asleep(App& app, size_t which);
// Shows the Wi-Fi networks around `key` and gives the chosen one: name, and whether it is open.
void choose_wifi(App& app, const Worker::Alive& alive, const std::string& key, std::function<void(std::string, bool)> chosen);
// What a port is used for: "Internet side", the network's name, or "not used".
std::string job_text(const App& app, const std::string& key);
// Takes a port away from whatever uses it.
void free_port(json& config, const std::string& key);
// Adds a network with addresses that are free, and returns its number.
int add_network(json& config, const std::string& outside_address);
// Saves what `edit` changes, says so, and closes the form. Otherwise the form says what is wrong.
void save_form(App& app, FormScreen& form, std::function<void(json&)> edit, const std::string& said = "Saved");

// A list of settings of one kind (port forwards, names...) with a form for each entry.
struct EntryKind {
  std::string title, key, empty, foot;
  std::function<ListView::Row(const json&)> row;
  std::function<std::vector<Field>(const json&)> fields;  // without the buttons; {} for a new one
  std::function<json(FormScreen&)> read;
};
std::unique_ptr<Screen> make_entries_screen(App& app, EntryKind kind);

// Changes one setting right away and says so, without a form.
void save_now(App& app, const Worker::Alive& alive, std::function<void(json&)> edit, const std::string& said = "Saved");

// A short menu: each line says how it is set now and leads one step deeper. It is asked for its lines again every second.
struct MenuLine {
  std::string text, now;  // `now` on the right
  Icon icon;
  std::function<void()> open;
};
struct Menu {
  std::string title, foot;
  std::vector<MenuLine> lines;  // none: what the menu was about is gone, and it closes
};
std::unique_ptr<Screen> make_menu_screen(App& app, std::function<Menu(const Worker::Alive&)> read);

// A screen with a list that is filled again every second.
class LiveList : public Screen {
 public:
  LiveList(App& app, const std::string& title, const std::string& hint);
  void on_show() override { load(); }
  void tick(uint32_t now) override {
    if (now - last_ >= 1000) load();
  }
  bool on_key(const KeyEvent& k) override;

 protected:
  virtual void refresh() = 0;             // ask for the newest state; ends with loaded()
  virtual void open(size_t row) = 0;      // Enter
  virtual bool letter(char c) { return (void)c, false; }  // lower case
  void loaded() { loading_ = false; }
  void foot(const std::string& text, uint32_t c = color::kDim);
  Header header_;
  ListView list_;

 private:
  void load();
  lv_obj_t* foot_;
  uint32_t last_ = 0;
  bool loading_ = false;
};

}  // namespace zerorouter::ui
