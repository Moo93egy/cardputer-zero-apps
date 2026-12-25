// One configuration: its settings, its signals, and the button that starts it.
#include <algorithm>
#include <cctype>
#include <cmath>

#include "modbus/serial.h"
#include "net/net.h"
#include "platform/platform.h"
#include "profinet/gsdml.h"
#include "ui/form.h"

namespace fieldrack::ui {

using namespace sim;

namespace {

std::string number(double v) {
  char b[32];
  snprintf(b, sizeof b, "%.10g", v);
  return b;
}

lv_obj_t* status_line(lv_obj_t* root, App& app) {
  lv_obj_t* l = make_label(root, app.fonts.small, color::kDim, "");
  lv_obj_set_width(l, platform::kScreenW - 10);
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_height(l, lv_font_get_line_height(app.fonts.small));
  lv_obj_set_pos(l, 5, platform::kScreenH - 16);
  return l;
}

char lower(const KeyEvent& k) { return k.key == Key::Char ? static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch))) : 0; }

// ---------- one signal ----------

const Area kModbusAreas[] = {Area::Coil, Area::Discrete, Area::Holding, Area::InputReg};
const Area kPnAreas[] = {Area::PnInput, Area::PnOutput};

using SignalDone = std::function<void(const Signal&)>;

