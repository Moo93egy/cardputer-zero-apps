// The networks behind the Zero.
#include <algorithm>

#include "ui/common.h"

namespace zerorouter::ui {
namespace {
constexpr int kLeases[] = {600, 3600, 28800, 86400};

json network_of(const App& app, int id) {
  for (const auto& n : app.config["networks"]) if (n["id"] == id) return n;
  return {};
}
std::function<void(json&)> put(int id, json v) {
  return [id, v = std::move(v)](json& c) {
    for (auto& x : c["networks"]) if (x["id"] == id) x.update(v);
  };
}

std::unique_ptr<Screen> make_name_form(App& app, const json& n) {
  return std::make_unique<FormScreen>(app, "Name and address", std::vector<Field>{text_field("name", "Name", n["name"]), text_field("address", "Zero's address", n["address"], "Machines use it as their router"), button_field("save", "Save")},
                                      [&app, id = n["id"].get<int>()](FormScreen& fs, const std::string&) { save_form(app, fs, put(id, {{"name", fs.value("name")}, {"address", fs.value("address")}})); });
}

std::unique_ptr<Screen> make_dhcp_form(App& app, const json& n) {
  int which = 0;
  for (int i = 0; i < 4; ++i) if (n["lease"].get<int>() >= kLeases[i]) which = i;
  auto form = std::make_unique<FormScreen>(app, "Give addresses", std::vector<Field>{
      toggle_field("dhcp", "Give addresses", n["dhcp"], "DHCP. Silent while another server is there"),
      text_field("first", "First address", n["first"], "Empty: chosen for you"), text_field("last", "Last address", n["last"], "Empty: chosen for you"),
      choice_field("lease", "Valid for", {"10 minutes", "1 hour", "8 hours", "1 day"}, which), button_field("save", "Save")},
      [&app, id = n["id"].get<int>()](FormScreen& fs, const std::string&) {
    save_form(app, fs, put(id, {{"dhcp", fs.on("dhcp")}, {"first", fs.value("first")}, {"last", fs.value("last")}, {"lease", kLeases[fs.choice("lease")]}}));
  });
  FormScreen* raw = form.get();
  for (const char* k : {"first", "last", "lease"}) raw->field(k)->visible = [raw] { return raw->on("dhcp"); };
  raw->redraw();
  return form;
}

std::unique_ptr<Screen> make_access_form(App& app, const json& n) {
  return std::make_unique<FormScreen>(app, "Who may reach what", std::vector<Field>{
      toggle_field("internet", "To internet", n["internet"], "Machines may use the internet side"),
      toggle_field("guest", "For guests", n["guest"], "Only the internet: not the Zero, not others"),
      toggle_field("reach", "To networks", n["reach"], "Machines may reach your other networks"),
      toggle_field("open", "From internet", n["open"], "The internet side may reach all machines"),
      toggle_field("no_gateway", "No router set", n["no_gateway"], "For machines that can't be given a router"), button_field("save", "Save")},
      [&app, id = n["id"].get<int>()](FormScreen& fs, const std::string&) {
    json v;
    for (const char* k : {"internet", "guest", "reach", "open", "no_gateway"}) v[k] = fs.on(k);
    save_form(app, fs, put(id, v));
  });
}

std::unique_ptr<Screen> make_limit_form(App& app, const json& n) {
  const auto number = [&](const char* k, const char* label, const char* hint) {
    Field f = text_field(k, label, n[k] == 0 ? "" : std::to_string(n[k].get<int>()), hint);
    f.digits_only = true;
    return f;
  };
  return std::make_unique<FormScreen>(app, "Speed limits", std::vector<Field>{number("limit", "Down, Mbit/s", "All machines together. Empty: no limit"), number("limit_up", "Up, Mbit/s", "All machines together. Empty: no limit"), button_field("save", "Save")},
                                      [&app, id = n["id"].get<int>()](FormScreen& fs, const std::string&) {
    json v;
    for (const char* k : {"limit", "limit_up"}) v[k] = fs.value(k).empty() ? 0 : std::stoi(fs.value(k).substr(0, 6));
    save_form(app, fs, put(id, v));
  });
}

std::string access_text(const json& n) {
  if (n["guest"].get<bool>()) return "guests";
  std::string t = n["internet"].get<bool>() ? "internet" : "no internet";
  if (n["reach"].get<bool>()) t += ", networks";
  if (n["open"].get<bool>()) t += ", open";
  return t;
}

std::unique_ptr<Screen> make_network_menu(App& app, int id) {
  return make_menu_screen(app, [&app, id](const Worker::Alive& alive) -> Menu {
    const json n = network_of(app, id);
    if (n.is_null()) return {};
    const auto deeper = [&app, id](std::unique_ptr<Screen> (*make)(App&, const json&)) {
      return [&app, id, make] {
        if (const json n = network_of(app, id); !n.is_null()) app.nav->push(make(app, n));
      };
    };
    const auto limit = [&](const char* k) { return n[k] == 0 ? std::string("none") : std::to_string(n[k].get<int>()); };
    const bool limits = n["limit"] != 0 || n["limit_up"] != 0;
    const size_t ports = n["ports"].size();
    return {n["name"], "Every network is kept apart from the others", {
        {"Name and address", n["address"], Icon::Networks, deeper(make_name_form)},
        {"Ports", ports == 1 ? "1 port" : std::to_string(ports) + " ports", Icon::Ports, [&app] { app.nav->push(make_ports_screen(app)); }},
        {"Give addresses", n["dhcp"].get<bool>() ? "on" : "off", Icon::Machines, deeper(make_dhcp_form)},
        {"Who may reach what", access_text(n), Icon::Rules, deeper(make_access_form)},
        {"Speed limits", limits ? limit("limit") + " down, " + limit("limit_up") + " up" : "none", Icon::Traffic, deeper(make_limit_form)},
        {"Remove this network", "", Icon::Off, [&app, alive, id, name = n["name"].get<std::string>()] {
          app.confirm("Remove " + name + "?", "Its ports are free again.", [&app, alive, id] {
            save_now(app, alive, [id](json& c) {
              auto& l = c["networks"];
              for (size_t i = l.size(); i-- > 0;) if (l[i]["id"] == id) l.erase(i);
            }, "Removed");
          }, true);
        }}}};
  });
}

class NetworksScreen : public LiveList {
 public:
  explicit NetworksScreen(App& app) : LiveList(app, "Networks", "N: add  Enter: open") {
    list_.set_empty_text("No network yet. Press N, or give a port a job.");
    fill();
  }

