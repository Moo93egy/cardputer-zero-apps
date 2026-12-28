// Who has which address, a chosen address per device, and the settings of the address service.
#include <algorithm>
#include <cctype>
#include <iterator>

#include "ui/app.h"
#include "ui/form.h"

namespace sitebox::ui {
namespace {
using nlohmann::json;

std::string title_of(const json& d) {
  if (const std::string n = d.value("name", ""); !n.empty()) return n;
  const std::string mac = d.value("mac", ""), maker = d.value("maker", "");
  return maker.empty() ? mac : maker + " " + mac.substr(std::min<size_t>(9, mac.size()));
}

// `d`: a device from the list, or an empty one to add.
std::unique_ptr<Screen> make_device_form(App& app, const json& d, int64_t now) {
  const std::string mac = d.value("mac", ""), set = d.value("set", ""), ip = d.value("ip", ""), state = d.value("state", "");
  const bool add = mac.empty();
  std::vector<Field> f;
  if (add) f.push_back(text_field("mac", "Hardware address", "", "Printed on the device, like 00:80:63:12:34:56"));
  f.push_back(text_field("name", "Name", d.value("name", ""), "Only for you, on this screen"));
  f.push_back(choice_field("how", "Address", {"any free one", "a fixed one"}, add || !set.empty() || state == "asks" ? 1 : 0));
  f.push_back(text_field("ip", "Fixed address", set.empty() ? ip : set, "The device takes it when it asks the next time"));
  f.push_back(button_field("save", "Save"));
  if (!add) {
    f.push_back(button_field("forget", "Remove from the list"));
    if (const std::string p = d.value("problem", ""); !p.empty()) f.push_back(note_field("Problem: " + p));
    if (state == "asks") f.push_back(note_field("It waits for an address you choose (BOOTP)."));
    f.push_back(note_field(mac + (d.value("maker", "").empty() ? "" : "  " + d.value("maker", ""))));
    if (const std::string n = d.value("own_name", ""); !n.empty()) f.push_back(note_field("Calls itself " + n));
    if (const std::string v = d.value("vendor", ""); !v.empty()) f.push_back(note_field("Type: " + v));
    f.push_back(note_field("Last asked: " + ago(d.value("seen", int64_t{0}), now)));
  }
  auto form = std::make_unique<FormScreen>(app, add ? "Add a device" : title_of(d), std::move(f), [&app, mac, add](FormScreen& fs, const std::string& button) {
    const std::string m = add ? fs.value("mac") : mac, name = fs.value("name"), address = fs.choice("how") == 1 ? fs.value("ip") : "";
    const bool forget = button == "forget";
    if (!forget && fs.choice("how") == 1 && address.empty()) return fs.set_status("Type an address, like 192.168.50.20", true);
    fs.set_busy(true, "Saving...");
    app.change(fs.alive(), [m, name, address, forget, add](json& c) {
      auto& l = c["devices"];
      // A new one is only appended, so that the server says when it is in the list already.
      if (!add) for (size_t i = l.size(); i-- > 0;) if (l[i]["mac"] == m) l.erase(i);
      if (!forget && (add || !name.empty() || !address.empty())) l.push_back({{"mac", m}, {"name", name}, {"ip", address}});
    }, [&app, &fs, m, forget](const std::string& e) {
      fs.set_busy(false);
      if (!e.empty()) return fs.set_status(e, true);
      if (forget) app.ask(fs.alive(), {{"do", "forget"}, {"mac", m}}, [&app](json) { app.nav->pop(); });
      else app.info("Saved"), app.nav->pop();
    });
  });
  FormScreen* raw = form.get();
  raw->field("ip")->visible = [raw] { return raw->choice("how") == 1; };
  if (state == "asks") raw->focus("ip");
  raw->redraw();
  return form;
}

constexpr int kLeases[] = {600, 3600, 28800, 86400};

std::unique_ptr<Screen> make_address_settings(App& app) {
  const json& c = app.config;
  const int lease = c.value("lease", 3600);
  int which = 0;
  for (int i = 0; i < 4; ++i) if (lease >= kLeases[i]) which = i;
  const std::string range = app.status.value("range", ""), hint = range.empty() || !c.value("first", "").empty() ? "Empty: chosen for you" : "Empty: " + range;
  return std::make_unique<FormScreen>(app, "Addresses", std::vector<Field>{
      text_field("first", "First address", c.value("first", ""), hint),
      text_field("last", "Last address", c.value("last", ""), hint),
      choice_field("lease", "Valid for", {"10 minutes", "1 hour", "8 hours", "1 day"}, which, "Then the device asks again"),
      text_field("router", "Router", c.value("router", ""), "Told to the devices. Empty: there is none"),
      text_field("dns", "Name server", c.value("dns", ""), "Told to the devices. Empty: there is none"),
      text_field("bootfile", "Start file", c.value("bootfile", ""), "For devices that load a file when they start"),
      button_field("save", "Save"), note_field("Devices also learn that the Zero has the time and"), note_field("takes messages, while these are switched on.")},
      [&app](FormScreen& fs, const std::string&) {
    fs.set_busy(true, "Saving...");
    json n = {{"lease", kLeases[fs.choice("lease")]}};
    for (const char* k : {"first", "last", "router", "dns", "bootfile"}) n[k] = fs.value(k);
    app.change(fs.alive(), [n](json& to) { to.update(n); }, [&app, &fs](const std::string& e) {
      fs.set_busy(false);
      if (!e.empty()) return fs.set_status(e, true);
      app.info("Saved");
      app.nav->pop();
    });
  });
}

class DevicesScreen : public Screen {
 public:
  explicit DevicesScreen(App& app) : Screen(app), header_(root_, app.fonts, "Addresses"), list_(root_, app.fonts, 4, 21, 312, 133, 19) {
    header_.set_hint("N: add  S: settings");
    foot_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(foot_, 6, 155);
    lv_obj_set_size(foot_, 308, 14);
    lv_label_set_long_mode(foot_, LV_LABEL_LONG_MODE_DOTS);
    list_.set_empty_text("No device has asked yet.");
  }
  void on_show() override { refresh(); }
  void tick(uint32_t now) override {
    if (now - last_ >= 1000) refresh();
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) app_.nav->pop();
    else if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      if (i < items_.size()) app_.nav->push(make_device_form(app_, items_[i], now_));
    } else if (k.key == Key::Char && std::tolower(static_cast<unsigned char>(k.ch)) == 'n') app_.nav->push(make_device_form(app_, json::object(), now_));
    else if (k.key == Key::Char && std::tolower(static_cast<unsigned char>(k.ch)) == 's') app_.nav->push(make_address_settings(app_));
    else return list_.handle_key(k);
    return true;
  }

