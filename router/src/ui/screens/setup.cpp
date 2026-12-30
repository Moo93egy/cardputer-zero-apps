// The guided setup: where the internet comes from, where the machines are, start. Every step has an answer already, so
// that Enter three times is enough.
#include <algorithm>

#include "ui/common.h"

namespace zerorouter::ui {
namespace {

class SetupScreen : public Screen {
 public:
  explicit SetupScreen(App& app) : Screen(app), header_(root_, app.fonts, "Set up"), list_(root_, app.fonts, 4, 43, 312, 105, 21) {
    ask_ = make_label(root_, app.fonts.bold, color::kText, "");
    lv_obj_set_pos(ask_, 8, 23);
    note_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(note_, 8, 151);
    lv_obj_set_size(note_, 304, 14);
    lv_label_set_long_mode(note_, LV_LABEL_LONG_MODE_DOTS);
    const json s = app.status.value("suggestion", json::object());
    from_ = s.value("from", ""), to_ = s.value("to", std::vector<std::string>{});
    for (const auto& h : app.config["hotspots"]) spot_ = {{"name", h["name"]}, {"password", h["password"]}, {"five", h["five"]}};
    show(0);
  }

  bool on_key(const KeyEvent& k) override {
    if (busy_) return true;
    if (k.key == Key::Esc) {
      if (step_ == 0) app_.nav->pop();
      else show(step_ - 1);
      return true;
    }
    const auto row = static_cast<size_t>(std::max(list_.selected(), 0));
    if (step_ < 2 && row >= ports_.size() && k.key == Key::Enter) return explain_asleep(app_, row - ports_.size()), true;
    if (step_ == 0) {
      if (k.key == Key::Enter && row < ports_.size()) return take_from(ports_[row], false), true;
      if (k.key == Key::Char && (k.ch == 'w' || k.ch == 'W') && row < ports_.size() && ports_[row]["wifi"].get<bool>()) return take_from(ports_[row], true), true;
    } else if (step_ == 1 && row < ports_.size()) {
      if (k.key == Key::Char && k.ch == ' ') return tick_port(ports_[row]), true;
      if (k.key == Key::Enter) {
        if (to_.empty()) tick_port(ports_[row]);
        else after_to();
        return true;
      }
    } else if (step_ == 2 && k.key == Key::Enter) {
      return start(), true;
    }
    return list_.handle_key(k);
  }

 private:
  const json* port(const std::string& key) const {
    for (const auto& p : app_.status["ports"]) if (p["key"] == key) return &p;
    return nullptr;
  }
  bool chosen(const std::string& key) const { return std::find(to_.begin(), to_.end(), key) != to_.end(); }

  void show(int step) {
    step_ = step;
    header_.set_hint("Step " + std::to_string(step + 1) + " of 3");
    std::vector<ListView::Row> rows;
    ports_.clear();
    int select = 0;
    if (step < 2) {
      for (const auto& p : app_.status["ports"]) {
        if (p["vlan"] != 0 || !p["here"].get<bool>() || (step == 1 && p["key"] == from_)) continue;
        const bool wifi = p["wifi"], cable = p["cable"], net = p["internet"];
        const std::string key = p["key"], network = p.value("network", "");
        ListView::Row r{p["label"], "", false, 0, 0};
        r.icon = port_icon(p);
        if (step == 0) {
          if (key == from_) select = static_cast<int>(rows.size());
          r.right = net ? (network.empty() ? "internet found" : network) : wifi ? "choose a Wi-Fi" : cable ? "no internet yet" : "no cable";
          r.right_color = r.icon_color = net ? color::kGood : color::kDim;
        } else {
          const bool on = chosen(key);
          r.icon = on ? Icon::Check : port_icon(p), r.icon_color = on ? color::kGood : color::kDim;
          r.right = wifi ? (p.value("ap", -1) == 0 ? "can't be a hotspot" : "as a hotspot") : cable ? "cable in" : "no cable yet";
          r.right_color = on ? color::kGood : 0;
        }
        rows.push_back(r), ports_.push_back(p);
      }
    }
    if (step < 2) add_asleep(app_, rows);
    if (step == 0) lv_label_set_text(ask_, "Where does the internet come from?"), note("Enter: take it   W: another Wi-Fi");
    if (step == 1) lv_label_set_text(ask_, "Where are your machines?"), note("Space: choose, more than one if you like   Enter: next");
    if (step == 2) {
      lv_label_set_text(ask_, "Ready. Enter switches the router on.");
      const auto line = [&](Icon i, const std::string& what, const std::string& value) {
        ListView::Row r{what, value, false, 0, color::kText};
        r.icon = i, r.icon_color = color::kAccent;
        rows.push_back(r);
      };
      const json* f = port(from_);
      const std::string label = f ? (*f)["label"].get<std::string>() : from_;
      const std::string net = !wifi_name_.empty() ? wifi_name_ : f ? f->value("network", "") : "";
      line(Icon::Globe, "Internet", net.empty() ? label : label + ", " + net);
      bool leaves = false;
      std::string where;
      for (const auto& k : to_) {
        const json* p = port(k);
        if (p && (*p)["wifi"].get<bool>()) leaves = leaves || (*p)["internet"].get<bool>();
        else if (p) where += (where.empty() ? "" : ", ") + (*p)["label"].get<std::string>();
      }
      if (!where.empty()) line(Icon::Machines, "Machines", to_.size() > 2 ? std::to_string(to_.size()) + " ports" : where);
      if (hotspot()) line(Icon::Wifi, "Hotspot", spot_.value("name", ""));
      line(Icon::Check, "Addresses", "given out by the Zero");
      if (!app_.status["web"]["password"].get<bool>() && app_.web_password.empty()) app_.web_password = new_password();
      line(Icon::Web, "Web page password", app_.web_password.empty() ? "the one you chose" : app_.web_password);
      note(leaves ? "The Zero leaves the Wi-Fi it is in, to be a hotspot" : "You can change everything later");
    }
    list_.set_empty_text(step == 1 ? "No other port. Plug a USB Ethernet adapter in, then open this again." : "No port found");
    list_.set_rows(std::move(rows));
    list_.select(select);
  }
  void note(const std::string& t, bool bad = false) {
    lv_label_set_text(note_, t.c_str());
    lv_obj_set_style_text_color(note_, lv_color_hex(bad ? color::kBad : color::kDim), 0);
  }