std::unique_ptr<Screen> make_signal_form(App& app, const Profile& p, const Signal& s, const std::string& title, SignalDone done) {
  const bool modbus = is_modbus(p.role), one_based = modbus && p.one_based;
  std::vector<std::string> areas, types, orders, waves;
  int area = 0;
  const Area* list = modbus ? kModbusAreas : kPnAreas;
  for (int i = 0; i < (modbus ? 4 : 2); ++i) {
    areas.push_back(area_name(list[i]));
    if (list[i] == s.area) area = i;
  }
  for (int i = 0; i < kTypes; ++i) types.push_back(type_name(static_cast<Type>(i)));
  for (int i = 0; i < kOrders; ++i) orders.push_back(order_name(static_cast<Order>(i)));
  for (int i = 0; i < kWaves; ++i) waves.push_back(wave_name(static_cast<Wave>(i)));
  // The person can't make the other side's values move.
  const bool master = is_master(p.role);

  auto form_ptr = std::make_shared<FormScreen*>(nullptr);
  const auto area_now = [form_ptr, list] { return list[(*form_ptr)->choice("area")]; };
  const auto type_now = [form_ptr, area_now] { return is_bit_table(area_now()) ? Type::Bool : static_cast<Type>((*form_ptr)->choice("type")); };
  const auto writable = [area_now, master] {
    const Area a = area_now();
    return master ? a == Area::Coil || a == Area::Holding || a == Area::PnOutput : a != Area::PnOutput;
  };
  const auto moving = [form_ptr, writable] { return writable() && (*form_ptr)->choice("wave") != 0; };

  std::vector<Field> f;
  f.push_back(text_field("name", "Name", s.name));
  f.push_back(choice_field("area", modbus ? "Table" : "Direction", areas, area, modbus ? "" : "Seen from the PLC: inputs come from the device"));
  if (!modbus) f.push_back(text_field("slot", "Slot", std::to_string(s.slot), "1 to 16"));
  f.push_back(text_field("address", modbus ? "Address" : "Byte", std::to_string(s.address + (one_based ? 1 : 0)),
                         modbus ? (one_based ? "1 is the first one (40001 in the holding table)" : "0 is the first one, as in the protocol") : "Position in the slot, from 0"));
  f.push_back(choice_field("type", "Type", types, static_cast<int>(s.type)));
  f.back().visible = [area_now] { return !is_bit_table(area_now()); };
  f.push_back(text_field("bit", "Bit", std::to_string(s.bit), modbus ? "0 to 15" : "0 to 7"));
  f.back().visible = [type_now, area_now] { return type_now() == Type::Bool && !is_bit_table(area_now()); };
  f.push_back(choice_field("order", "Byte order", orders, static_cast<int>(s.order), "ABCD: high byte first. CDAB: words swapped"));
  f.back().visible = [type_now] { return type_bytes(type_now()) >= 2; };
  f.push_back(choice_field("wave", "Changes", waves, static_cast<int>(s.wave), "How the value moves by itself"));
  f.back().visible = writable;
  f.push_back(text_field("value", "Start value", number(s.value)));
  f.back().visible = [writable, form_ptr] { return writable() && (*form_ptr)->choice("wave") == 0; };
  f.push_back(text_field("min", "From", number(s.min)));
  f.back().visible = [moving, type_now] { return moving() && type_now() != Type::Bool; };
  f.push_back(text_field("max", "To", number(s.max)));
  f.back().visible = [moving, type_now] { return moving() && type_now() != Type::Bool; };
  f.push_back(text_field("period", "Period (s)", number(s.period_s), "One full turn; Counter and Random: time per step"));
  f.back().visible = moving;
  f.push_back(text_field("scale", "Scale", number(s.scale), "0.1: the raw value 235 is shown as 23.5"));
  f.back().visible = [type_now] { return type_now() != Type::Bool; };
  f.push_back(text_field("unit", "Unit", s.unit));
  f.back().visible = [type_now] { return type_now() != Type::Bool; };
  f.push_back(button_field("ok", "Save signal"));
  auto form = std::make_unique<FormScreen>(app, title, std::vector<Field>{}, nullptr);
  // The rows ask the form which rows to show, so it gets them after it exists.
  *form_ptr = form.get();
  form->set_fields(std::move(f), [&app, s, one_based, modbus, area_now, type_now, done](FormScreen& form, const std::string&) {
    Signal n = s;
    double v = 0;
    const auto num = [&](const char* id, double& out) { return parse_value(form.value(id), v) ? (out = v, true) : false; };
    const auto integer = [&](const char* id, int& out) { return parse_value(form.value(id), v) && v == std::floor(v) && std::fabs(v) < 1e6 ? (out = static_cast<int>(v), true) : false; };
    n.name = form.value("name");
    n.area = area_now();
    n.type = type_now();
    n.order = static_cast<Order>(form.choice("order"));
    n.wave = static_cast<Wave>(form.choice("wave"));
    n.unit = form.value("unit");
    if (n.name.empty()) return form.set_status("The signal needs a name", true);
    if (!modbus && !integer("slot", n.slot)) return form.set_status("The slot isn't a number", true);
    if (!integer("address", n.address)) return form.set_status("The address isn't a number", true);
    if (one_based) --n.address;
    if (!integer("bit", n.bit) || !num("value", n.value) || !num("min", n.min) || !num("max", n.max) || !num("period", n.period_s) || !num("scale", n.scale))
      return form.set_status("One of the values isn't a number", true);
    if (is_bit_table(n.area)) n.bit = 0;
    if (const std::string e = check(n); !e.empty()) return form.set_status(e, true);
    app.nav->pop();
    done(n);
  });
  return form;
}

// ---------- the signal list ----------

class SignalsScreen : public Screen {
 public:
  using Done = std::function<void(const std::vector<Signal>&)>;
  SignalsScreen(App& app, const Profile& p, Done done)
      : Screen(app), header_(root_, app.fonts, "Signals"), list_(root_, app.fonts, 0, 20, 320, 132, 19), p_(p), done_(std::move(done)) {
    status_ = status_line(root_, app);
    lv_label_set_text(status_, "N new  U copy  D delete  I import  E export CSV");
    list_.set_empty_text("No signals yet. N adds one.");
    refresh();
  }

  void refresh() {
    std::vector<ListView::Row> rows;
    for (const auto& s : p_.signals) {
      ListView::Row r;
      r.text = s.name;
      r.right = address_text(s, p_.one_based) + "  " + type_name(is_bit_table(s.area) ? Type::Bool : s.type);
      rows.push_back(std::move(r));
    }
    list_.set_rows(std::move(rows), true);
    header_.set_hint(std::to_string(p_.signals.size()) + "  Enter: edit");
  }

