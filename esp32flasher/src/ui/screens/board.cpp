// A connected board and what can be done with it.
#include <algorithm>
#include <ctime>
#include <filesystem>

#include "esp/backup.h"
#include "platform/platform.h"
#include "ui/form.h"

namespace esp32flasher::ui {

using namespace esp;

std::string board_name(const App& app) {
  const Target& t = app.board->target;
  return std::string(t.chip->name) + ", " + size_text(t.flash_size) + (app.board->mac.empty() ? "" : ", " + app.board->mac);
}

std::string chip_short(const Chip& c) {
  const std::string n = c.name;
  if (n.rfind("ESP32-", 0) == 0) return n.substr(6);
  return n.rfind("ESP", 0) == 0 ? n.substr(3) : "?";
}

uint32_t part_color(const Partition& p) {
  if (p.is_app()) return color::kAccent;
  if (p.is_ota_data()) return color::kInfo;
  return p.subtype >= 0x80 ? color::kGood : color::kData;  // files, settings
}

std::vector<FlashMap::Segment> flash_segments(const std::vector<Partition>& table) {
  std::vector<FlashMap::Segment> v;
  for (const auto& p : table) v.push_back({p.offset, p.size, part_color(p)});
  std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.offset < b.offset; });
  return v;
}

void save_flash(App& app, uint32_t offset, uint32_t size, const std::string& what) {
  app.choose_volume("Save where?", [&app, offset, size, what](const Volume& v) {
    std::error_code ec;
    const auto space = std::filesystem::space(v.mount, ec);
    if (!ec && space.available < size + (4u << 20)) return app.error("Not enough space on " + v.label + ": " + size_text(size) + " needed");
    char stamp[32];
    const std::time_t t = std::time(nullptr);
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d_%H%M%S", std::localtime(&t));
    const std::string file = esp::backup_name(*app.board->target.chip, app.board->mac, what, stamp);
    const std::string path = v.dir() + "/backups/" + file;
    Board* b = app.board.get();
    app.nav->push(make_job_screen(app, "Back up", [b, offset, size, path](Progress& p) { return b->save(offset, size, path, p); }, nullptr, true,
                                  "Saved and compared: " + v.label + ", ESP32Flasher/backups/" + file));
  });
}

namespace {

class BoardScreen : public Screen {
  static constexpr int kCount = 8;

