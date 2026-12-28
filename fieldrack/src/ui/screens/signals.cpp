// The signals: their values, live or at rest, and the form that describes one.
#include <algorithm>
#include <cctype>
#include <cmath>

#include "platform/platform.h"
#include "ui/form.h"
#include "ui/signal_table.h"

namespace fieldrack::ui {

using namespace sim;

namespace {

std::string number(double v) {
  char b[32];
  snprintf(b, sizeof b, "%.10g", v);
  return b;
}

// ---------- one signal ----------

const Area kModbusAreas[] = {Area::Coil, Area::Discrete, Area::Holding, Area::InputReg};
const Area kPnAreas[] = {Area::PnInput, Area::PnOutput};
const Area kOpcAreas[] = {Area::OpcWrite, Area::OpcRead};

using SignalDone = std::function<void(const Signal&)>;

std::unique_ptr<Screen> make_signal_form(App& app, const Profile& p, const Signal& s, const std::string& title, bool is_new, SignalDone done) {
  const bool modbus = is_modbus(p.role), opc = is_opc(p.role), classic = is_classic(p.role), one_based = modbus && p.one_based;
  std::vector<std::string> areas, types, orders, waves;
  int area = 0;
  const Area* list = modbus ? kModbusAreas : opc ? kOpcAreas : kPnAreas;
  for (int i = 0; i < (modbus ? 4 : 2); ++i) {
    areas.push_back(area_name(list[i]));
    if (list[i] == s.area) area = i;
  }
  for (int i = 0; i < kTypes; ++i) types.push_back(type_name(static_cast<Type>(i)));
  for (int i = 0; i < kOrders; ++i) orders.push_back(order_name(static_cast<Order>(i)));
  for (int i = 0; i < kWaves; ++i) waves.push_back(i ? wave_name(static_cast<Wave>(i)) : "No, it stays");
  const bool master = is_master(p.role);
  Signal as_number = s;  // a BOOL may become a number in the form
  if (s.type == Type::Bool) as_number.type = Type::U16;

  auto form_ptr = std::make_shared<FormScreen*>(nullptr);
  const auto area_now = [form_ptr, list] { return list[(*form_ptr)->choice("area")]; };
  const auto type_now = [form_ptr, area_now] { return is_bit_table(area_now()) ? Type::Bool : static_cast<Type>((*form_ptr)->choice("type")); };
  const auto writable = [area_now, master] {
    const Area a = area_now();
    return master ? a == Area::Coil || a == Area::Holding || a == Area::PnOutput || a == Area::OpcWrite : a != Area::PnOutput;
  };
  // Values the other side sets have no value to type here.
  const auto ours = [area_now, role = p.role] { return simulated(role, area_now()); };
  const auto fixed = [form_ptr, ours, writable] { return ours() && (!writable() || (*form_ptr)->choice("wave") == 0); };
  const auto moving = [form_ptr, writable] { return writable() && (*form_ptr)->choice("wave") != 0; };

  std::vector<Field> f;
  f.push_back(text_field("name", "Name", s.name));
  f.back().preset = is_new;
  f.push_back(choice_field("area", modbus ? "Table" : opc ? "Access" : "Direction", areas, area, modbus ? "" : opc ? "For the programs that connect" : "Seen from the PLC: inputs come from the device"));
  if (opc) {
    f.push_back(text_field("node", classic ? "Item ID" : "Node ID", s.node, !master ? (classic ? "Empty: the name" : "Empty: made from the name") : classic ? "Like Tank1.Level. Browse fills it in" : "Like ns=2;s=Tank.Level. Browse fills it in"));
  } else {
    if (!modbus) f.push_back(text_field("slot", "Slot", std::to_string(s.slot), "As in the project of the PLC"));
    f.push_back(text_field("address", modbus ? "Address" : "Byte", std::to_string(s.address + (one_based ? 1 : 0)),
                           modbus ? (one_based ? "1 is the first one (40001 in the holding table)" : "0 is the first one, as in the protocol") : "Position in the slot, from 0"));
    f.back().preset = is_new;
  }
  f.push_back(choice_field("type", "Type", types, static_cast<int>(s.type)));
  f.back().visible = [area_now] { return !is_bit_table(area_now()); };
  f.push_back(text_field("bit", "Bit", std::to_string(s.bit), modbus ? "0 to 15" : "0 to 7"));
  f.back().visible = [type_now, area_now, opc] { return !opc && type_now() == Type::Bool && !is_bit_table(area_now()); };
  f.push_back(text_field("value", "Value", edit_text(as_number, s.value), "The value it has until you change it"));
  f.back().preset = true;
  f.back().visible = [fixed, type_now] { return fixed() && type_now() != Type::Bool; };
  f.push_back(toggle_field("value_on", "Value", s.value != 0, "The value it has until you change it"));
  f.back().on_text = LV_SYMBOL_OK "  ON", f.back().off_text = LV_SYMBOL_CLOSE "  OFF";
  f.back().visible = [fixed, type_now] { return fixed() && type_now() == Type::Bool; };
  // The rest is seldom needed: it opens on request, or when it is in use.
  auto more = std::make_shared<bool>(!s.unit.empty() || s.scale != 1 || s.order != Order::ABCD || s.wave != Wave::Manual);
  f.push_back(button_field("more", "More options"));
  f.back().hint = opc ? "Unit, and change by itself" : "Unit, scale, byte order, change by itself";
  f.back().visible = [more, type_now, writable] { return !*more && (type_now() != Type::Bool || writable()); };
  f.push_back(text_field("unit", "Unit", s.unit, "Shown after the value"));
  f.back().visible = [more, type_now] { return *more && type_now() != Type::Bool; };
  f.push_back(text_field("scale", "Scale", number(s.scale), "0.1: the raw value 235 is shown as 23.5"));
  f.back().visible = [more, opc, type_now] { return *more && !opc && type_now() != Type::Bool; };
  f.push_back(choice_field("order", "Byte order", orders, static_cast<int>(s.order), "ABCD: high byte first. CDAB: words swapped"));
  f.back().visible = [more, opc, type_now] { return *more && !opc && type_bytes(type_now()) >= 2; };
  f.push_back(choice_field("wave", "By itself", waves, static_cast<int>(s.wave), "Lets the value move by itself"));
  f.back().visible = [more, writable] { return *more && writable(); };
  f.push_back(text_field("min", "From", number(s.min)));
  f.back().visible = [moving, type_now] { return moving() && type_now() != Type::Bool; };
  f.push_back(text_field("max", "To", number(s.max)));
  f.back().visible = [moving, type_now] { return moving() && type_now() != Type::Bool; };
  f.push_back(text_field("period", "Period (s)", number(s.period_s), "One full turn; Counter and Random: time per step"));
  f.back().visible = moving;
  f.push_back(button_field("ok", "Save signal"));
  auto form = std::make_unique<FormScreen>(app, title, std::vector<Field>{}, nullptr);
  // The rows ask the form which rows to show, so it gets them after it exists.
  *form_ptr = form.get();
  form->set_fields(std::move(f), [&app, s, one_based, modbus, opc, classic, master, more, area_now, type_now, fixed, done](FormScreen& form, const std::string& button) {
    if (button == "more") {
      *more = true;
      form.redraw();
      return form.focus(type_now() == Type::Bool ? "wave" : "unit");
    }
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
    if (opc) n.node = form.value("node");
    if (opc && master && n.node.empty()) return form.set_status(classic ? "The server's item ID is missing" : "The server's node ID is missing", true);
    if (!modbus && !opc && !integer("slot", n.slot)) return form.set_status("The slot isn't a number", true);
    if (!opc && !integer("address", n.address)) return form.set_status("The address isn't a number", true);
    if (one_based) --n.address;
    if (!integer("bit", n.bit) || !num("min", n.min) || !num("max", n.max) || !num("period", n.period_s) || !num("scale", n.scale))
      return form.set_status("One of the values isn't a number", true);
    if (is_bit_table(n.area)) n.bit = 0;
    if (fixed() && n.type == Type::Bool) n.value = form.on("value_on");
    if (fixed() && n.type != Type::Bool) {
      if (!num("value", n.value)) return form.set_status("The value isn't a number", true);
      if (const std::string e = check_value(n, n.value); !e.empty()) return form.set_status(e, true);
    }
    if (const std::string e = check(n); !e.empty()) return form.set_status(e, true);
    app.nav->pop();
    done(n);
  });
  return form;
}

// ---------- the page ----------

class SignalsScreen : public Screen {
 public:
  SignalsScreen(App& app, store::Entry e)
      : Screen(app), e_(std::move(e)), header_(root_, app.fonts, e_.profile.name), table_(root_, app.fonts, kTop, 114),
        lines_(root_, app.fonts, 0, kTop, 320, 114, 14, true), keys_(root_, app.fonts), box_(root_, app.fonts) {
    strip_ = make_box(root_, 0, kHeaderH, platform::kScreenW, 17, color::kCard, 0);
    dot_ = make_box(strip_, 8, 5, 7, 7, color::kStopped, 4);
    status_ = make_label(strip_, app.fonts.small, color::kText, "");
    lv_obj_set_size(status_, platform::kScreenW - 26, lv_font_get_line_height(app.fonts.small));
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(status_, LV_ALIGN_LEFT_MID, 21, 0);
    table_.set_empty_text("No signals yet. N adds the first one.");
    lines_.set_visible(false);
  }