  // A free address after this signal, in the same table.
  Signal next_to(Signal s) const {
    const auto taken = [&](const Signal& n) {
      return std::any_of(p_.signals.begin(), p_.signals.end(), [&](const Signal& o) {
        if (o.area != n.area || (!is_modbus(n.area) && o.slot != n.slot)) return false;
        const auto size = [](const Signal& x) { return is_modbus(x.area) ? registers(x) : wire_bytes(x); };
        const bool overlap = n.address < o.address + size(o) && o.address < n.address + size(n);
        return overlap && !(n.type == Type::Bool && o.type == Type::Bool && !is_bit_table(n.area) && n.bit != o.bit);
      });
    };
    for (int guard = 0; guard < 70000 && taken(s); ++guard) {
      const int bits = is_modbus(s.area) ? 16 : 8;
      if (s.type == Type::Bool && !is_bit_table(s.area) && s.bit + 1 < bits) ++s.bit;
      else ++s.address, s.bit = 0;
    }
    return s;
  }

  void changed() {
    done_(p_.signals);
    refresh();
  }

  void add(const Signal& from, const std::string& title) {
    app_.nav->push(make_signal_form(app_, p_, next_to(from), title, [this](const Signal& s) {
      p_.signals.push_back(s);
      changed();
      list_.select(static_cast<int>(p_.signals.size()) - 1);
    }));
  }

  bool on_key(const KeyEvent& k) override {
    const auto i = static_cast<size_t>(list_.selected());
    const bool any = i < p_.signals.size();
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Enter && any) {
      app_.nav->push(make_signal_form(app_, p_, p_.signals[i], "Edit signal", [this, i](const Signal& s) {
        p_.signals[i] = s;
        changed();
      }));
      return true;
    }
    const char c = lower(k);
    if (c == 'n' || (k.key == Key::Enter && !any)) {
      Signal s;
      s.name = "Signal " + std::to_string(p_.signals.size() + 1);
      if (!is_modbus(p_.role)) s.area = p_.role == Role::PnDevice ? Area::PnInput : Area::PnOutput, s.type = Type::U8;
      add(s, "New signal");
      return true;
    }
    if (c == 'u' && any) return add(p_.signals[i], "Copy of " + p_.signals[i].name), true;
    if ((c == 'd' || k.key == Key::Delete || k.key == Key::Backspace) && any) {
      app_.confirm("Delete \"" + p_.signals[i].name + "\"?", "", [this, i] {
        p_.signals.erase(p_.signals.begin() + static_cast<long>(i));
        changed();
      });
      return true;
    }
    if (c == 'e') return app_.export_file(file_name(), to_csv(p_.signals)), true;
    if (c == 'i') return import(), true;
    return list_.handle_key(k);
  }

  std::string file_name() const {
    std::string n;
    for (const char c : p_.name) n += isalnum(static_cast<unsigned char>(c)) ? c : '_';
    return n + "_signals.csv";
  }

  void import() {
    const auto files = find_files(".csv");
    if (files.empty()) return app_.error("No .csv file on the SD card (~/FieldRack) or a USB drive");
    std::vector<std::string> names;
    for (const auto& f : files) names.push_back(f.name + "  (" + f.where + ")");
    app_.pick("Import a signal list", names, [this, files](int i) {
      std::string text, e;
      std::vector<Signal> s;
      if (!read_file(files[static_cast<size_t>(i)].path, text, 4u << 20)) return app_.error("The file can't be read");
      if (!from_csv(text, s, e)) return app_.error(e);
      Profile n = p_;
      n.signals = s;
      for (const auto& x : s) {
        if (is_modbus(x.area) != is_modbus(p_.role)) return app_.error(x.name + ": the address type doesn't fit this role");
        if (const std::string bad = check(x); !bad.empty()) return app_.error(x.name + ": " + bad);
      }
      app_.confirm("Replace the list with " + std::to_string(s.size()) + " signals?", "The " + std::to_string(p_.signals.size()) + " signals here now are removed.", [this, s] {
        p_.signals = s;
        changed();
      });
    });
  }

 private:
  Header header_;
  ListView list_;
  lv_obj_t* status_;
  Profile p_;
  Done done_;
};

