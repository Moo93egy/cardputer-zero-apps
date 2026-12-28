// What will be written where, before anything is changed.
#include <algorithm>

#include "core/log.h"
#include "platform/platform.h"
#include "ui/form.h"

namespace esp32flasher::ui {

using namespace esp;

namespace {

class PlanScreen : public Screen {
 public:
  PlanScreen(App& app, Plan plan)
      : Screen(app), header_(root_, app.fonts, plan.restore ? "Restore" : "Check"), map_(root_, 7, 25, 306, 10), list_(root_, app.fonts, 0, 39, 320, 76, 19), keys_(root_, app.fonts), plan_(std::move(plan)) {
    header_.set_step(2);
    status_ = make_box(root_, 5, 117, 310, 33, color::kCard, 5);
    icon_ = make_label(status_, app.fonts.icon, color::kGood, LV_SYMBOL_OK);
    lv_obj_align(icon_, LV_ALIGN_LEFT_MID, 7, 0);
    text_ = make_label(status_, app.fonts.small, color::kText, "");
    lv_label_set_long_mode(text_, LV_LABEL_LONG_MODE_DOTS);
    button_ = make_box(status_, 214, 0, 96, 33, color::kAccent2, 5);
    lv_obj_set_style_border_color(button_, lv_color_white(), 0);
    lv_obj_center(make_label(button_, app.fonts.bold, 0xFFFFFF, plan.restore ? LV_SYMBOL_LOOP "  Restore" : LV_SYMBOL_UPLOAD "  Write"));
    refresh();
    const std::string wrong = problem(plan_, app_.board->target);
    if (!wrong.empty()) log::warn("refused: %s", wrong.c_str());
    on_button(wrong.empty());
  }

