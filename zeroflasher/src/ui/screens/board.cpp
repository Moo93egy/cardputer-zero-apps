// A connected board and what can be done with it.
#include <ctime>
#include <filesystem>

#include "platform/platform.h"
#include "ui/form.h"

namespace zeroflasher::ui {

using namespace esp;

std::string board_name(const App& app) {
  const Target& t = app.board->target;
  return std::string(t.chip->name) + ", " + size_text(t.flash_size) + (app.board->mac.empty() ? "" : ", " + app.board->mac);
}

void save_flash(App& app, uint32_t offset, uint32_t size, const std::string& what) {
  app.choose_volume("Save where?", [&app, offset, size, what](const Volume& v) {
    std::error_code ec;
    const auto space = std::filesystem::space(v.mount, ec);
    if (!ec && space.available < size + (4u << 20)) return app.error("Not enough space on " + v.label + ": " + size_text(size) + " needed");
    std::string name = app.board->target.chip->name;
    for (char& c : name) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    std::string mac = app.board->mac;
    mac.erase(std::remove(mac.begin(), mac.end(), ':'), mac.end());
    char stamp[32];
    const std::time_t t = std::time(nullptr);
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d_%H%M%S", std::localtime(&t));
    std::string label;
    for (char c : what) label += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' ? c : '_';
    const std::string file = name + (mac.size() >= 6 ? "_" + mac.substr(mac.size() - 6) : "") + "_" + label + "_" + stamp + ".bin";
    const std::string path = v.dir() + "/backups/" + file;
    Board* b = app.board.get();
    app.nav->push(make_job_screen(app, "Back up", [b, offset, size, path](Progress& p) { return b->save(offset, size, path, p); }, nullptr, true,
                                  "Saved and compared: " + v.label + ", ZeroFlasher/backups/" + file));
  });
}

namespace {

class BoardScreen : public Screen {
 public:
  explicit BoardScreen(App& app) : Screen(app), header_(root_, app.fonts, ""), list_(root_, app.fonts, 0, 38, 320, 114, 19) {
    line_ = small(21);
    status_ = small(platform::kScreenH - 16);
    list_.set_rows({{"Write firmware", ""}, {"Back up the whole flash", ""}, {"Partitions", ""}, {"Serial monitor", ""}, {"Erase everything", ""}, {"Restart the board", ""}});
  }

  void on_show() override {
    if (!app_.board) return;
    const Target& t = app_.board->target;
    header_.set_title(t.chip->name);
    header_.set_hint(app_.board->usb().label);
    std::string s = size_text(t.flash_size) + " flash";
    if (t.revision > 0) s += "   revision " + std::to_string(t.revision / 100) + "." + std::to_string(t.revision % 100);
    if (!app_.board->mac.empty()) s += "   " + app_.board->mac;
    lv_label_set_text(line_, s.c_str());
    const bool e = app_.board->encrypted;
    lv_obj_set_style_text_color(status_, lv_color_hex(e || app_.board->secure_boot ? color::kWarn : color::kDim), 0);
    lv_label_set_text(status_, e ? "Encrypted flash: writing and erasing are blocked"
                              : app_.board->secure_boot ? "Secure boot: only firmware signed for it will start"
                                                        : "Enter: open   Esc: let go of the board");
  }

  void tick(uint32_t now) override {
    if (now - last_ < 1000 || app_.job || !app_.board) return;
    last_ = now;
    UsbPort again;
    if (app_.board->connected() && !find_again(app_.board->usb(), again)) {
      app_.info("The board was unplugged");
      app_.nav->pop();
    }
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key != Key::Enter) return list_.handle_key(k);
    Board* b = app_.board.get();
    switch (list_.selected()) {
      case 0: app_.with_board([this] { choose_firmware(app_); }); break;
      case 1: app_.with_board([this] { save_flash(app_, 0, app_.board->target.flash_size, "backup"); }); break;
      case 2:
        app_.with_board([this] {
          if (app_.board->target.table.empty()) app_.info("There is no partition table on this board");
          else app_.nav->push(make_partitions_screen(app_));
        });
        break;
      case 3: app_.nav->push(make_monitor_screen(app_, b->usb(), true)); break;
      case 4:
        app_.with_board([this, b] {
          app_.confirm("Erase everything on this board?", board_name(app_) + "\n\nIts program and all saved data are deleted for good. Make a backup first if you may need them.", [this, b] {
            app_.nav->push(make_job_screen(app_, "Erase", [b](Progress& p) { return b->erase_all(p); }, nullptr, true, "The whole flash is empty"));
          }, true);
        });
        break;
      default:
        b->restart();
        app_.info("The board's program is running");
    }
    return true;
  }

 private:
  lv_obj_t* small(int y) {
    lv_obj_t* l = make_label(root_, app_.fonts.small, color::kDim, "");
    lv_obj_set_width(l, platform::kScreenW - 10);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(app_.fonts.small));
    lv_obj_set_pos(l, 5, y);
    return l;
  }
  Header header_;
  ListView list_;
  lv_obj_t *line_, *status_;
  uint32_t last_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_board_screen(App& app) { return std::make_unique<BoardScreen>(app); }

}  // namespace zeroflasher::ui
