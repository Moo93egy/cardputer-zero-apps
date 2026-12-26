// The first page: the boards plugged into the USB ports.
#include <csignal>
#include <cstdlib>

#include "platform/platform.h"
#include "ui/form.h"

namespace zeroflasher::ui {

using namespace esp;

namespace {

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app) : Screen(app), header_(root_, app.fonts, "ZeroFlasher"), list_(root_, app.fonts, 0, 20, 320, 132, 22) {
    help_ = make_label(root_, app.fonts.normal, color::kText, "");
    lv_obj_set_width(help_, 300);
    lv_label_set_long_mode(help_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(help_, 10, 28);
    status_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(status_, platform::kScreenW - 10);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(status_, lv_font_get_line_height(app.fonts.small));
    lv_obj_set_pos(status_, 5, platform::kScreenH - 16);
    header_.set_hint("v" ZEROFLASHER_VERSION "  H: help");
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
      r.right = p.path.substr(p.path.rfind('/') + 1);
      r.dot = p.kind == UsbPort::Kind::Other ? color::kStopped : color::kGood;
      rows.push_back(std::move(r));
      shown += p.path + p.label + "\n";
    }
    std::string text;
    if (ports_.empty()) {
      const UsbHint h = usb_hint();
      if (!h.no_driver.empty())
        text = "The board's USB chip (" + h.no_driver + ") was found, but this system has no driver for it.\n\nInstall the system updates and restart the Zero.";
      else if (!h.host_mode)
        text = "No USB device found.\n\n1. Set the side switch to Host.\n2. Plug the ESP32 board into the USB-A or USB-C port on the left side.";
      else
        text = "No ESP32 board found.\n\nPlug it into the USB-A or USB-C port on the left side. The cable must carry data: many charging cables don't.";
    }
    shown += text;
    if (shown == shown_) return;
    shown_ = shown;
    list_.set_rows(std::move(rows), true);
    list_.set_visible(!ports_.empty());
    lv_label_set_text(help_, text.c_str());
    lv_label_set_text(status_, ports_.empty() ? "S: settings   H: help" : "Enter: connect   M: serial monitor   S: settings");
  }

  void tick(uint32_t now) override {
    if (now - last_ < 1000) return;
    last_ = now;
    search();
  }

  bool on_key(const KeyEvent& k) override {
    const auto i = static_cast<size_t>(list_.selected());
    if (k.key == Key::Esc) {
      // A scripted stress run (random keys) must not quit here.
      if (++esc_ >= 2 && !std::getenv("ZEROFLASHER_SCRIPT")) std::raise(SIGTERM);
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
      if (k.ch == 's' || k.ch == 'S') return settings(), true;
      if (k.ch == 'h' || k.ch == 'H' || k.ch == '?') return help(), true;
    }
    return list_.handle_key(k);
  }

  void settings() {
    static const std::vector<uint32_t> speeds = {115200, 230400, 460800, 921600};
    std::vector<Field> f;
    std::vector<std::string> names;
    int chosen = 0;
    for (size_t i = 0; i < speeds.size(); ++i) {
      names.push_back(std::to_string(speeds[i]));
      if (speeds[i] == app_.settings.speed) chosen = static_cast<int>(i);
    }
    f.push_back(choice_field("speed", "Writing speed", names, chosen, "Lower it when writing fails. Boards with built-in USB ignore it."));
    f.push_back(toggle_field("monitor", "Serial monitor after writing", app_.settings.monitor_after, "Shows the board's first messages"));
    f.push_back(button_field("ok", "Save"));
    app_.nav->push(std::make_unique<FormScreen>(app_, "Settings", f, [this](FormScreen& form, const std::string&) {
      app_.settings.speed = speeds[static_cast<size_t>(form.choice("speed"))];
      app_.settings.monitor_after = form.on("monitor");
      app_.settings.save();
      app_.nav->remove(&form);
    }));
  }

  void help() {
    app_.show_text("Help", {
        "ZeroFlasher writes firmware to ESP32 boards",
        "over USB, without a computer.",
        "",
        "Connect: side switch on Host, then the board",
        "in the USB-A or USB-C port on the left.",
        "",
        "Files: .bin files on the SD card, a USB",
        "drive, or copied to ~/ZeroFlasher by SSH.",
        "Complete images, single programs, Arduino,",
        "PlatformIO and ESP-IDF builds all work.",
        "The address is worked out from the file.",
        "",
        "Back up saves everything on the board to one",
        "file. Write that file to restore it.",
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
  lv_obj_t *help_, *status_;
  std::vector<UsbPort> ports_;
  std::string shown_ = "\x01";
  uint32_t last_ = 0;
  int esc_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }

}  // namespace zeroflasher::ui