  void take_from(const json& p, bool other) {
    const std::string key = p["key"];
    const auto next = [this, key] {
      from_ = key;
      to_.erase(std::remove(to_.begin(), to_.end(), key), to_.end());
      show(1);
    };
    if (key != from_) wifi_name_.clear(), wifi_password_.clear();
    if (!p["wifi"].get<bool>() || (p["internet"].get<bool>() && !other)) return next();
    choose_wifi(app_, alive_, key, [this, next](const std::string& name, bool open) {
      if (open) return wifi_name_ = name, wifi_password_.clear(), next();
      app_.nav->push(std::make_unique<FormScreen>(app_, name, std::vector<Field>{text_field("password", "Password", "", "The Wi-Fi's password"), button_field("save", "Join")}, [this, name, next](FormScreen& fs, const std::string&) {
        if (fs.value("password").size() < 8) return fs.set_status("It has at least 8 characters", true);
        wifi_name_ = name, wifi_password_ = fs.value("password");
        app_.nav->pop();
        next();
      }));
    });
  }

  void tick_port(const json& p) {
    const std::string key = p["key"];
    if (chosen(key)) to_.erase(std::remove(to_.begin(), to_.end(), key), to_.end());
    else if (p["wifi"].get<bool>() && p.value("ap", -1) == 0) return note("This Wi-Fi can only join others, not be a hotspot", true);
    else to_.push_back(key);
    const int row = list_.selected();
    show(1);
    list_.select(row);
  }
  bool hotspot() const {
    return std::any_of(to_.begin(), to_.end(), [&](const std::string& k) { const json* p = port(k); return p && (*p)["wifi"].get<bool>(); });
  }
  void after_to() {
    if (!hotspot()) return show(2);
    bool five = false;
    for (const auto& k : to_) if (const json* p = port(k)) five = five || p->value("five", false);
    std::vector<Field> f{text_field("name", "Name", spot_.value("name", "ZeroRouter")), text_field("password", "Password", spot_.value("password", new_password()), "8 characters or more")};
    if (five) f.push_back(choice_field("band", "Band", {"2.4 GHz, reaches farther", "5 GHz, faster"}, spot_.value("five", false) ? 1 : 0));
    f.push_back(button_field("save", "Next"));
    app_.nav->push(std::make_unique<FormScreen>(app_, "Your hotspot", std::move(f), [this](FormScreen& fs, const std::string&) {
      if (fs.value("name").empty()) return fs.focus("name"), fs.set_status("Give it a name", true);
      if (fs.value("password").size() < 8) return fs.focus("password"), fs.set_status("The password needs at least 8 characters", true);
      spot_ = {{"name", fs.value("name")}, {"password", fs.value("password")}, {"five", fs.choice("band") == 1}};
      app_.nav->pop();
      show(2);
    }));
  }

  void start() {
    json r = {{"do", "setup"}, {"from", from_}, {"to", to_}, {"web", true}};
    if (!wifi_name_.empty()) r["wifi_name"] = wifi_name_, r["wifi_password"] = wifi_password_;
    if (hotspot()) r["hotspot"] = spot_;
    if (!app_.status["web"]["password"].get<bool>()) r["web_password"] = app_.web_password;
    busy_ = true;
    note("Switching on...");
    app_.ask(alive_, r, [this](json a) {
      busy_ = false;
      if (!a.value("ok", false)) return note(a.value("error", "That did not work"), true);
      app_.status = a;
      app_.start_helper(alive_);
      app_.refresh(alive_, [this](bool) { app_.nav->replace(make_connect_screen(app_)); });
    });
  }

  Header header_;
  ListView list_;
  lv_obj_t *ask_, *note_;
  std::vector<json> ports_;
  std::string from_, wifi_name_, wifi_password_;
  std::vector<std::string> to_;
  json spot_ = json::object();
  int step_ = 0;
  bool busy_ = false;
};
}  // namespace

std::unique_ptr<Screen> make_setup_screen(App& app) { return std::make_unique<SetupScreen>(app); }

}  // namespace zerorouter::ui
