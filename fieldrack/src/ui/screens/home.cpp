// The first page: saved configurations, a new one, and the PROFINET search.
#include <csignal>
#include <cstdlib>

#include "platform/platform.h"
#include "ui/form.h"

namespace fieldrack::ui {

using namespace sim;

namespace {

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app) : Screen(app), header_(root_, app.fonts, "FieldRack"), list_(root_, app.fonts, 0, 20, 320, 132, 22) {
    status_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(status_, platform::kScreenW - 10);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(status_, lv_font_get_line_height(app.fonts.small));
    lv_obj_set_pos(status_, 5, platform::kScreenH - 16);
  }

  void on_show() override {
    entries_ = store::list();
    refresh();
  }

  void refresh() {
    std::vector<ListView::Row> rows;
    for (const auto& e : entries_) {
      ListView::Row r;
      r.text = e.profile.name;
      r.right = e.error.empty() ? role_short(e.profile.role) : "damaged file";
      r.right_color = e.error.empty() ? 0 : color::kBad;
      r.dot = app_.runs(e) ? level_color(app_.engine->status().level) : color::kBorder;
      rows.push_back(std::move(r));
    }
    ListView::Row add;
    add.text = "+  New configuration";
    add.fg = color::kAccent;
    rows.push_back(add);
    ListView::Row find;
    find.text = "Search for PROFINET stations";
    find.fg = color::kAccent;
    rows.push_back(find);
    list_.set_rows(std::move(rows), true);
    header_.set_hint("v" FIELDRACK_VERSION "  H: help");
    lv_label_set_text(status_, app_.engine ? (app_.running.profile.name + ": " + app_.engine->status().text).c_str()
                               : entries_.empty() ? "Simulate Modbus and PROFINET devices or controllers"
                                                  : "Enter: open   N: new");
  }

  void tick(uint32_t now) override {
    if (now - last_ < 1000) return;
    last_ = now;
    if (app_.engine) refresh();
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(list_.selected());
      if (i < entries_.size()) {
        const auto& e = entries_[i];
        if (!e.error.empty()) app_.confirm("Delete this damaged file?", e.path + ": " + e.error, [e] { store::remove(e); }, true);
        else if (app_.runs(e)) app_.nav->push(make_run_screen(app_));
        else app_.nav->push(make_config_screen(app_, e));
      } else if (i == entries_.size()) {
        create();
      } else {
        app_.nav->push(make_stations_screen(app_, ""));
      }
      return true;
    }
    if (k.key == Key::Char && (k.ch == 'n' || k.ch == 'N')) return create(), true;
    if (k.key == Key::Char && (k.ch == 'h' || k.ch == 'H' || k.ch == '?')) return help(), true;
    if (k.key == Key::Esc) {
      // A scripted stress run (random keys) must not quit here.
      if (++esc_ >= 2 && !std::getenv("FIELDRACK_SCRIPT")) std::raise(SIGTERM);
      else app_.info(app_.engine ? "Press Esc again to stop and quit" : "Press Esc again to quit");
      return true;
    }
    esc_ = 0;
    return list_.handle_key(k);
  }

  void create() {
    std::vector<std::string> roles;
    for (int i = 0; i < kRoles; ++i) roles.push_back(role_name(static_cast<Role>(i)));
    app_.pick("Choose a role", roles, [this](int i) {
      store::Entry e;
      e.profile = sample(static_cast<Role>(i));
      e.profile.name = store::free_name(e.profile.name, store::list());
      if (app_.save(e)) app_.nav->push(make_config_screen(app_, e));
    });
  }

  void help() {
    app_.show_text("Help", {
        "FieldRack plays the part of a device or a",
        "controller, to test the other side.",
        "",
        "Server, slave, device: other equipment reads",
        "the signals you list, and writes to them.",
        "Client, master, controller: FieldRack reads",
        "real equipment. Writing starts switched off.",
        "",
        "Connect the Ethernet port to the equipment.",
        "RTU needs a USB to RS-485 adapter.",
        "",
        "For a PROFINET device, export the GSDML file",
        "and import it in the PLC's software.",
        "",
        "Keys: F X Z C or the arrows move, Enter",
        "opens, Esc goes back, Tab changes the page.",
        "",
        "Configurations: ~/FieldRack/configs",
        "",
        "For tests on a bench. Never use it to",
        "control a machine people work at.",
        "",
        "Unofficial. Modbus is a trademark of",
        "Schneider Electric, PROFINET of PROFIBUS",
        "Nutzerorganisation e.V. No affiliation.",
    }, false);
  }

 private:
  Header header_;
  ListView list_;
  lv_obj_t* status_;
  std::vector<store::Entry> entries_;
  uint32_t last_ = 0;
  int esc_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }

}  // namespace fieldrack::ui