// ---------- settings ----------

const int kBauds[] = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400};

bool parse_subnet(const std::string& text, std::string& ip, int& prefix) {
  const size_t slash = text.find('/');
  uint32_t v = 0;
  if (!parse_ip(text.substr(0, slash), v)) return false;
  ip = ip_text(v);
  if (slash != std::string::npos) {
    double d = 0;
    if (!parse_value(text.substr(slash + 1), d)) return false;
    prefix = static_cast<int>(d);
  }
  return true;
}

std::unique_ptr<Screen> make_settings_form(App& app, const Profile& p, std::function<void(const Profile&)> done) {
  std::vector<Field> f;
  auto form_ptr = std::make_shared<FormScreen*>(nullptr);
  auto ports = std::make_shared<std::vector<std::string>>();  // what the port and serial choices stand for
  const bool pn = !is_modbus(p.role), net = uses_network(p.role), master = is_master(p.role);
  std::vector<std::string> names;
  int chosen = 0;
  const auto option = [&](const std::string& value, const std::string& label, const std::string& now) {
    if (value == now) chosen = static_cast<int>(names.size());
    ports->push_back(value);
    names.push_back(label);
  };
  auto wired = std::make_shared<std::vector<bool>>();
  if (net) {
    option("", "Ethernet port", p.iface);
    wired->push_back(true);
    for (const auto& i : net::interfaces()) {
      if (pn && i.kind == net::Interface::Kind::Wifi) continue;
      option(i.name, i.name + " (" + i.label() + ")", p.iface);
      wired->push_back(i.kind == net::Interface::Kind::Ethernet);
    }
    if (chosen == 0 && !p.iface.empty()) option(p.iface, p.iface + " (not here now)", p.iface), wired->push_back(true);
    f.push_back(choice_field("port", "Connection", names, chosen));
  } else {
    option("", "First USB adapter", p.serial);
    for (const auto& s : modbus::list_serial()) option(s.path, s.label + " (" + s.path.substr(s.path.rfind('/') + 1) + ")", p.serial);
    if (chosen == 0 && !p.serial.empty()) option(p.serial, p.serial + " (not here now)", p.serial);
    f.push_back(choice_field("port", "Adapter", names, chosen));
  }
  const auto is_wired = [form_ptr, wired] { return wired->at(static_cast<size_t>((*form_ptr)->choice("port"))); };
  const auto own_ip = [form_ptr, is_wired] { return is_wired() && (*form_ptr)->on("set_ip"); };
  const auto add_ip = [&](const std::string& label, const std::string& hint) {
    f.push_back(toggle_field("set_ip", label, p.set_ip, hint));
    f.back().visible = is_wired;
    f.push_back(text_field("ip", "Own IP address", (p.ip == "0.0.0.0" ? "192.168.0.20" : p.ip) + "/" + std::to_string(p.prefix), "/24 is the subnet mask 255.255.255.0"));
    f.back().visible = own_ip;
  };
  if (pn) f.push_back(text_field("station", "Own name", p.station, "PROFINET station name: small letters, digits, - and ."));
  if (p.role == Role::PnController) {
    add_ip("Set own IP", "While running, as a second address of the port");
    f.push_back(text_field("peer", "Device's name", p.peer, "Its PROFINET station name"));
    f.push_back(text_field("peer_ip", "Device's IP", p.peer_ip, "FieldRack gives the device this address"));
    std::vector<std::string> cycles;
    int c = 0;
    for (int ms = 1; ms <= 512; ms *= 2) {
      if (ms <= p.cycle_ms) c = static_cast<int>(cycles.size());
      cycles.push_back(std::to_string(ms) + " ms");
    }
    f.push_back(choice_field("cycle", "Update time", cycles, c));
  } else if (p.role == Role::PnDevice) {
    add_ip("Fixed IP", "No: the PLC or a tool gives the address");
  } else {
    if (net) add_ip("Set own IP", "While running, as a second address of the port");
    if (p.role == Role::TcpClient) f.push_back(text_field("server_ip", "Server's IP", p.server_ip));
    if (net) f.push_back(text_field("tcp_port", "TCP port", std::to_string(p.port), "502 is the standard"));
    f.push_back(text_field("unit", net ? "Unit ID" : master ? "Slave ID" : "Own slave ID", std::to_string(p.unit), net ? "0 to 255" : "1 to 247"));
    if (!net) {
      std::vector<std::string> bauds;
      int b = 0;
      for (const int x : kBauds) {
        if (x == p.baud) b = static_cast<int>(bauds.size());
        bauds.push_back(std::to_string(x));
      }
      f.push_back(choice_field("baud", "Speed (baud)", bauds, b));
      f.push_back(choice_field("parity", "Parity", {"None", "Even", "Odd"}, p.parity == 'E' ? 1 : p.parity == 'O' ? 2 : 0));
      f.push_back(choice_field("stop", "Stop bits", {"1", "2"}, p.stop_bits == 2));
    }
    if (master) {
      f.push_back(text_field("poll", "Read every (ms)", std::to_string(p.poll_ms)));
      f.push_back(text_field("timeout", "Wait for answer", std::to_string(p.timeout_ms), "Milliseconds"));
    } else {
      if (net) f.push_back(toggle_field("any_unit", "Answer every ID", p.any_unit));
      f.push_back(toggle_field("allow", "All addresses", p.allow_unlisted, "Yes: addresses without a signal work too"));
      f.push_back(text_field("delay", "Answer delay", std::to_string(p.delay_ms), "Milliseconds before each answer"));
    }
    f.push_back(choice_field("style", "Addresses", {"From 0", "From 1 (40001)"}, p.one_based));
  }
  f.push_back(button_field("ok", "Save"));

  auto form = std::make_unique<FormScreen>(app, "Settings", std::vector<Field>{}, nullptr);
  *form_ptr = form.get();
  form->set_fields(std::move(f), [&app, p, done, ports, wired, pn, net](FormScreen& form, const std::string&) {
    Profile n = p;
    std::string bad;
    const auto integer = [&](const char* id, int& out, const char* what) {
      double v = 0;
      if (!form.field(id) || !bad.empty()) return;
      if (!parse_value(form.value(id), v) || v != std::floor(v) || std::fabs(v) > 1e7) bad = std::string(what) + " isn't a whole number";
      else out = static_cast<int>(v);
    };
    const auto port = static_cast<size_t>(form.choice("port"));
    (net ? n.iface : n.serial) = ports->at(port);
    if (net) {
      n.set_ip = wired->at(port) && form.on("set_ip");
      if (n.set_ip && !parse_subnet(form.value("ip"), n.ip, n.prefix)) bad = "The IP address should look like 192.168.0.10/24";
    }
    if (pn) {
      n.station = form.value("station");
      if (n.role == Role::PnController) {
        n.peer = form.value("peer");
        n.peer_ip = form.value("peer_ip");
        n.cycle_ms = 1 << form.choice("cycle");
      }
    } else {
      if (form.field("server_ip")) n.server_ip = form.value("server_ip");
      integer("tcp_port", n.port, "The port");
      integer("unit", n.unit, "The ID");
      integer("poll", n.poll_ms, "The time");
      integer("timeout", n.timeout_ms, "The time");
      integer("delay", n.delay_ms, "The delay");
      if (form.field("baud")) {
        n.baud = kBauds[form.choice("baud")];
        n.parity = "NEO"[form.choice("parity")];
        n.stop_bits = form.choice("stop") + 1;
      }
      n.any_unit = form.on("any_unit");
      n.allow_unlisted = form.on("allow");
      n.one_based = form.choice("style") == 1;
    }
    if (bad.empty()) {
      Profile t = n;  // the signals and the device are checked when it starts
      t.signals.clear();
      if (t.expected.modules.empty()) t.expected.modules.push_back({});
      bad = check(t);
    }
    if (!bad.empty()) return form.set_status(bad, true);
    app.nav->pop();
    done(n);
  });
  return form;
}

