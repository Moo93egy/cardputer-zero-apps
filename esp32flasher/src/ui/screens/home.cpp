// The first page: the boards plugged into the USB ports.
#include <csignal>
#include <cstdlib>

#include "platform/platform.h"
#include "ui/form.h"

namespace esp32flasher::ui {

using namespace esp;

namespace {

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app) : Screen(app), header_(root_, app.fonts, "ESP32Flasher"), list_(root_, app.fonts, 0, 26, 320, 126, 42), keys_(root_, app.fonts) {
    // Without a board: what to do, in two steps.
    guide_ = make_box(root_, 5, 26, 310, 121, color::kCard, 6);
    make_chip(guide_, app.fonts, 10, 10, 34, "?", color::kStopped);
    title_ = make_label(guide_, app.fonts.bold, color::kText, "");
    lv_obj_set_pos(title_, 54, 9);
    lv_obj_set_width(title_, 250);
    looking_ = make_label(guide_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(looking_, 54, 27);
    for (int i = 0; i < 2; ++i) {
      number_[i] = make_box(guide_, 18, 53 + i * 32, 18, 18, color::kAccent2, 9);
      lv_obj_center(make_label(number_[i], app.fonts.small, 0xFFFFFF, i ? "2" : "1"));
      step_[i] = make_label(guide_, app.fonts.small, color::kText, "");
      lv_obj_set_width(step_[i], 250);
      lv_label_set_long_mode(step_[i], LV_LABEL_LONG_MODE_WRAP);
      lv_obj_set_pos(step_[i], 54, 54 + i * 32);
    }
    header_.set_hint("v" ESP32FLASHER_VERSION);
  }

  void on_show() override {
    app_.board.reset();  // back from a board: its program starts again
    search();
  }

  void search() {
    ports_ = list_ports();
    std::vector<ListView::Row> rows;
    std::string shown;
    for (const auto& p : ports_) {
      ListView::Row r;
      r.text = p.label;
      r.icon = LV_SYMBOL_USB;
      r.icon_color = p.kind == UsbPort::Kind::Other ? color::kStopped : color::kGood;
      r.sub = p.path.substr(p.path.rfind('/') + 1) + (p.kind == UsbPort::Kind::Other ? ", may not be an ESP32" : ", ready to connect");
      r.right = LV_SYMBOL_RIGHT;
      rows.push_back(std::move(r));
      shown += p.path + p.label + "\n";
    }
    std::string title, one, two;
    if (ports_.empty()) {
      const UsbHint h = usb_hint();
      if (!h.no_driver.empty()) {
        title = "This system can't use the board";
        one = "The board's USB chip (" + h.no_driver + ") has no driver here.";
        two = "Install the system updates and restart the Zero.";
      } else {
        title = "Connect an ESP32 board";
        one = h.host_mode ? "Plug it into the USB-A or USB-C port on the left side." : "Set the switch on the left side to Host.";
        two = h.host_mode ? "Nothing happens? The cable must carry data, many charging cables don't." : "Plug the board into the USB-A or USB-C port on that side, with a data cable.";
      }
    }
    shown += title + one;
    if (shown == shown_) return;
    shown_ = shown;
    list_.set_rows(std::move(rows), true);
    list_.set_visible(!ports_.empty());
    if (ports_.empty()) lv_obj_remove_flag(guide_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(guide_, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(title_, title.c_str());
    lv_label_set_text(step_[0], one.c_str());
    lv_label_set_text(step_[1], two.c_str());
    if (ports_.empty()) keys_.set({{"S", "settings"}, {"H", "help"}, {"Esc", "quit"}});
    else keys_.set({{"Enter", "connect"}, {"M", "monitor"}, {"S", "settings"}, {"H", "help"}});
  }

  void tick(uint32_t now) override {
    if (now - last_ < 1000) return;
    last_ = now;
    lv_label_set_text(looking_, ("Looking for it" + std::string(1 + now / 1000 % 3, '.')).c_str());
    search();
  }

  bool on_key(const KeyEvent& k) override {
    const auto i = static_cast<size_t>(list_.selected());
    if (k.key == Key::Esc) {
      // A scripted stress run (random keys) must not quit here.
      if (++esc_ >= 2 && !std::getenv("ESP32FLASHER_SCRIPT")) std::raise(SIGTERM);
      else app_.info("Press Esc again to quit");
      return true;
    }
    esc_ = 0;
    if (k.key == Key::Enter && i < ports_.size()) {
      app_.board = std::make_unique<Board>(ports_[i]);
      app_.with_board([this] { app_.nav->push(make_board_screen(app_)); });
      return true;
    }
    if (k.key == Key::Char) {
      if ((k.ch == 'm' || k.ch == 'M') && i < ports_.size()) return app_.nav->push(make_monitor_screen(app_, ports_[i], false)), true;
      if (k.ch == 's' || k.ch == 'S') return open_settings(app_), true;
      if (k.ch == 'h' || k.ch == 'H' || k.ch == '?') return help(), true;
    }
    return list_.handle_key(k);
  }

  void help() {
    app_.show_text("Help", {
        "ESP32Flasher writes firmware to ESP32 boards",
        "over USB, without a computer.",
        "",
        "Connect: side switch on Host, then the board",
        "in the USB-A or USB-C port on the left.",
        "",
        "Files: .bin files on the SD card, a USB",
        "drive, or copied to ~/ESP32Flasher by SSH.",
        "Complete images, single programs, Arduino,",
        "PlatformIO and ESP-IDF builds all work.",
        "The address is worked out from the file.",
        "",
        "Back up saves everything on the board to one",
        "file. Restore puts it back, also from a USB",
        "drive. Everything is then as it was.",
        "",
        "\"Invalid header: 0xffffffff\" in the monitor",
        "means the flash is empty. That is normal",
        "after erasing: write firmware or restore.",
        "",
        "\"Waiting for download\" means the board is",
        "still in flashing mode. Unplug it and plug",
        "it in again, without holding BOOT.",
        "",
        "The board doesn't answer? Hold BOOT (IO0),",
        "press RESET, let go of BOOT, try again.",
        "",
        "Writing was interrupted? The board isn't",
        "broken. Connect and write again.",
        "",
        "Keys: F X Z C or the arrows move, Enter",
        "opens, Esc goes back.",
        "",
        "Unofficial app. ESP32 is a trademark of",
        "Espressif Systems. No affiliation.",
    }, false);
  }

 private:
  Header header_;
  ListView list_;
  KeyBar keys_;
  lv_obj_t *guide_, *title_, *looking_, *number_[2], *step_[2];
  std::vector<UsbPort> ports_;
  std::string shown_ = "\x01";
  uint32_t last_ = 0;
  int esc_ = 0;
};

}  // namespace

void open_settings(App& app) {
  static const std::vector<uint32_t> speeds = {115200, 230400, 460800, 921600};
  std::vector<Field> f;
  std::vector<std::string> names;
  int chosen = 0;
  for (size_t i = 0; i < speeds.size(); ++i) {
    names.push_back(std::to_string(speeds[i]));
    if (speeds[i] == app.settings.speed) chosen = static_cast<int>(i);
  }
  f.push_back(choice_field("speed", "Writing speed", names, chosen, "Lower it when writing fails"));
  f.push_back(toggle_field("monitor", "Open monitor", app.settings.monitor_after, "After writing, shows what the board says"));
  f.push_back(button_field("ok", "Save"));
  app.nav->push(std::make_unique<FormScreen>(app, "Settings", f, [&app](FormScreen& form, const std::string&) {
    app.settings.speed = speeds[static_cast<size_t>(form.choice("speed"))];
    app.settings.monitor_after = form.on("monitor");
    app.settings.save();
    app.nav->remove(&form);
  }));
}

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }

}  // namespace esp32flasher::ui
