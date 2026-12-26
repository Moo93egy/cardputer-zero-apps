// What will be written where, before anything is changed.
#include "platform/platform.h"
#include "ui/form.h"

namespace zeroflasher::ui {

using namespace esp;

namespace {

class PlanScreen : public Screen {
 public:
  PlanScreen(App& app, Plan plan) : Screen(app), header_(root_, app.fonts, "Write firmware"), list_(root_, app.fonts, 0, 20, 320, 114, 19), plan_(std::move(plan)) {
    status_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_size(status_, platform::kScreenW - 10, 32);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(status_, 5, platform::kScreenH - 33);
    header_.set_hint("W: write");
    refresh();
    list_.select(static_cast<int>(plan_.parts.size()));  // the Write row
  }

  void refresh() {
    settle(plan_, app_.board->target);
    std::vector<ListView::Row> rows;
    for (const auto& p : plan_.parts) {
      ListView::Row r;
      r.text = hex(p.offset) + "  " + (p.image.name.empty() ? p.name : p.image.name + " " + p.image.version);
      r.right = p.image.kind_name() + ", " + size_text(p.data->size());
      r.dot = p.image.damage.empty() ? color::kGood : color::kBad;
      rows.push_back(std::move(r));
    }
    const std::string wrong = problem(plan_, app_.board->target);
    ListView::Row write{"Write to the board", ""};
    write.fg = wrong.empty() ? color::kAccent : color::kStopped;
    rows.push_back(write);
    rows.push_back({"Erase everything first", plan_.erase_all ? "yes" : "no"});
    rows.push_back({"Add another file", ""});
    list_.set_rows(std::move(rows), true);
    std::string s = wrong;
    if (wrong.empty())
      for (const auto& n : notes(plan_, app_.board->target)) s += (s.empty() ? "" : " ") + n;
    if (s.empty()) s = "This fits the board.";
    lv_label_set_text(status_, s.c_str());
    lv_obj_set_style_text_color(status_, lv_color_hex(!wrong.empty() ? color::kBad : color::kDim), 0);
  }

  void write() {
    const std::string wrong = problem(plan_, app_.board->target);
    if (!wrong.empty()) return app_.error(wrong);
    std::string detail = "To: " + board_name(app_) + "\nFile: ";
    for (size_t i = 0; i < plan_.parts.size(); ++i) detail += (i ? ", " : "") + plan_.parts[i].name;
    detail += "\n";
    for (const auto& n : notes(plan_, app_.board->target)) detail += "\n" + n;
    detail += "\nWhat is there now is replaced for good.";
    app_.confirm("Write to this board?", detail, [this] {
      Board* b = app_.board.get();
      auto plan = std::make_shared<Plan>(plan_);
      App& app = app_;
      app_.nav->remove(this);
      app_.nav->push(make_job_screen(app_, "Writing", [b, plan](Progress& p) { return b->write(*plan, p); }, [&app, b, plan](bool ok) {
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
    l.push_back("MD5: " + md5_hex(*p.data));
    for (const auto& e : m.table) l.push_back("  " + hex(e.offset) + " " + e.label + ", " + size_text(e.size) + ", " + e.type_name());
    app_.show_text("Details", l, false);
  }

  bool on_key(const KeyEvent& k) override {
    const auto i = static_cast<size_t>(list_.selected());
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Char && (k.ch == 'w' || k.ch == 'W')) return write(), true;
    if (k.key != Key::Enter) return list_.handle_key(k);
    if (i < plan_.parts.size()) edit(i);
    else if (i == plan_.parts.size()) write();
    else if (i == plan_.parts.size() + 1) plan_.erase_all = !plan_.erase_all, refresh();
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
  ListView list_;
  lv_obj_t* status_;
  Plan plan_;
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

}  // namespace zeroflasher::ui