 private:
  void refresh() {
    last_ = app_.now;
    if (loading_) return;
    loading_ = true;
    app_.work->run(alive_, [l = app_.link] { return json{{"status", l->call({{"do", "status"}})}, {"devices", l->call({{"do", "devices"}})}}; }, [this](json r) {
      loading_ = false;
      if (!r["status"].value("ok", false) || !r["devices"].value("ok", false)) return app_.error(r["status"].value("error", "The service does not answer"));
      app_.status = r["status"];
      const json& s = app_.status["dhcp"];
      const std::string state = s["state"], other = s.value("other", ""), range = app_.status.value("range", "");
      lv_label_set_text(foot_, (!s.value("on", false) ? "Off. Switch it on with Space on the first screen." : state == "on" ? "Handing out " + range : !other.empty() ? "Unplug the other DHCP server (" + other + ") or switch it off" : s.value("text", "")).c_str());
      lv_obj_set_style_text_color(foot_, lv_color_hex(state == "problem" ? color::kBad : state == "waiting" ? color::kWarn : color::kDim), 0);
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      const std::string chosen = i < items_.size() ? items_[i].value("mac", "") : "";
      now_ = r["devices"].value("now", int64_t{0});
      items_ = r["devices"]["devices"].get<std::vector<json>>();
      // First those that wait for the person, then those with an address, then the rest.
      const auto rank = [](const json& d) { const std::string t = d["state"]; return t == "asks" || t == "problem" ? 0 : t == "has" || t == "offered" ? 1 : 2; };
      std::stable_sort(items_.begin(), items_.end(), [&](const json& a, const json& b) { return rank(a) < rank(b); });
      std::vector<ListView::Row> rows;
      for (const auto& d : items_) {
        const std::string t = d["state"];
        const uint32_t dot = t == "has" ? color::kGood : t == "asks" || t == "offered" ? color::kWarn : t == "problem" ? color::kBad : color::kStopped;
        rows.push_back({title_of(d), t == "asks" ? "wants an address" : t == "problem" ? "problem" : d.value("ip", ""), t == "away", dot, t == "asks" ? color::kWarn : t == "problem" ? color::kBad : 0});
      }
      list_.set_rows(std::move(rows), true);
      for (size_t n = 0; n < items_.size(); ++n) if (!chosen.empty() && items_[n]["mac"] == chosen) list_.select(static_cast<int>(n));
    });
  }

  Header header_;
  ListView list_;
  lv_obj_t* foot_;
  std::vector<json> items_;
  int64_t now_ = 0;
  uint32_t last_ = 0;
  bool loading_ = false;
};
}  // namespace

std::unique_ptr<Screen> make_devices_screen(App& app) { return std::make_unique<DevicesScreen>(app); }

}  // namespace sitebox::ui