std::string settings_summary(const Profile& p) {
  std::string s;
  const std::string ip = p.set_ip ? p.ip : p.iface.empty() ? "" : p.iface;
  switch (p.role) {
    case Role::TcpServer: s = (ip.empty() ? "port " : ip + ":") + std::to_string(p.port) + ", ID " + (p.any_unit ? "any" : std::to_string(p.unit)); break;
    case Role::TcpClient: s = "server " + p.server_ip + ", ID " + std::to_string(p.unit); break;
    case Role::RtuSlave:
    case Role::RtuMaster: s = "ID " + std::to_string(p.unit) + ", " + std::to_string(p.baud) + " 8" + p.parity + std::to_string(p.stop_bits); break;
    case Role::PnDevice: s = (p.station.empty() ? "no name yet" : p.station) + (p.set_ip ? ", " + p.ip : ""); break;
    case Role::PnController: s = p.peer_ip + ", " + std::to_string(p.cycle_ms) + " ms"; break;
  }
  return s;
}

std::string shorten(const std::string& s) { return s.size() > 32 ? s.substr(0, 30) + "..." : s; }

// ---------- the configuration's page ----------

class ConfigScreen : public Screen {
 public:
  ConfigScreen(App& app, store::Entry e) : Screen(app), e_(std::move(e)), header_(root_, app.fonts, e_.profile.name), list_(root_, app.fonts, 0, 20, 320, 132, 22) {
    status_ = status_line(root_, app);
  }