 public:
  explicit BoardScreen(App& app) : Screen(app), hero_(make_box(root_, 0, 0, platform::kScreenW, 52, color::kPanel, 0)), map_(hero_, 54, 40, 260, 7), keys_(root_, app.fonts) {
    name_ = make_label(hero_, app.fonts.title, color::kText, "");
    lv_obj_set_pos(name_, 54, 1);
    usb_ = make_label(hero_, app.fonts.small, color::kDim, "");
    lv_obj_align(usb_, LV_ALIGN_TOP_RIGHT, -6, 6);
    line_ = make_label(hero_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(line_, 54, 22);
    empty_ = make_label(hero_, app.fonts.small, color::kText, "no partitions on this board");
    lv_obj_set_pos(empty_, 54, 36);
    lv_obj_set_width(empty_, 260);
    lv_obj_set_style_bg_color(empty_, lv_color_hex(color::kPanel), 0);
    lv_obj_set_style_bg_opa(empty_, LV_OPA_COVER, 0);
    static const struct {
      const char *icon, *text;
      uint32_t color;
    } kTiles[kCount] = {{LV_SYMBOL_UPLOAD, "Write", color::kAccent}, {LV_SYMBOL_DOWNLOAD, "Back up", color::kGood}, {LV_SYMBOL_LOOP, "Restore", color::kGood},
                        {LV_SYMBOL_LIST, "Partitions", color::kData}, {LV_SYMBOL_KEYBOARD, "Monitor", color::kInfo}, {LV_SYMBOL_TRASH, "Erase all", color::kBad},
                        {LV_SYMBOL_REFRESH, "Restart", color::kDim}, {LV_SYMBOL_SETTINGS, "Settings", color::kDim}};
    for (int i = 0; i < kCount; ++i) {
      lv_obj_t* t = make_box(root_, 5 + i % 4 * 78, 56 + i / 4 * 48, 76, 45, color::kCard, 6);
      lv_obj_set_style_border_width(t, 1, 0);
      lv_obj_align(make_label(t, app.fonts.icon_big, kTiles[i].color, kTiles[i].icon), LV_ALIGN_TOP_MID, 0, 4);
      lv_obj_align(make_label(t, app.fonts.small, color::kText, kTiles[i].text), LV_ALIGN_BOTTOM_MID, 0, -2);
      tiles_[i] = t;
    }
    select(0);
  }

  void on_show() override {
    if (!app_.board) return;
    const Target& t = app_.board->target;
    if (!chip_) chip_ = make_chip(hero_, app_.fonts, 7, 6, 40, chip_short(*t.chip), color::kAccent);
    lv_label_set_text(name_, t.chip->name);
    lv_label_set_text(usb_, app_.board->usb().label.c_str());
    std::string s = size_text(t.flash_size) + " flash";
    if (t.revision > 0) s += "   rev " + std::to_string(t.revision / 100) + "." + std::to_string(t.revision % 100);
    if (!app_.board->mac.empty()) s += "   " + app_.board->mac;
    lv_label_set_text(line_, s.c_str());
    map_.set(flash_segments(t.table), t.flash_size);
    if (t.table.empty()) lv_obj_remove_flag(empty_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(empty_, LV_OBJ_FLAG_HIDDEN);
    if (app_.board->encrypted) keys_.set_text("Encrypted flash: writing and erasing are blocked", color::kWarn);
    else if (app_.board->secure_boot) keys_.set_text("Secure boot: only firmware signed for it will start", color::kWarn);
    else keys_.set({{"Enter", "open"}, {"Arrows", "choose"}, {"Esc", "let go of the board"}});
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
    switch (k.key) {
      case Key::Esc: return app_.nav->pop(), true;
      case Key::Left: return select((sel_ + kCount - 1) % kCount), true;
      case Key::Right: return select((sel_ + 1) % kCount), true;
      case Key::Up:
      case Key::Down: return select((sel_ + kCount / 2) % kCount), true;
      case Key::Home: return select(0), true;
      case Key::End: return select(kCount - 1), true;
      case Key::Enter: return open(), true;
      default: return false;
    }
  }

 private:
  void select(int i) {
    sel_ = i;
    for (int k = 0; k < kCount; ++k) {
      lv_obj_set_style_bg_color(tiles_[k], lv_color_hex(k == i ? color::kSelect : color::kCard), 0);
      lv_obj_set_style_border_color(tiles_[k], lv_color_hex(k == i ? color::kAccent : color::kBorder), 0);
    }
  }

  void open() {
    Board* b = app_.board.get();
    switch (sel_) {
      case 0: app_.with_board([this] { choose_firmware(app_); }); break;
      case 1: app_.with_board([this] { save_flash(app_, 0, app_.board->target.flash_size, "backup"); }); break;
      case 2: app_.with_board([this] { app_.nav->push(make_restore_screen(app_)); }); break;
      case 3:
        app_.with_board([this] {
          if (app_.board->target.table.empty()) app_.info("There is no partition table on this board");
          else app_.nav->push(make_partitions_screen(app_));
        });
        break;
      case 4: app_.nav->push(make_monitor_screen(app_, b->usb(), true)); break;
      case 5:
        app_.with_board([this, b] {
          app_.confirm("Erase everything on this board?", board_name(app_) + "\n\nIts program and all saved data are deleted for good. Make a backup first if you may need them.", [this, b] {
            app_.nav->push(make_job_screen(app_, "Erase", [b](Progress& p) { return b->erase_all(p); }, nullptr, true, "The whole flash is empty. The serial monitor shows \"invalid header\" until you write firmware or restore a backup."));
          }, true);
        });
        break;
      case 7: open_settings(app_); break;
      default:
        b->restart();
        app_.info("The board's program is running");
    }
  }

  lv_obj_t* hero_;
  FlashMap map_;
  KeyBar keys_;
  lv_obj_t *name_, *usb_, *line_, *empty_, *chip_ = nullptr;
  lv_obj_t* tiles_[kCount];
  int sel_ = 0;
  uint32_t last_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_board_screen(App& app) { return std::make_unique<BoardScreen>(app); }

}  // namespace esp32flasher::ui
