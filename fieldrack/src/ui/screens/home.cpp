// The first page: saved configurations, a new one, and the PROFINET search.
#include <cctype>
#include <csignal>
#include <cstdlib>

#include "platform/platform.h"
#include "ui/form.h"

namespace fieldrack::ui {

using namespace sim;

namespace {

const char* protocol_help(Protocol p) {
  switch (p) {
    case Protocol::ModbusTcp: return "Over the network cable";
    case Protocol::ModbusRtu: return "Over a USB to RS-485 adapter";
    case Protocol::Profinet: return "With a Siemens PLC and others";
    case Protocol::OpcUa: return "Values for SCADA, HMI and MES software";
    case Protocol::OpcDa: return "Values, classic OPC of Windows programs";
    case Protocol::OpcAe: return "Alarms and events of Windows programs";
  }
  return "";
}

struct Side {
  const char *what, *how;
};
// The two sides of a connection in everyday words, with the standard's own words after them.
Side side(Protocol p, bool master) {
  switch (p) {
    case Protocol::ModbusTcp: return master ? Side{"Connect to a device", "The Zero reads it. Also: client, master"} : Side{"Simulate a device", "Others read the Zero. Also: server, slave"};
    case Protocol::ModbusRtu: return master ? Side{"Connect to devices", "The Zero reads them. Also: master"} : Side{"Simulate a device", "Others read the Zero. Also: slave"};
    case Protocol::Profinet: return master ? Side{"Control a device", "The Zero is the PLC. Also: IO controller"} : Side{"Simulate a device", "A PLC controls the Zero. Also: IO device"};
    case Protocol::OpcUa: return master ? Side{"Connect to a server", "The Zero reads its values. Also: client"} : Side{"Simulate a server", "Others read the Zero's values"};
    case Protocol::OpcDa: return master ? Side{"Connect to a server", "Reads a Windows computer. Also: client"} : Side{"Simulate a server", "Windows programs read the Zero's values"};
    case Protocol::OpcAe: break;  // only one side
  }
  return {"", ""};
}

void create(App& app, Role role, bool examples) {
  store::Entry e;
  e.profile = sample(role);
  if (!examples) e.profile.signals.clear();
  e.profile.name = store::free_name(e.profile.name, store::list());
  if (!app.save(e)) return;
  app.nav->push(make_config_screen(app, e));
  if (!examples && !is_master(role)) app.nav->push(make_signals_screen(app, e));
}

// A new configuration: first the protocol, then the side.
class NewScreen : public Screen {
 public:
  explicit NewScreen(App& app) : Screen(app), header_(root_, app.fonts, ""), list_(root_, app.fonts, 0, 22, 320, 131, 32), keys_(root_, app.fonts) {
    keys_.set({{"Enter", "choose"}, {"Esc", "back"}});
    refresh();
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      if (step_ == 0) return app_.nav->pop(), true;
      step_ = 0;
      refresh();
      list_.select(static_cast<int>(protocol_));
      return true;
    }
    if (k.key != Key::Enter) return list_.handle_key(k);
    if (step_ == 0) {
      protocol_ = static_cast<Protocol>(list_.selected());
      if (protocol_ == Protocol::OpcAe) return app_.nav->pop(), create(app_, Role::AeClient, false), true;
      step_ = 1;
      return refresh(), true;
    }
    const Role role = role_of(protocol_, list_.selected() == 1);
    app_.nav->pop();
    // Those two get their list from the other side: the modules, or what the server offers.
    if (role == Role::PnController || role == Role::UaClient || role == Role::DaClient) return create(app_, role, false), true;
    app_.pick("Signals to start with", {"None, I add my own", "A few examples"}, [&app = app_, role](int i) { create(app, role, i == 1); });
    return true;
  }