  void on_show() override {
    if (app_.runs(e_)) e_.profile = app_.running.profile;  // a PLC may have given it a name
    refresh();
  }

  void refresh() {
    const Profile& p = e_.profile;
    header_.set_title(p.name);
    header_.set_hint(role_name(p.role));
    std::vector<ListView::Row> rows;
    actions_.clear();
    const auto row = [&](const std::string& text, const std::string& right, std::function<void()> action, uint32_t fg = 0) {
      ListView::Row r;
      r.text = text;
      r.right = right;
      r.fg = fg;
      rows.push_back(std::move(r));
      actions_.push_back(std::move(action));
    };
    const std::string problem = check(p);
    if (app_.runs(e_)) row("\xE2\x96\xB6  Running", "show", [this] { app_.nav->push(make_run_screen(app_)); }, color::kGood);
    else row("\xE2\x96\xB6  Start", "", [this] { start(); }, problem.empty() ? color::kGood : color::kDim);
    if (p.role == Role::PnController) {
      row("Device", p.expected.modules.empty() ? "choose" : shorten(p.expected.product), [this] { device(); });
      if (!p.expected.modules.empty()) row("Modules", std::to_string(p.expected.modules.size() - 1), [this] { modules(); });
    }
    if (p.role == Role::PnController) row("Search for the device", p.peer, [this] {
      app_.nav->push(make_stations_screen(app_, e_.profile.iface, [this](const std::string& name, uint32_t ip) {
        Profile n = e_.profile;
        n.peer = name;
        if (ip) n.peer_ip = ip_text(ip);  // then its address stays as it is
        keep(n);
      }));
    });
    row("Settings", settings_summary(p), [this] {
      app_.nav->push(make_settings_form(app_, e_.profile, [this](const Profile& n) { keep(n); }));
    });
    row("Signals", std::to_string(p.signals.size()), [this] {
      app_.nav->push(std::make_unique<SignalsScreen>(app_, e_.profile, [this](const std::vector<Signal>& s) {
        Profile n = e_.profile;
        n.signals = s;
        keep(n);
      }));
    });
    if (p.role == Role::PnDevice) row("Export the GSDML file", "for the PLC software", [this] { app_.export_file(profinet::own_gsdml_name(), profinet::own_gsdml()); });
    if (p.role == Role::TcpClient || p.role == Role::RtuMaster) row("Search for unit IDs", "", [this] {
      if (app_.runs(e_)) return app_.info("Stop it first");
      scan_modbus_units(app_, e_.profile, [this](int unit) {
        Profile n = e_.profile;
        n.unit = unit;
        keep(n);
      });
    });
    row("Rename", "", [this] {
      app_.ask("Rename", "Name", e_.profile.name, "", [this](const std::string& t) -> std::string {
        if (t.empty()) return "It needs a name";
        Profile n = e_.profile;
        n.name = t;
        keep(n);
        return "";
      });
    });
    row("Copy", "", [this] {
      store::Entry c = e_;
      c.path.clear();
      c.profile.name = store::free_name(e_.profile.name, store::list());
      if (app_.save(c)) app_.nav->replace(make_config_screen(app_, c));
    });
    row("Delete", "", [this] {
      app_.confirm("Delete \"" + e_.profile.name + "\"?", "The configuration and its signal list are removed.", [this] {
        if (app_.runs(e_)) app_.stop();
        store::remove(e_);
        app_.nav->pop();
      }, true);
    });
    list_.set_rows(std::move(rows), true);
    lv_label_set_text(status_, problem.empty() ? "" : problem.c_str());
    lv_obj_set_style_text_color(status_, lv_color_hex(color::kWarn), 0);
  }

