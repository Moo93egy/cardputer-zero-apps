// The backups on the SD card and on USB drives, to put one back on the board.
#include "esp/backup.h"
#include "platform/platform.h"
#include "ui/form.h"

namespace esp32flasher::ui {

using namespace esp;

namespace {

class RestoreScreen : public Screen {
 public:
  explicit RestoreScreen(App& app) : Screen(app), header_(root_, app.fonts, "Restore a backup"), list_(root_, app.fonts, 0, 23, 320, 128, 32), keys_(root_, app.fonts) {
    header_.set_step(1);
    keys_.set({{"Enter", "choose"}, {"Esc", "back"}});
    search(false);
  }

  // A drive that is plugged in meanwhile appears by itself.
  void tick(uint32_t now) override {
    if (now - last_ < 2000 || app_.nav->top() != this) return;
    last_ = now;
    search(true);
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key != Key::Enter) return list_.handle_key(k);
    const auto i = static_cast<size_t>(list_.selected());
    if (i < backups_.size()) return use(backups_[i].path), true;
    if (i < backups_.size() + drives_.size()) {
      if (const std::string e = mount_volume(drives_[i - backups_.size()]); !e.empty()) return app_.error(e), true;
      const size_t before = backups_.size();
      search(false);
      if (backups_.size() == before) app_.info("No ESP32Flasher backups on this drive");
      return true;
    }
    app_.nav->push(make_files_screen(app_, [this](const std::string& path) { use(path); }));
    return true;
  }

 private:
  void search(bool only_changes) {
    const auto volumes = list_volumes(home_dir());
    std::string seen;
    for (const auto& v : volumes) seen += v.device + "\t" + v.mount + "\n";
    if (only_changes && seen == seen_) return;
    seen_ = seen;
    const Target& t = app_.board->target;
    backups_ = find_backups(volumes, t, app_.board->mac);
    drives_.clear();
    for (const auto& v : volumes)
      if (v.removable && v.mount.empty()) drives_.push_back(v);

    std::vector<ListView::Row> rows;
    for (const auto& b : backups_) {
      ListView::Row r{b.time, ""};
      r.icon = b.place.rfind("SD card", 0) == 0 ? LV_SYMBOL_SD_CARD : LV_SYMBOL_DRIVE;
      r.sub = b.place + ", " + size_text(b.size);
      if (b.blank) r.right = "empty", r.dim = true;
      else if (b.chip != t.chip) r.right = b.chip ? b.chip->name : "other chip", r.dim = true;
      else if (b.size > t.flash_size) r.right = "too large", r.dim = true;
      else if (b.same_board(app_.board->mac)) r.right = "this board", r.right_color = r.icon_color = color::kGood;
      else r.right = "another " + std::string(t.chip->name), r.icon_color = color::kAccent;
      rows.push_back(std::move(r));
    }
    for (const auto& v : drives_) {
      ListView::Row r{v.label, LV_SYMBOL_RIGHT};
      r.icon = LV_SYMBOL_USB;
      r.icon_color = color::kInfo;
      r.sub = "look for backups on it";
      rows.push_back(std::move(r));
    }
    ListView::Row other{"Choose another file", LV_SYMBOL_RIGHT};
    other.icon = LV_SYMBOL_DIRECTORY;
    other.icon_color = color::kInfo;
    other.sub = backups_.empty() ? "no backups found here, plug in the USB drive" : "from any folder or a USB drive";
    rows.push_back(std::move(other));
    list_.set_rows(std::move(rows), only_changes);
  }

  void use(const std::string& path) {
    Plan plan;
    if (const std::string e = load_backup(plan, path, app_.board->target); !e.empty()) return app_.error(e);
    // The check page comes on top of the board's page, so Esc and a second try lead there.
    if (app_.nav->top() != this) app_.nav->pop();
    app_.nav->remove(this);
    app_.nav->push(make_plan_screen(app_, std::move(plan)));
  }

  Header header_;
  ListView list_;
  KeyBar keys_;
  std::vector<Backup> backups_;
  std::vector<Volume> drives_;  // not opened yet
  std::string seen_;
  uint32_t last_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_restore_screen(App& app) { return std::make_unique<RestoreScreen>(app); }

}  // namespace esp32flasher::ui
