// One configuration: its settings, and the tiles for all that can be done with it.
#include <algorithm>
#include <cctype>
#include <cmath>

#include "modbus/serial.h"
#include "net/net.h"
#include "opcda/engines.h"
#include "platform/platform.h"
#include "profinet/engines.h"
#include "profinet/gsdml.h"
#include "ui/form.h"

namespace fieldrack::ui {

using namespace sim;

namespace {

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
  const bool pn = is_profinet(p.role), classic = is_classic(p.role), opc = is_opc(p.role) && !classic, net = uses_network(p.role), master = is_master(p.role);
  f.push_back(text_field("name", "Name", p.name, "In the list of configurations"));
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
  // The Zero's own address. It is added to the port while the configuration runs.
  const auto add_ip = [&](const std::string& label, const std::string& hint) {
    f.push_back(text_field("ip", label, p.set_ip ? p.ip + "/" + std::to_string(p.prefix) : "", hint));
    f.back().visible = is_wired;
  };
  if (p.role == Role::PnController) {
    add_ip("Controller's IP", "The Zero's address. Empty: the port keeps its own");
    f.push_back(text_field("station", "Station name", p.station, "Small letters, digits, - and ."));
    std::vector<std::string> cycles;
    int c = 0;
    for (int ms = 1; ms <= 512; ms *= 2) {
      if (ms <= p.cycle_ms) c = static_cast<int>(cycles.size());
      cycles.push_back(std::to_string(ms) + " ms");
    }
    f.push_back(choice_field("cycle", "Update time", cycles, c));
  } else if (p.role == Role::PnDevice) {
    add_ip("Device's IP", "The Zero's address. Empty: the controller gives it");
    f.push_back(text_field("station", "Station name", p.station, "The PLC finds it by this name. Small letters, digits, - ."));
  } else if (classic) {
    if (master) f.push_back(text_field("server_ip", "Computer's IP", p.server_ip, "The Windows computer with the OPC server"));
    add_ip("Own IP address", "Empty: the port keeps the address it has");
    f.push_back(text_field("user", "Windows user", p.user, master ? "A user of that computer. Domain users: DOMAIN\\name" : "The user that the OPC programs run as"));
    f.push_back(password_field("password", "Password"));
    f.back().value = p.password;
    f.back().visible = [form_ptr] { return !(*form_ptr)->value("user").empty(); };
    if (p.role == Role::DaClient) f.push_back(text_field("poll", "Read every (ms)", std::to_string(p.poll_ms)));
    if (p.role == Role::AeClient) f.push_back(text_field("severity", "From severity", std::to_string(p.severity), "1 to 1000. Events below it stay out"));
    if (master) f.push_back(text_field("timeout", "Wait for answer", std::to_string(p.timeout_ms), "Milliseconds"));
  } else if (opc) {
    if (master) f.push_back(text_field("endpoint", "Server", p.endpoint, "Like 192.168.0.10:4840"));
    add_ip("Own IP address", "Empty: the port keeps the address it has");
    if (!master) f.push_back(text_field("tcp_port", "TCP port", std::to_string(p.port), "4840 is the standard"));
    f.push_back(text_field("user", "User name", p.user, master ? "Empty: without signing in" : "Empty: everybody may connect"));
    f.push_back(password_field("password", "Password"));
    f.back().value = p.password;
    f.back().visible = [form_ptr] { return !(*form_ptr)->value("user").empty(); };
    f.push_back(toggle_field("encrypt", "Encryption", p.encrypt, master ? "Yes: signed and encrypted" : "Yes: refuses connections in the clear"));
    if (master) {
      f.push_back(text_field("poll", "Read every (ms)", std::to_string(p.poll_ms)));
      f.push_back(text_field("timeout", "Wait for answer", std::to_string(p.timeout_ms), "Milliseconds"));
    }
  } else {
    if (net) add_ip("Own IP address", "Empty: the port keeps the address it has");
    if (p.role == Role::TcpClient) f.push_back(text_field("server_ip", "Device's IP", p.server_ip));
    if (net) f.push_back(text_field("tcp_port", "TCP port", std::to_string(p.port), "502 is the standard"));
    f.push_back(text_field("unit", master ? "Its device ID" : "Device ID", std::to_string(p.unit), net ? "0 to 255. Also called unit ID" : "1 to 247. Also called slave ID"));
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
  form->set_fields(std::move(f), [&app, p, done, ports, wired, pn, opc, classic, net](FormScreen& form, const std::string&) {
    Profile n = p;
    std::string bad;
    n.name = form.value("name");
    const auto integer = [&](const char* id, int& out, const char* what) {
      double v = 0;
      if (!form.field(id) || !bad.empty()) return;
      if (!parse_value(form.value(id), v) || v != std::floor(v) || std::fabs(v) > 1e7) bad = std::string(what) + " isn't a whole number";
      else out = static_cast<int>(v);
    };
    const auto port = static_cast<size_t>(form.choice("port"));
    (net ? n.iface : n.serial) = ports->at(port);
    if (net) {
      n.set_ip = wired->at(port) && !form.value("ip").empty();
      if (n.set_ip && !parse_subnet(form.value("ip"), n.ip, n.prefix)) bad = "The IP address should look like 192.168.0.10/24";
    }
    if (pn) {
      n.station = form.value("station");
      if (n.role == Role::PnController) {
        n.cycle_ms = 1 << form.choice("cycle");
      }
    } else if (classic) {
      if (form.field("server_ip")) n.server_ip = form.value("server_ip");
      n.user = form.value("user");
      n.password = n.user.empty() ? "" : form.value("password");
      integer("poll", n.poll_ms, "The time");
      integer("severity", n.severity, "The severity");
      integer("timeout", n.timeout_ms, "The time");
    } else if (opc) {
      if (form.field("endpoint")) n.endpoint = form.value("endpoint");
      n.user = form.value("user");
      n.password = n.user.empty() ? "" : form.value("password");
      n.encrypt = form.on("encrypt");
      integer("tcp_port", n.port, "The port");
      integer("poll", n.poll_ms, "The time");
      integer("timeout", n.timeout_ms, "The time");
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
      if (t.opc_class.empty()) t.opc_class = "later";
      if (t.peer.empty()) t.peer = "later";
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
    case Role::TcpClient: s = "device " + p.server_ip + ", ID " + std::to_string(p.unit); break;
    case Role::RtuSlave:
    case Role::RtuMaster: s = "ID " + std::to_string(p.unit) + ", " + std::to_string(p.baud) + " 8" + p.parity + std::to_string(p.stop_bits); break;
    case Role::UaServer: s = (ip.empty() ? "port " : ip + ":") + std::to_string(p.port) + (p.encrypt ? ", encrypted" : "") + (p.user.empty() ? "" : ", user " + p.user); break;
    case Role::UaClient: s = endpoint_url(p.endpoint).substr(std::min<size_t>(10, endpoint_url(p.endpoint).size())) + (p.encrypt ? ", encrypted" : ""); break;
    case Role::DaServer: s = (ip.empty() ? "" : ip + ", ") + (p.user.empty() ? "no user" : "user " + p.user); break;
    case Role::DaClient:
    case Role::AeClient: s = p.server_ip + (p.opc_name.empty() ? "" : ", " + p.opc_name); break;
    case Role::AeServer: break;
    case Role::PnDevice: s = (p.station.empty() ? "no name yet" : p.station) + (p.set_ip ? ", " + p.ip : "") + (p.expected.modules.empty() ? "" : ", as " + p.expected.product); break;
    case Role::PnController: s = (ip.empty() ? "" : ip + ", ") + (p.peer.empty() ? "no device yet" : "controls " + p.peer); break;
  }
  return s;
}

// ---------- the configuration's page ----------

class ConfigScreen : public Screen {
 public:
  ConfigScreen(App& app, store::Entry e) : Screen(app), e_(std::move(e)), header_(root_, app.fonts, e_.profile.name), keys_(root_, app.fonts) {
    lv_obj_t* top = make_box(root_, 0, kHeaderH, platform::kScreenW, 36, color::kCard, 0);
    badge_ = make_label(top, app.fonts.small, color::kText, "");
    lv_obj_align(badge_, LV_ALIGN_LEFT_MID, 7, 0);
    const auto line = [&](int y, uint32_t c) {
      lv_obj_t* l = make_label(top, app.fonts.small, c, "");
      lv_obj_set_size(l, platform::kScreenW - 54, lv_font_get_line_height(app.fonts.small));
      lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
      lv_obj_set_pos(l, 48, y);
      return l;
    };
    where_ = line(3, color::kText);
    state_ = line(18, color::kDim);
    for (int i = 0; i < 6; ++i) {
      Tile t{};
      t.box = make_box(root_, 5 + i % 3 * 104, kHeaderH + 40 + i / 3 * 46, 101, 43, color::kCard, 5);
      lv_obj_set_style_border_width(t.box, 1, 0);
      t.icon = make_label(t.box, app.fonts.icon_big, color::kAccent, "");
      lv_obj_set_pos(t.icon, 7, 3);
      t.note = make_label(t.box, app.fonts.small, color::kDim, "");
      lv_obj_set_size(t.note, 62, lv_font_get_line_height(app.fonts.small));
      lv_label_set_long_mode(t.note, LV_LABEL_LONG_MODE_DOTS);
      lv_obj_set_style_text_align(t.note, LV_TEXT_ALIGN_RIGHT, 0);
      lv_obj_set_pos(t.note, 32, 5);
      t.name = make_label(t.box, app.fonts.normal, color::kText, "");
      lv_obj_set_pos(t.name, 7, 23);
      tiles_.push_back(t);
    }
    keys_.set({{"Enter", "open"}, {"Arrows", "choose"}, {"Esc", "back"}});
  }

  void on_show() override {
    // The signals page and a PLC change it too.
    if (app_.runs(e_)) e_.profile = app_.running.profile;
    else
      for (const auto& e : store::list()) if (e.path == e_.path && e.error.empty()) e_ = e;
    refresh();
  }

  void tick(uint32_t now) override {
    if (now - last_ < 300) return;
    last_ = now;
    show_state();
  }

 private:
  struct Tile {
    lv_obj_t *box, *icon, *note, *name;
  };
  struct Action {
    const char* icon;
    uint32_t color;
    std::string name, note;
    std::function<void()> run;
  };

  void show_state() {
    const std::string problem = check(e_.profile);
    const bool on = app_.runs(e_);
    const Status s = on ? app_.engine->status() : Status{};
    const std::string t = on ? s.text : problem.empty() ? "Ready to start" : problem;
    if (t != lv_label_get_text(state_)) lv_label_set_text(state_, t.c_str());
    lv_obj_set_style_text_color(state_, lv_color_hex(on ? level_color(s.level) : problem.empty() ? color::kDim : color::kWarn), 0);
  }

  void refresh() {
    const Profile& p = e_.profile;
    const bool on = app_.runs(e_), master = is_master(p.role);
    header_.set_title(p.name);
    header_.set_hint(role_name(p.role));
    set_badge(badge_, role_badge(p.role), role_color(p.role));
    lv_label_set_text(where_, settings_summary(p).c_str());
    actions_.clear();
    const auto add = [&](const char* icon, uint32_t c, const std::string& name, const std::string& note, std::function<void()> run) {
      actions_.push_back({icon, c, name, note, std::move(run)});
    };
    if (on) add(LV_SYMBOL_STOP, color::kBad, "Stop", "running", [this] {
      app_.confirm("Stop \"" + e_.profile.name + "\"?", "The other side loses the connection.", [this] { app_.stop(); });
    });
    else add(LV_SYMBOL_PLAY, color::kGood, "Start", "", [this] {
      if (e_.profile.role == Role::PnController && (e_.profile.peer.empty() || e_.profile.expected.modules.empty())) return find_station();
      start_config(app_, e_, [this] { signals(); });
    });
    if (p.role == Role::AeClient) add(LV_SYMBOL_BELL, color::kAccent, "Events", "", [this] { signals(); });
    else add(LV_SYMBOL_LIST, color::kAccent, "Signals", std::to_string(p.signals.size()), [this] { signals(); });
    // The one thing that only this role has.
    if (p.role == Role::PnController) {
      const size_t n = p.expected.modules.size();
      add(LV_SYMBOL_DRIVE, color::kInfo, "Device", n ? std::to_string(n - 1) + " modules" : "choose", [this] {
        std::vector<std::string> what{"Find it on the network", "Type its name", "Its type (GSDML file)"};
        if (!e_.profile.expected.modules.empty()) what.push_back("Its modules");
        app_.pick("The device to control", what, [this](int i) { i == 0 ? find_station() : i == 1 ? name_station() : i == 2 ? device() : modules(); });
      });
    } else if (p.role == Role::PnDevice) {
      const bool copy = !p.expected.modules.empty();
      add(LV_SYMBOL_DRIVE, color::kInfo, "Device", copy ? "a copy" : "FieldRack", [this, copy] {
        std::vector<std::string> what{"GSDML file for the PLC", "Copy a device on the network", "Copy from a GSDML file"};
        if (copy) what.push_back("Its modules"), what.push_back("FieldRack's own device again");
        app_.pick("The device the Zero acts as", what, [this](int i) {
          if (i == 0) export_gsdml();
          else if (i == 1) find_station();
          else if (i == 2) device();
          else if (i == 3) modules();
          else use({}, {});
        });
      });
    } else if (p.role == Role::UaClient) {
      add(LV_SYMBOL_EYE_OPEN, color::kInfo, "Browse", "server", [this] {
        if (endpoint_url(e_.profile.endpoint).empty()) return app_.info("Settings: the server's address comes first");
        app_.nav->push(make_browse_screen(app_, e_));
      });
    } else if (p.role == Role::AeClient) {
      add(LV_SYMBOL_DRIVE, color::kInfo, "Server", p.opc_class.empty() ? "choose" : "", [this] { programs(); });
    } else if (p.role == Role::DaClient) {
      add(LV_SYMBOL_DRIVE, color::kInfo, "Server", p.opc_class.empty() ? "choose" : "", [this] {
        if (e_.profile.opc_class.empty()) return programs();
        app_.pick(e_.profile.opc_name.empty() ? "The OPC server" : e_.profile.opc_name, {"Browse its values", "Choose another one"}, [this](int i) {
          if (i) programs();
          else app_.nav->push(make_browse_screen(app_, e_));
        });
      });
    } else if (master && is_modbus(p.role)) {
      add(LV_SYMBOL_EYE_OPEN, color::kInfo, "Find IDs", "", [this] {
        if (app_.runs(e_)) return app_.info("Stop it first");
        scan_modbus_units(app_, e_.profile, [this](int unit) {
          Profile n = e_.profile;
          n.unit = unit;
          keep(n);
        });
      });
    }
    add(LV_SYMBOL_SETTINGS, color::kDim, "Settings", "", [this] {
      app_.nav->push(make_settings_form(app_, e_.profile, [this](const Profile& n) { keep(n); }));
    });
    add(LV_SYMBOL_COPY, color::kDim, "Copy", "", [this] { copy(); });
    add(LV_SYMBOL_TRASH, color::kBad, "Delete", "", [this] { remove(); });
    redraw();
    show_state();
  }

  void redraw() {
    sel_ = std::clamp(sel_, 0, static_cast<int>(actions_.size()) - 1);
    for (size_t i = 0; i < tiles_.size(); ++i) {
      const Tile& t = tiles_[i];
      if (i >= actions_.size()) {
        lv_obj_add_flag(t.box, LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      lv_obj_remove_flag(t.box, LV_OBJ_FLAG_HIDDEN);
      const Action& a = actions_[i];
      const bool sel = static_cast<int>(i) == sel_;
      lv_obj_set_style_bg_color(t.box, lv_color_hex(sel ? color::kSelect : color::kCard), 0);
      lv_obj_set_style_border_color(t.box, lv_color_hex(sel ? color::kAccent : color::kBorder), 0);
      lv_label_set_text(t.icon, a.icon);
      lv_obj_set_style_text_color(t.icon, lv_color_hex(a.color), 0);
      lv_label_set_text(t.note, a.note.c_str());
      lv_label_set_text(t.name, a.name.c_str());
    }
  }

  void signals() { app_.nav->push(e_.profile.role == Role::AeClient ? make_events_screen(app_, e_) : make_signals_screen(app_, e_)); }

  // The OPC servers on the other computer. Asks for them first.
  void programs() {
    if (asking_) return;
    asking_ = true;
    app_.info("Asking " + e_.profile.server_ip + " for its OPC servers...");
    struct Result {
      std::string error;
      std::vector<opcda::Program> found;
    };
    app_.io->run(alive_, [p = e_.profile] {
      Result r;
      r.error = opcda::programs(p, r.found);
      return r;
    }, [this](Result r) {
      asking_ = false;
      if (!r.error.empty()) app_.error(r.error);
      std::vector<std::string> names;
      for (const auto& f : r.found) names.push_back((f.prog_id.empty() ? f.clsid : f.prog_id) + (f.name.empty() ? "" : "  (" + f.name + ")"));
      names.push_back("Type its class ID");
      app_.pick("OPC servers on " + e_.profile.server_ip, names, [this, found = r.found](int i) {
        if (static_cast<size_t>(i) < found.size()) return program(found[static_cast<size_t>(i)].clsid, found[static_cast<size_t>(i)].prog_id);
        app_.ask("OPC server", "Class ID", e_.profile.opc_class, "Like {F8582CF2-88FB-11D0-B850-00C0F0104305}", [this](const std::string& t) -> std::string {
          dcom::Guid g;
          if (!dcom::parse_guid(t, g)) return "This isn't a class ID";
          program(dcom::guid_text(g), "");
          return "";
        });
      });
    });
  }
  void program(const std::string& clsid, const std::string& name) {
    Profile n = e_.profile;
    n.opc_class = clsid;
    n.opc_name = name;
    keep(n);
  }

  void keep(const Profile& n) {
    Profile named = e_.profile;  // a new name alone needs no restart
    named.name = n.name;
    const bool more = to_json(named) != to_json(n);
    e_.profile = n;
    if (!app_.save(e_)) return;
    if (app_.runs(e_)) {
      app_.running.profile = n;
      if (more) app_.info("Saved. Stop and start to use the change.");
    }
    refresh();
  }

  void copy() {
    store::Entry c = e_;
    c.path.clear();
    c.profile.name = store::free_name(e_.profile.name, store::list());
    if (!app_.save(c)) return;
    app_.nav->replace(make_config_screen(app_, c));
    app_.info("This is the copy");
  }
  void remove() {
    app_.confirm("Delete \"" + e_.profile.name + "\"?", "The configuration and its signal list are removed.", [this] {
      if (app_.runs(e_)) app_.stop();
      store::remove(e_);
      app_.nav->pop();
    }, true);
  }

  void find_station() {
    if (app_.runs(e_)) return app_.info("Stop it first");
    app_.nav->push(make_stations_screen(app_, e_.profile.iface, [this](const profinet::Station& s) {
      Profile n = e_.profile;
      if (n.role == Role::PnDevice) return take(s, n);
      n.peer = s.name;
      if (s.ip) n.peer_ip = ip_text(s.ip);
      if (n.expected.vendor != s.vendor || n.expected.device != s.device) n.expected = {};
      keep(n);
      take(s, n);
    }));
  }
  void take(const profinet::Station& s, const Profile& into) {
    app_.nav->push(make_device_screen(app_, into.iface, s, nullptr, &into, [this](const Profile& p) {
      keep(p);
      // Many devices are empty until a controller tells them their modules.
      if (p.expected.modules.size() == 1 && p.signals.empty()) modules();
    }));
  }
  void export_gsdml() {
    const std::string& file = e_.profile.expected.file;
    std::string text;
    if (file.empty()) return app_.export_file(profinet::own_gsdml_name(), profinet::own_gsdml());
    if (!read_file(gsdml_dir() + "/" + file, text)) return app_.error("The file " + file + " isn't in ~/FieldRack/gsdml any more");
    app_.export_file(file, text);
  }
  void name_station() {
    app_.ask("The device to control", "Its station name", e_.profile.peer, "Small letters, digits, - and .", [this](const std::string& t) -> std::string {
      if (const std::string e = check_station_name(t); !e.empty()) return e;
      if (t == e_.profile.station) return "The controller has this name";
      Profile n = e_.profile;
      n.peer = t;
      keep(n);
      return "";
    });
  }
  void device() {
    choose_device(app_, e_.profile, [this](const PnStation& s, const std::vector<Signal>& signals) { use(s, signals); });
  }
  void modules() {
    edit_modules(app_, e_.profile, [this](const PnStation& s, const std::vector<Signal>& signals) { use(s, signals); });
  }
  void use(const PnStation& s, const std::vector<Signal>& signals) {
    if (app_.runs(e_)) app_.stop();  // the frames have a new layout
    Profile n = e_.profile;
    n.expected = s;
    if (n.role == Role::PnDevice) {
      n.plugged.clear();  // from the PLC of the device it was before
      if (s.vendor == profinet::kVendorId && s.device == profinet::kDeviceId) n.expected = {};
    }
    if (!signals.empty()) n.signals = signals;
    keep(n);
  }

 public:
  bool on_key(const KeyEvent& k) override {
    const int n = static_cast<int>(actions_.size());
    switch (k.key) {
      case Key::Esc: app_.nav->pop(); return true;
      case Key::Left: sel_ = (sel_ + n - 1) % n; break;
      case Key::Right: case Key::Tab: sel_ = (sel_ + 1) % n; break;
      case Key::Up: case Key::Down: sel_ = std::min((sel_ + 3) % 6, n - 1); break;
      case Key::Enter: {
        const auto run = actions_[static_cast<size_t>(sel_)].run;  // a copy: refresh() replaces the list
        run();
        return true;
      }
      default: return false;
    }
    redraw();
    return true;
  }

 private:
  store::Entry e_;
  Header header_;
  KeyBar keys_;
  lv_obj_t *badge_, *where_, *state_;
  std::vector<Tile> tiles_;
  std::vector<Action> actions_;
  int sel_ = 0;
  uint32_t last_ = 0;
  bool asking_ = false;
};

}  // namespace

std::unique_ptr<Screen> make_config_screen(App& app, store::Entry e) { return std::make_unique<ConfigScreen>(app, std::move(e)); }

void start_config(App& app, const store::Entry& e, std::function<void()> then) {
  if (const std::string bad = check(e.profile); !bad.empty()) return app.error(bad);
  const auto go = [&app, e, then] {
    if (app.start(e)) then();
  };
  const auto ask = [&app, e, go] {
    const Profile& p = e.profile;
    if (p.role != Role::PnController) return go();
    app.confirm("Take control of \"" + p.peer + "\"?", "FieldRack sends its start-up parameters and connects as its controller. If the device has no fitting IP address, it gets one. "
                "Outputs stay off until you switch them on. Disconnect the real PLC first.", go);
  };
  if (!app.engine) return ask();
  app.confirm("Stop \"" + app.running.profile.name + "\"?", "Only one configuration runs at a time.", [&app, ask] {
    app.stop();
    ask();
  });
}

}  // namespace fieldrack::ui