 private:
  void refresh() {
    std::vector<ListView::Row> rows;
    if (step_ == 0) {
      header_.set_title("New: which protocol?");
      for (int i = 0; i < kProtocols; ++i) {
        const auto p = static_cast<Protocol>(i);
        ListView::Row row;
        row.text = protocol_name(p);
        row.sub = protocol_help(p);
        row.badge = role_badge(role_of(p, false));
        row.badge_color = role_color(role_of(p, false));
        rows.push_back(std::move(row));
      }
    } else {
      header_.set_title(std::string(protocol_name(protocol_)) + ": which side?");
      for (const bool master : {false, true}) {
        const Side s = side(protocol_, master);
        ListView::Row row;
        row.text = s.what;
        row.sub = s.how;
        row.icon = master ? LV_SYMBOL_UPLOAD : LV_SYMBOL_DOWNLOAD;
        row.icon_color = role_color(role_of(protocol_, master));
        rows.push_back(std::move(row));
      }
    }
    list_.set_rows(std::move(rows));
  }

  Header header_;
  ListView list_;
  KeyBar keys_;
  int step_ = 0;
  Protocol protocol_ = Protocol::ModbusTcp;
};

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app) : Screen(app), header_(root_, app.fonts, "FieldRack"), list_(root_, app.fonts, 0, 22, 320, 131, 32), keys_(root_, app.fonts) {
    header_.set_hint("v" FIELDRACK_VERSION);
    keys_.set({{"Enter", "open"}, {"H", "help"}, {"Esc", "quit"}});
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
        r.sub = on ? app_.engine->status().text : role_name(e.profile.role) + (e.profile.role == Role::AeClient ? "" : ", " + std::to_string(n) + (n == 1 ? " signal" : " signals"));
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
    add.sub = "Modbus, PROFINET or OPC";
    add.icon = LV_SYMBOL_PLUS;
    add.icon_color = color::kAccent;
    rows.push_back(add);
    ListView::Row find;
    find.text = "Find PROFINET devices";
    find.sub = "Service data, name, IP address and more";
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

  void create() { app_.nav->push(std::make_unique<NewScreen>(app_)); }
  void search() { app_.nav->push(make_stations_screen(app_, "")); }

  void help() {
    app_.show_text("Help", {
        "FieldRack plays one side of a connection, to",
        "test the other side.",
        "",
        "Simulate a device: other equipment reads the",
        "signals you list, and writes to them. Each",
        "signal keeps the value you type until you",
        "change it. Values can also move by",
        "themselves: edit the signal, More options.",
        "",
        "Connect to a device: FieldRack reads real",
        "equipment. Writing starts switched off, W",
        "on the signals page switches it on.",
        "",
        "Typing a digit on a signal sets its value.",
        "Tab saves it and goes to the next one.",
        "",
        "The standards' own words:",
        "  Modbus device = server = slave",
        "  Modbus reader = client = master",
        "  PROFINET device = IO device",
        "  PROFINET PLC = IO controller",
        "",
        "OPC UA is the OPC of today. OPC DA (values)",
        "and OPC AE (alarms and events) are the",
        "older ones of Windows programs. They need",
        "a Windows user and password that both",
        "sides know, and TCP port 135 open.",
        "",
        "Connect the Ethernet port to the equipment.",
        "Modbus RTU needs a USB to RS-485 adapter.",
        "",
        "PROFINET: the IP address in Settings is the",
        "Zero's own. As the controller, press Start",
        "and pick the device from the list. Its",
        "GSDML file must be in ~/FieldRack or on a",
        "USB drive.",
        "",
        "The Zero can also act as a copy of a device:",
        "open the device and choose Make a copy.",
        "",
        "Find PROFINET devices searches the Ethernet",
        "port, never the Wi-Fi. Enter on one shows",
        "its service data and what can be changed.",
        "",
        "Keys: F X Z C or the arrows move, Enter",
        "opens, Esc goes back, Tab changes the page.",
        "On the first page N makes a new one and P",
        "finds PROFINET devices.",
        "",
        "Configurations: ~/FieldRack/configs",
        "",
        "For tests on a bench. Never use it to",
        "control a machine people work at.",
        "",
        "Unofficial. Modbus is a trademark of",
        "Schneider Electric, PROFINET of PROFIBUS",
        "Nutzerorganisation e.V., OPC of the OPC",
        "Foundation. No affiliation.",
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