 protected:
  void refresh() override {
    app_.refresh(alive_, [this](bool ok) {
      loaded();
      if (ok) fill();
    });
  }
  void open(size_t i) override {
    if (i < app_.config["networks"].size()) app_.nav->push(make_network_menu(app_, app_.config["networks"][i]["id"]));
  }
  bool letter(char c) override {
    if (c != 'n') return false;
    const std::string outside = app_.status["outside"]["address"];
    app_.change(alive_, [outside](json& n) { add_network(n, outside); }, [this](const std::string& e) {
      if (!e.empty()) return app_.error(e);
      app_.info("Added. Give it a port on the Ports screen.");
      fill();
      list_.select(list_.size() - 1);
    });
    return true;
  }

 private:
  void fill() {
    if (!app_.config.is_object() || !app_.status.contains("networks")) return;
    std::vector<ListView::Row> rows;
    std::string note = "Every network is kept apart from the others";
    uint32_t c = color::kDim;
    // The settings name the networks: a new one is there before the next status.
    for (const auto& known : app_.config["networks"]) {
      json n = {{"name", known["name"]}, {"address", known["address"]}, {"up", false}, {"cables", 0}, {"dhcp", ""}};
      for (const auto& x : app_.status["networks"]) if (x["id"] == known["id"]) n = x;
      const bool up = n["up"], cables = n["cables"] != 0;
      rows.push_back({n["name"], n["address"], false, up && cables ? color::kGood : app_.status["on"].get<bool>() ? color::kWarn : color::kStopped, 0});
      if (n["dhcp"] == "other") note = n["name"].get<std::string>() + ": another DHCP server is there", c = color::kWarn;
    }
    foot(note, c);
    list_.set_rows(std::move(rows), true);
  }
};
}  // namespace

std::unique_ptr<Screen> make_networks_screen(App& app) { return std::make_unique<NetworksScreen>(app); }

}  // namespace zerorouter::ui
