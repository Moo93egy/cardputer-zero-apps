// The first page: saved configurations, a new one, and the PROFINET search.
#include <cctype>
#include <csignal>
#include <cstdlib>

#include "platform/platform.h"
#include "ui/form.h"

namespace fieldrack::ui {

using namespace sim;

namespace {

const char* role_help(Role r) {
  switch (r) {
    case Role::TcpServer: return "Others read and write your signals";
    case Role::TcpClient: return "Reads a server, can write to it";
    case Role::RtuSlave: return "The same over a USB to RS-485 adapter";
    case Role::RtuMaster: return "Reads slaves over RS-485";
    case Role::PnDevice: return "A PLC reads your signals and sets outputs";
    case Role::PnController: return "Plays the PLC for a real device";
  }
  return "";
}

class RoleScreen : public Screen {
 public:
  explicit RoleScreen(App& app) : Screen(app), header_(root_, app.fonts, "What should FieldRack be?"), list_(root_, app.fonts, 0, 22, 320, 131, 32), keys_(root_, app.fonts) {
    std::vector<ListView::Row> rows;
    for (int i = 0; i < kRoles; ++i) {
      const Role r = static_cast<Role>(i);
      ListView::Row row;
      row.text = role_name(r);
      row.sub = role_help(r);
      row.badge = role_badge(r);
      row.badge_color = role_color(r);
      rows.push_back(std::move(row));
    }
    list_.set_rows(std::move(rows));
    keys_.set({{"Enter", "choose"}, {"Esc", "back"}});
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key != Key::Enter) return list_.handle_key(k);
    const Role role = static_cast<Role>(list_.selected());
    app_.nav->pop();
    app_.pick("Signals to start with", {"None, I add my own", "A few examples"}, [&app = app_, role](int i) {
      store::Entry e;
      e.profile = sample(role);
      if (i == 0) e.profile.signals.clear();
      e.profile.name = store::free_name(e.profile.name, store::list());
      if (!app.save(e)) return;
      app.nav->push(make_config_screen(app, e));
      // A controller's list comes from its device's modules.
      if (i == 0 && role != Role::PnController) app.nav->push(make_signals_screen(app, e));
    });
    return true;
  }

 private:
  Header header_;
  ListView list_;
  KeyBar keys_;
};

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app) : Screen(app), header_(root_, app.fonts, "FieldRack"), list_(root_, app.fonts, 0, 22, 320, 131, 32), keys_(root_, app.fonts) {
    header_.set_hint("v" FIELDRACK_VERSION);
    keys_.set({{"Enter", "open"}, {"N", "new"}, {"P", "PROFINET search"}, {"H", "help"}});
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
      if (e.error.empty()) {
        const bool on = app_.runs(e);
        const size_t n = e.profile.signals.size();
        r.sub = on ? app_.engine->status().text : std::string(role_name(e.profile.role)) + ", " + std::to_string(n) + (n == 1 ? " signal" : " signals");
        r.badge = role_badge(e.profile.role);
        r.badge_color = role_color(e.profile.role);
        r.right = on ? LV_SYMBOL_PLAY "  running" : LV_SYMBOL_RIGHT;
        r.right_color = on ? level_color(app_.engine->status().level) : 0;
      } else {
        r.sub = "The file is damaged";
        r.icon = LV_SYMBOL_WARNING;
        r.icon_color = color::kBad;
      }
      rows.push_back(std::move(r));
    }
    ListView::Row add;
    add.text = "New configuration";
    add.sub = "Modbus or PROFINET, device or controller";
    add.icon = LV_SYMBOL_PLUS;
    add.icon_color = color::kAccent;
    rows.push_back(add);
    ListView::Row find;
    find.text = "Search for PROFINET stations";
    find.sub = "Names, IP addresses, flashing LED";
    find.icon = LV_SYMBOL_EYE_OPEN;
    find.icon_color = color::kInfo;
    rows.push_back(find);
    list_.set_rows(std::move(rows), true);
  }

  void tick(uint32_t now) override {
    if (now - last_ < 1000) return;
    last_ = now;
    if (app_.engine) refresh();
  }

  bool on_key(const KeyEvent& k) override {
    const char c = k.key == Key::Char ? static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch))) : 0;
    if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(list_.selected());
      if (i < entries_.size()) {
        const auto& e = entries_[i];
        if (!e.error.empty()) app_.confirm("Delete this damaged file?", e.path + ": " + e.error, [e] { store::remove(e); }, true);
        else app_.nav->push(make_config_screen(app_, e));
      } else if (i == entries_.size()) {
        create();
      } else {
        search();
      }
      return true;
    }
    if (c == 'n') return create(), true;
    if (c == 'p') return search(), true;
    if (c == 'h' || c == '?') return help(), true;
    if (k.key == Key::Esc) {
      // A scripted stress run (random keys) must not quit here.
      if (++esc_ >= 2 && !std::getenv("FIELDRACK_SCRIPT")) std::raise(SIGTERM);
      else app_.info(app_.engine ? "Press Esc again to stop and quit" : "Press Esc again to quit");
      return true;
    }
    esc_ = 0;
    return list_.handle_key(k);
  }

  void create() { app_.nav->push(std::make_unique<RoleScreen>(app_)); }
  void search() { app_.nav->push(make_stations_screen(app_, "")); }

  void help() {
    app_.show_text("Help", {
        "FieldRack plays the part of a device or a",
        "controller, to test the other side.",
        "",
        "Server, slave, device: other equipment reads",
        "the signals you list, and writes to them.",
        "Each signal keeps the value you type until",
        "you change it. Values can also move by",
        "themselves: edit the signal, \"By itself\".",
        "",
        "Typing a digit on a signal sets its value.",
        "Tab saves it and goes to the next one.",
        "",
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
  KeyBar keys_;
  std::vector<store::Entry> entries_;
  uint32_t last_ = 0;
  int esc_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }

}  // namespace fieldrack::ui
