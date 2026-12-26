// The partition table on the board: save, replace or erase one partition.
#include "platform/platform.h"
#include "ui/form.h"

namespace zeroflasher::ui {

using namespace esp;

namespace {

class PartitionsScreen : public Screen {
 public:
  explicit PartitionsScreen(App& app) : Screen(app), header_(root_, app.fonts, "Partitions"), list_(root_, app.fonts, 0, 20, 320, 133, 19) {
    header_.set_hint("Enter: save, write or erase");
    status_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(status_, 5, platform::kScreenH - 16);
    list_.on_change = [this](int) { status(); };
  }

  void on_show() override {
    std::vector<ListView::Row> rows;
    for (const auto& p : app_.board->target.table) {
      ListView::Row r{p.label, p.type_name() + ", " + size_text(p.size)};
      r.dot = p.is_app() ? color::kAccent : p.is_ota_data() ? color::kInfo : color::kStopped;
      rows.push_back(std::move(r));
    }
    list_.set_rows(std::move(rows), true);
    status();
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key != Key::Enter) return list_.handle_key(k);
    const auto& table = app_.board->target.table;
    const auto i = static_cast<size_t>(list_.selected());
    if (i >= table.size()) return true;
    const Partition p = table[i];
    app_.pick(p.label, {"Save to a file", "Write a file here", "Erase"}, [this, p](int c) {
      if (c == 0) return save_flash(app_, p.offset, p.size, p.label);
      if (app_.board->encrypted) return app_.error("Encrypted flash: writing and erasing are blocked");
      if (c == 1) return choose_firmware(app_, &p);
      app_.confirm("Erase \"" + p.label + "\"?", board_name(app_) + "\n\n" + (p.is_app() ? "The program in it is deleted for good." : "The data in it is deleted for good."), [this, p] {
        Board* b = app_.board.get();
        app_.nav->push(make_job_screen(app_, "Erase", [b, p](Progress& g) { return b->erase(p.offset, p.size, g); }, nullptr, true, "\"" + p.label + "\" is empty"));
      }, true);
    });
    return true;
  }

 private:
  void status() {
    const auto& table = app_.board->target.table;
    const auto i = static_cast<size_t>(list_.selected());
    if (i < table.size()) lv_label_set_text(status_, (hex(table[i].offset) + " to " + hex(table[i].offset + table[i].size - 1) + (table[i].encrypted ? "   encrypted" : "")).c_str());
  }
  Header header_;
  ListView list_;
  lv_obj_t* status_;
};

}  // namespace

std::unique_ptr<Screen> make_partitions_screen(App& app) { return std::make_unique<PartitionsScreen>(app); }

}  // namespace zeroflasher::ui