  bool wants_text() const override { return box_.is_open(); }

  void on_show() override { update(true); }

  void tick(uint32_t now) override {
    if (now - last_ < 200) return;
    last_ = now;
    update(false);
  }

 private:
  static constexpr int kTop = 38;

  bool live() const { return app_.runs(e_); }
  const Profile& p() const { return live() ? app_.running.profile : e_.profile; }

  void update(bool force) {
    const bool on = live(), master = is_master(p().role);
    if (!on) page_ = 0;
    const bool writing = on && master && app_.engine->writes_on();
    const Status s = on ? app_.engine->status() : Status{Status::Level::Idle, master ? "Stopped" : "Stopped. These values are used when it starts", {}};
    lv_obj_set_style_bg_color(dot_, lv_color_hex(level_color(s.level)), 0);
    lv_obj_set_style_bg_color(strip_, lv_color_hex(writing ? 0x4A3210 : color::kCard), 0);
    if (s.text != lv_label_get_text(status_)) lv_label_set_text(status_, s.text.c_str());
    header_.set_title(p().name);
    if (on != tabs_live_ || page_ != tabs_page_ || force) {
      header_.set_tabs(on ? std::vector<std::string>{"Signals", "Log", "Details"} : std::vector<std::string>{}, page_);
      tabs_live_ = on, tabs_page_ = page_;
    }
    table_.set_visible(page_ == 0);
    lines_.set_visible(page_ != 0);
    keys(on, master, writing);
    if (page_ == 0) return show_values(on);
    std::vector<ListView::Row> rows;
    if (page_ == 1) {
      const uint64_t n = app_.engine->log.count();
      if (n == log_seen_ && !force) return;
      log_seen_ = n;
      const bool at_end = lines_.selected() + 1 >= lines_.size();
      for (const auto& l : app_.engine->log.lines()) rows.push_back({l, ""});
      lines_.set_rows(std::move(rows), true);
      if (at_end || force) lines_.select(lines_.size() - 1);
    } else {
      for (const auto& l : s.details) rows.push_back({l, ""});
      lines_.set_rows(std::move(rows), true);
    }
  }