  void refresh() {
    const Target& t = app_.board->target;
    settle(plan_, t);
    std::vector<ListView::Row> rows;
    std::vector<FlashMap::Segment> map;
    for (const auto& p : plan_.parts) {
      const uint32_t c = p.image.kind == Kind::App || p.image.kind == Kind::Whole ? color::kAccent : p.image.kind == Kind::Data ? color::kGood : p.image.kind == Kind::Table ? color::kData : color::kInfo;
      ListView::Row r{p.image.name.empty() ? p.name : p.image.name + " " + p.image.version, p.image.kind_name() + ", " + size_text(p.data->size())};
      r.dot = p.image.damage.empty() ? c : color::kBad;
      rows.push_back(std::move(r));
      map.push_back({p.offset, p.data->size(), c});
    }
    std::sort(map.begin(), map.end(), [](const auto& a, const auto& b) { return a.offset < b.offset; });
    map_.set(map, t.flash_size);
    ListView::Row add{"Add another file", ""};
    add.icon = LV_SYMBOL_PLUS;
    ListView::Row erase{"Erase everything first", plan_.erase_all ? "yes" : "no"};
    erase.icon = LV_SYMBOL_TRASH;
    if (plan_.erase_all) erase.right_color = erase.icon_color = color::kWarn;
    if (!plan_.restore) {
      rows.push_back(erase);
      rows.push_back(add);
    }
    list_.set_rows(std::move(rows), true);

    const std::string wrong = problem(plan_, t);
    std::string s = wrong;
    if (wrong.empty())
      for (const auto& n : notes(plan_, t)) s += (s.empty() ? "" : " ") + n;
    const bool warn = wrong.empty() && !s.empty();
    if (s.empty()) s = std::string("Fits this ") + t.chip->name + (plan_.restore ? ". Everything on the board is replaced." : ". Nothing is written yet.");
    const uint32_t c = !wrong.empty() ? color::kBad : warn ? color::kWarn : color::kGood;
    lv_label_set_text(icon_, wrong.empty() && !warn ? LV_SYMBOL_OK : LV_SYMBOL_WARNING);
    lv_obj_set_style_text_color(icon_, lv_color_hex(c), 0);
    // A mistake takes the place of the button: there is nothing to write then.
    lv_obj_set_size(text_, wrong.empty() ? 180 : 276, 2 * lv_font_get_line_height(app_.fonts.small));
    lv_label_set_text(text_, s.c_str());
    lv_point_t size;
    lv_text_get_size(&size, s.c_str(), app_.fonts.small, 0, 0, 1000, LV_TEXT_FLAG_NONE);
    if (size.x < (wrong.empty() ? 180 : 276)) lv_obj_set_height(text_, lv_font_get_line_height(app_.fonts.small));
    lv_obj_align(text_, LV_ALIGN_LEFT_MID, 29, 0);
    if (wrong.empty()) lv_obj_remove_flag(button_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(button_, LV_OBJ_FLAG_HIDDEN);
    if (!wrong.empty()) on_button(false);
  }

  // The Write button is one step below the list.
  void on_button(bool b) {
    button_on_ = b;
    if (lv_obj_has_flag(button_, LV_OBJ_FLAG_HIDDEN)) keys_.set({{"Enter", plan_.restore ? "details" : "change"}, {"Esc", "back"}});
    else if (b) keys_.set({{"Enter", plan_.restore ? "restore" : "write"}, {"Arrows", "to the files"}, {"Esc", "back"}});
    else keys_.set({{"Enter", plan_.restore ? "details" : "change"}, {"W", "write"}, {"Esc", "back"}});
    list_.set_focused(!b);
    lv_obj_set_style_border_width(button_, b ? 2 : 0, 0);
    lv_obj_set_style_bg_color(button_, lv_color_hex(b ? color::kAccent2 : color::kSelect), 0);
  }

  void write() {
    const std::string wrong = problem(plan_, app_.board->target);
    if (!wrong.empty()) return app_.error(wrong);
    std::string detail = "To: " + board_name(app_) + "\nFile: ";
    for (size_t i = 0; i < plan_.parts.size(); ++i) detail += (i ? ", " : "") + plan_.parts[i].name;
    detail += "\n";
    for (const auto& n : notes(plan_, app_.board->target)) detail += "\n" + n;
    detail += "\nWhat is there now is replaced for good.";
    app_.confirm(plan_.restore ? "Restore this backup?" : "Write to this board?", detail, [this] {
      Board* b = app_.board.get();
      auto plan = std::make_shared<Plan>(plan_);
      App& app = app_;
      app_.nav->remove(this);
      app_.nav->push(make_job_screen(app_, plan->restore ? "Restoring" : "Writing", [b, plan](Progress& p) { return b->write(*plan, p); }, [&app, b, plan](bool ok) {
        if (!ok) {
          // Keep the chosen files, so a second try is one key away.
          if (b->connected()) app.nav->push(make_plan_screen(app, *plan));
        } else if (app.settings.monitor_after) {
          app.nav->push(make_monitor_screen(app, b->usb(), true));
        } else {
          b->restart();
          app.info("The board's new program is running");
        }
      }));
    }, true);
  }

  void edit(size_t i) {
    const Part& p = plan_.parts[i];
    std::vector<std::string> o{"Change the address (" + hex(p.offset) + ")", "Details", "Take this file off the list"};
    app_.pick(p.name, o, [this, i](int c) {
      if (i >= plan_.parts.size()) return;
      if (c == 0) {
        app_.ask("Address in the flash", "Address", hex(plan_.parts[i].offset), "Hexadecimal, a multiple of 0x1000", [this, i](const std::string& t) -> std::string {
          uint32_t v = 0;
          if (!parse_address(t, v)) return "Not an address. Example: 0x10000";
          if (v % kSector) return "It must be a multiple of 0x1000";
          plan_.parts[i].offset = v;
          plan_.parts[i].fixed = true;
          refresh();
          return "";
        });
      } else if (c == 1) {
        details(plan_.parts[i]);
      } else {
        plan_.parts.erase(plan_.parts.begin() + static_cast<long>(i));
        if (plan_.parts.empty()) app_.nav->remove(this);
        else refresh();
      }
    });
  }

  void details(const Part& p) {
    const Image& m = p.image;
    std::vector<std::string> l{"File: " + p.name, "Folder: " + p.path.substr(0, p.path.rfind('/')), "Contains: " + m.kind_name(),
                               "Size: " + size_text(p.data->size()) + " (" + std::to_string(p.data->size()) + " bytes)", "Address: " + hex(p.offset) + " to " + hex(p.end() - 1)};
    l.push_back(std::string("For chip: ") + (m.chip ? m.chip->name : "not stated in the file"));
    if (m.min_revision) l.push_back("Chip revision: " + std::to_string(m.min_revision / 100) + "." + std::to_string(m.min_revision % 100) + " or newer");
    if (!m.name.empty()) l.push_back("Program: " + m.name + " " + m.version);
    if (!m.built.empty()) l.push_back("Built: " + m.built);
    if (m.flash_size) l.push_back("Made for flash of: " + size_text(m.flash_size));
    l.push_back("Check: " + (m.damage.empty() ? m.chip ? std::string("not damaged") : std::string("no checksum in this file") : m.damage));
    if (m.old_hash) l.push_back("The bootloader's settings were changed by a flashing tool. That is normal.");
    l.push_back("MD5: " + md5_hex(*p.data));
    for (const auto& e : m.table) l.push_back("  " + hex(e.offset) + " " + e.label + ", " + size_text(e.size) + ", " + e.type_name());
    app_.show_text("Details", l, false);
  }

  bool on_key(const KeyEvent& k) override {
    const auto i = static_cast<size_t>(list_.selected());
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Char && (k.ch == 'w' || k.ch == 'W')) return write(), true;
    if (button_on_) {
      if (k.key == Key::Enter) return write(), true;
      if (k.key == Key::Up || k.key == Key::Left) return on_button(false), list_.select(list_.size() - 1), true;
      if (k.key == Key::Down) return on_button(false), list_.select(0), true;
      return false;
    }
    const bool can_write = !lv_obj_has_flag(button_, LV_OBJ_FLAG_HIDDEN);
    if (can_write && ((k.key == Key::Down && list_.selected() == list_.size() - 1) || (k.key == Key::Up && list_.selected() == 0))) return on_button(true), true;
    if (k.key != Key::Enter) return list_.handle_key(k);
    if (plan_.restore) details(plan_.parts[0]);
    else if (i < plan_.parts.size()) edit(i);
    else if (i == plan_.parts.size()) plan_.erase_all = !plan_.erase_all, refresh();
    else
      app_.nav->push(make_files_screen(app_, [this](const std::string& path) {
        const std::string e = path.size() > 5 && path.substr(path.size() - 5) == ".json" ? load_flasher_args(plan_, path, app_.board->target)
                                                                                         : add_file(plan_, path, app_.board->target);
        if (!e.empty()) return app_.error(e);
        app_.nav->pop();
        refresh();
      }));
    return true;
  }