  void keep(const Profile& n) {
    e_.profile = n;
    if (!app_.save(e_)) return;
    if (app_.runs(e_)) {
      app_.running.profile = n;
      app_.info("Saved. Stop and start to use the change.");
    }
    refresh();
  }

  void start() {
    const Profile& p = e_.profile;
    if (const std::string bad = check(p); !bad.empty()) return app_.error(bad);
    const auto go = [this] {
      if (app_.start(e_)) app_.nav->push(make_run_screen(app_));
    };
    const auto ask = [this, go] {
      const Profile& c = e_.profile;
      if (c.role != Role::PnController) return go();
      app_.confirm("Take control of \"" + c.peer + "\"?", "FieldRack sets this device's IP address to " + c.peer_ip +
                   ", sends its start-up parameters and connects as its controller. Outputs stay off until you switch them on. Disconnect the real PLC first.", go);
    };
    if (!app_.engine) return ask();
    app_.confirm("Stop \"" + app_.running.profile.name + "\"?", "Only one configuration runs at a time.", [this, ask] {
      app_.stop();
      ask();
    });
  }

  void device() {
    choose_device(app_, e_.profile, [this](const PnStation& s, const std::vector<Signal>& signals) { use(s, signals); });
  }
  void modules() {
    edit_modules(app_, e_.profile, [this](const PnStation& s, const std::vector<Signal>& signals) { use(s, signals); });
  }
  void use(const PnStation& s, const std::vector<Signal>& signals) {
    Profile n = e_.profile;
    n.expected = s;
    if (!signals.empty()) n.signals = signals;
    keep(n);
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Enter) {
      const auto action = actions_[static_cast<size_t>(list_.selected())];  // a copy: refresh() replaces the list
      action();
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  store::Entry e_;
  Header header_;
  ListView list_;
  lv_obj_t* status_;
  std::vector<std::function<void()>> actions_;
};

}  // namespace

std::unique_ptr<Screen> make_config_screen(App& app, store::Entry e) { return std::make_unique<ConfigScreen>(app, std::move(e)); }

}  // namespace fieldrack::ui