  void keys(bool on, bool master, bool writing) {
    if (box_.is_open()) return keys_.set({{"Enter", "save"}, {"Tab", "save, next one"}, {"Esc", "cancel"}});
    if (page_ != 0) return keys_.set({{"Tab", "next page"}, {"Enter", "full line"}, {"Esc", "back"}});
    if (p().signals.empty()) return keys_.set({{"N", "new signal"}, {"M", "more"}, {"Esc", "back"}});
    if (on && master) return keys_.set({{"Enter", "set"}, {"W", writing ? "write off" : "write on"}, {"N", "new"}, {"E", "edit"}, {"M", "more"}});
    keys_.set({{"Enter", "set"}, {"N", "new"}, {"E", "edit"}, {"M", "more"}, {"Esc", "back"}});
  }

  bool settable(size_t i) const { return live() ? app_.engine->can_set(i) : simulated(p().role, p().signals[i].area); }

  void show_values(bool on) {
    const auto& signals = p().signals;
    const auto v = on ? app_.engine->values() : std::vector<Value>{};
    std::vector<SignalTable::Row> rows;
    for (size_t i = 0; i < signals.size(); ++i) {
      const Signal& s = signals[i];
      SignalTable::Row r;
      r.name = s.name;
      r.address = is_opc(s.area) ? type_name(s.type) : address_text(s, p().one_based) + "  " + type_name(s.type);
      r.on_off = s.type == Type::Bool;
      r.input = settable(i);
      r.moving = s.wave != Wave::Manual && r.input;
      const bool known = on ? i < v.size() : r.input;
      const double now = !known ? 0 : on ? v[i].v : s.value;
      r.on = now != 0;
      const bool words = on && known && !v[i].text.empty();  // an OPC server may have text there
      if (words) r.on_off = false;
      r.value = words ? v[i].text : known ? value_text(s, now) : "";
      // What is typed here is right also while nobody is connected. The other side's values aren't.
      r.dim = !known || (on && !v[i].good && !(r.input && simulated(p().role, s.area) && !is_master(p().role)));
      rows.push_back(std::move(r));
    }
    table_.set_rows(std::move(rows));
  }