 private:
  Header header_;
  FlashMap map_;
  ListView list_;
  KeyBar keys_;
  lv_obj_t *status_, *icon_, *text_, *button_;
  Plan plan_;
  bool button_on_ = false;
};

}  // namespace

std::unique_ptr<Screen> make_plan_screen(App& app, Plan plan) { return std::make_unique<PlanScreen>(app, std::move(plan)); }

void choose_firmware(App& app, const Partition* only) {
  const uint32_t at = only ? only->offset : 0;
  const bool fixed = only != nullptr;
  app.nav->push(make_files_screen(app, [&app, at, fixed](const std::string& path) {
    const Target& t = app.board->target;
    Plan plan;
    const bool build = path.size() > 5 && path.substr(path.size() - 5) == ".json";
    const std::string e = build ? load_flasher_args(plan, path, t) : add_file(plan, path, t);
    if (!e.empty()) return app.error(e);
    if (fixed) {
      if (plan.parts.size() != 1 || build) return app.error("Choose a single .bin file for one partition");
      plan.parts[0].offset = at;
      plan.parts[0].fixed = true;
    }
    const auto show = [&app](Plan p) {
      app.nav->pop();  // the file list
      app.nav->push(make_plan_screen(app, std::move(p)));
    };
    const auto more = !fixed && !build && plan.parts[0].image.kind == Kind::App ? companions(path) : std::vector<std::string>{};
    if (more.empty()) return show(std::move(plan));
    app.pick("More files found", {"Complete: with bootloader and partitions", "Only the program, keep the rest"},
             [&app, plan, more, show](int c) {
               Plan p = plan;
               if (c == 0)
                 for (const auto& m : more)
                   if (const std::string err = add_file(p, m, app.board->target); !err.empty()) return app.error(err);
               show(std::move(p));
             },
             t.table.empty() ? 0 : 1);
  }));
}

}  // namespace esp32flasher::ui