  // ---------- values ----------

  double value_now(size_t i) const {
    if (!live()) return p().signals[i].value;
    const auto v = app_.engine->values();
    return i < v.size() ? v[i].v : 0;
  }

  // "" when the value of this signal can be set now.
  std::string why_not(size_t i) const {
    const Role role = p().role;
    if (settable(i)) return live() && is_master(role) && role != Role::PnController && !app_.engine->writes_on() ? "Writing is off. W switches it on." : "";
    if (role == Role::PnDevice) return "The PLC sets this value";
    if (role == Role::PnController) return "The device sets this value";
    return live() ? "This value can only be read" : "The other side has the values. Start it first.";
  }

  void set(char first = 0) {
    const auto i = static_cast<size_t>(table_.selected());
    if (i >= p().signals.size()) return;
    if (const std::string e = why_not(i); !e.empty()) return app_.info(e);
    const Signal& s = p().signals[i];
    if (s.type == Type::Bool) {
      if (first && first != '0' && first != '1') return;  // 1 and 0 switch it, other digits are a slip
      const double v = first == '1' ? 1 : first == '0' ? 0 : value_now(i) == 0;
      if (const std::string e = app_.set_value(e_, i, v); !e.empty()) app_.error(e);
      return update(true);
    }
    editing_ = i;
    box_.open(s, address_text(s, p().one_based) + "  " + type_name(s.type), edit_text(s, value_now(i)), first);
    update(true);
  }

  bool take_value() {
    double v = 0;
    if (editing_ >= p().signals.size()) return box_.close(), true;
    if (!box_.take(v)) return false;
    if (const std::string e = app_.set_value(e_, editing_, v); !e.empty()) return box_.fail(e), false;
    box_.close();
    return true;
  }

  void typing(const KeyEvent& k) {
    if (k.key == Key::Esc) {
      box_.close();
    } else if (k.key == Key::Enter) {
      if (!take_value()) return;
    } else if (k.key == Key::Tab || k.key == Key::Down || k.key == Key::Up) {
      if (!take_value()) return;
      // On to the next value that can be typed; switches are left out.
      const int n = static_cast<int>(p().signals.size()), step = k.key == Key::Up ? n - 1 : 1;
      for (int at = (table_.selected() + step) % n, tries = 1; tries < n; ++tries, at = (at + step) % n) {
        const auto i = static_cast<size_t>(at);
        if (p().signals[i].type == Type::Bool || !why_not(i).empty()) continue;
        table_.select(at);
        return set();
      }
    } else {
      return box_.handle_key(k);
    }
    update(true);
  }

  // ---------- the list ----------

  void keep(const std::vector<Signal>& s, const std::vector<int>& from) {
    const bool wrote = live() && is_master(p().role) && app_.engine->writes_on();
    app_.change_signals(e_, s, from);
    if (wrote) app_.info("Writing is off again, because the list changed");
    update(true);
  }
  std::vector<int> same() const {
    std::vector<int> from(p().signals.size());
    for (size_t i = 0; i < from.size(); ++i) from[i] = static_cast<int>(i);
    return from;
  }

  // A free address after this signal, in the same table. With OPC, names take the place of addresses.
  Signal next_to(Signal s) const {
    if (is_opc(s.area)) {
      const std::string base = s.name;
      s.node.clear();
      for (int n = 2; std::any_of(p().signals.begin(), p().signals.end(), [&](const Signal& o) { return o.name == s.name; }); ++n) s.name = base + " " + std::to_string(n);
      return s;
    }
    const auto taken = [&](const Signal& n) {
      return std::any_of(p().signals.begin(), p().signals.end(), [&](const Signal& o) {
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

  void add(const Signal& from, const std::string& title) {
    app_.nav->push(make_signal_form(app_, p(), next_to(from), title, true, [this](const Signal& n) {
      auto s = p().signals;
      auto f = same();
      s.push_back(n);
      f.push_back(-1);
      keep(s, f);
      table_.select(static_cast<int>(s.size()) - 1);
    }));
  }

  // Like the selected one, at the next free address: quick for a row of measurements.
  void add_new() {
    const auto i = static_cast<size_t>(table_.selected());
    Signal s;
    if (i < p().signals.size()) {
      const Signal& o = p().signals[i];
      s.area = o.area, s.slot = o.slot, s.address = o.address, s.bit = o.bit, s.type = o.type, s.order = o.order;
    } else if (is_modbus(p().role)) {
      s.area = Area::Holding, s.type = Type::U16;
    } else if (is_opc(p().role)) {
      s.area = Area::OpcWrite, s.type = Type::F64;
    } else {
      s.area = p().role == Role::PnDevice ? Area::PnInput : Area::PnOutput;
      s.type = Type::U8;
    }
    s.name = "Signal " + std::to_string(p().signals.size() + 1);
    add(s, "New signal");
  }

  void edit(size_t i) {
    Signal now = p().signals[i];
    if (simulated(p().role, now.area) && now.wave == Wave::Manual) now.value = value_now(i);
    app_.nav->push(make_signal_form(app_, p(), now, "Edit signal", false, [this, i](const Signal& n) {
      auto s = p().signals;
      auto f = same();
      if (i >= s.size()) return;
      s[i] = n;
      f[i] = -1;
      keep(s, f);
    }));
  }

  void remove(size_t i) {
    app_.confirm("Delete \"" + p().signals[i].name + "\"?", "", [this, i] {
      auto s = p().signals;
      auto f = same();
      if (i >= s.size()) return;
      s.erase(s.begin() + static_cast<long>(i));
      f.erase(f.begin() + static_cast<long>(i));
      keep(s, f);
    }, true);
  }

  // Every signal that moves by itself stays at the value it has now.
  void hold_all() {
    auto s = p().signals;
    auto f = same();
    for (size_t i = 0; i < s.size(); ++i) {
      if (s[i].wave == Wave::Manual) continue;
      if (live() && simulated(p().role, s[i].area)) s[i].value = value_now(i);
      s[i].wave = Wave::Manual;
      f[i] = -1;
    }
    keep(s, f);
    app_.info("All values stay now until you change them");
  }

  void more() {
    std::vector<std::string> names;
    auto todo = std::make_shared<std::vector<std::function<void()>>>();
    const auto item = [&](const std::string& name, std::function<void()> f) { names.push_back(name), todo->push_back(std::move(f)); };
    const auto i = static_cast<size_t>(table_.selected());
    const auto& s = p().signals;
    if (i < s.size()) {
      item("Copy this signal", [this, i] { add(p().signals[i], "Copy of " + p().signals[i].name); });
      item("Delete this signal", [this, i] { remove(i); });
    }
    if (std::any_of(s.begin(), s.end(), [](const Signal& x) { return x.wave != Wave::Manual; })) item("Hold all values where they are", [this] { hold_all(); });
    if (!s.empty()) item("Export the list as CSV", [this] { app_.export_file(file_name(), to_csv(p().signals)); });
    item("Import a list from CSV", [this] { import(); });
    if (live() && !app_.engine->faults().empty()) item("Simulate a fault", [this] { fault(); });
    app_.pick("Signals", names, [todo](int n) { (*todo)[static_cast<size_t>(n)](); });
  }

  std::string file_name() const {
    std::string n;
    for (const char c : p().name) n += isalnum(static_cast<unsigned char>(c)) ? c : '_';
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
      for (const auto& x : s) {
        if (!fits(p().role, x.area)) return app_.error(x.name + ": this list is for another protocol");
        if (const std::string bad = check(x); !bad.empty()) return app_.error(x.name + ": " + bad);
      }
      app_.confirm("Replace the list with " + std::to_string(s.size()) + " signals?", "The " + std::to_string(p().signals.size()) + " signals here now are removed.", [this, s] {
        keep(s, std::vector<int>(s.size(), -1));
      });
    });
  }

  // ---------- running ----------

  void fault() {
    app_.pick("Simulate a fault", app_.engine->faults(), [this](int f) { if (app_.engine) app_.engine->set_fault(f); }, app_.engine->fault());
  }

  void toggle_writes() {
    Engine& e = *app_.engine;
    if (e.writes_on()) return e.set_writes(false), update(true);
    std::string detail;
    if (p().role == Role::PnController) {
      if (e.status().level == Status::Level::Waiting || e.status().level == Status::Level::Error) return app_.info("Not connected yet");
      detail = "The outputs of \"" + p().peer + "\" get the values in this list at once: ";
      const auto v = e.values();
      int n = 0;
      for (size_t i = 0; i < v.size(); ++i) {
        const Signal& s = p().signals[i];
        if (s.area != Area::PnOutput) continue;
        if (++n <= 3) detail += (n > 1 ? ", " : "") + s.name + " " + value_text(s, v[i].v);
      }
      detail += n > 3 ? " and " + std::to_string(n - 3) + " more. " : ". ";
    } else {
      detail = "Enter then writes a value to the real equipment. ";
      int n = 0;
      for (size_t i = 0; i < p().signals.size(); ++i) n += p().signals[i].wave != Wave::Manual && e.can_set(i);
      if (n) detail += std::to_string(n) + (n == 1 ? " signal changes" : " signals change") + " by itself and is written at once. ";
    }
    app_.confirm("Switch writing ON?", detail + "Real equipment can move. Make sure nobody is near it.", [this] {
      if (!live()) return;
      app_.engine->set_writes(true);
      if (!app_.engine->writes_on()) app_.error("The connection was lost. Writing stays off.");
      update(true);
    }, true);
  }

 public:
  bool on_key(const KeyEvent& k) override {
    if (box_.is_open()) return typing(k), true;
    const bool on = live();
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Tab && on) {
      page_ = (page_ + 1) % 3;
      lines_.select(0);
      return update(true), true;
    }
    const char c = k.key == Key::Char ? static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch))) : 0;
    if (page_ != 0) {
      if (k.key == Key::Enter && lines_.size()) return app_.show_text("Line", {lines_.rows()[static_cast<size_t>(lines_.selected())].text}, false), true;
      return lines_.handle_key(k);
    }
    const auto i = static_cast<size_t>(table_.selected());
    const bool any = i < p().signals.size();
    if (k.key == Key::Enter) return any ? set() : add_new(), true;
    if ((c >= '0' && c <= '9') || c == '-' || c == '.') return set(c), true;
    if (c == 'n') return add_new(), true;
    if (c == 'e' && any) return edit(i), true;
    if ((c == 'd' || k.key == Key::Delete || k.key == Key::Backspace) && any) return remove(i), true;
    if (c == 'm') return more(), true;
    if (c == 'w' && on && is_master(p().role)) return toggle_writes(), true;
    if (c == 't' && on && !app_.engine->faults().empty()) return fault(), true;
    return table_.handle_key(k);
  }

 private:
  store::Entry e_;
  Header header_;
  SignalTable table_;
  ListView lines_;
  KeyBar keys_;
  ValueBox box_;
  lv_obj_t *strip_, *dot_, *status_;
  int page_ = 0, tabs_page_ = -1;
  bool tabs_live_ = false;
  size_t editing_ = 0;
  uint32_t last_ = 0;
  uint64_t log_seen_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_signals_screen(App& app, const store::Entry& e) { return std::make_unique<SignalsScreen>(app, e); }

}  // namespace fieldrack::ui
