// The ports: which one is the internet side, which ones belong to a network, VLANs, and the hotspot.
#include <algorithm>

#include "ui/common.h"

namespace zerorouter::ui {
namespace {

std::unique_ptr<Screen> make_outside_form(App& app) {
  const json o = app.config["out"];
  auto form = std::make_unique<FormScreen>(app, "Internet side", std::vector<Field>{
      choice_field("how", "Address", {"from the network (DHCP)", "a fixed one"}, o.value("fixed", false) ? 1 : 0, "Fixed: for a cable only"),
      text_field("address", "Zero's address", o.value("address", ""), "Like 10.0.0.5/24"), text_field("gateway", "Router", o.value("gateway", ""), "The next router there. Empty: none"),
      text_field("dns", "Name server", o.value("dns", ""), "Like 9.9.9.9. Empty: none"),
      toggle_field("nat", "Hide machines", o.value("nat", true), "NAT: machines share the Zero's address"),
      toggle_field("main", "Zero uses it", o.value("main", true), "Off: the Zero itself stays on its Wi-Fi"),
      toggle_field("ssh", "SSH from there", o.value("ssh", true), "Lets you reach the Zero from this side"), button_field("save", "Save")},
      [&app](FormScreen& fs, const std::string&) {
    json n = {{"fixed", fs.choice("how") == 1}, {"nat", fs.on("nat")}, {"main", fs.on("main")}, {"ssh", fs.on("ssh")}};
    for (const char* k : {"address", "gateway", "dns"}) n[k] = fs.value(k);
    save_form(app, fs, [n](json& c) { c["out"].update(n); });
  });
  FormScreen* raw = form.get();
  for (const char* k : {"address", "gateway", "dns"}) raw->field(k)->visible = [raw] { return raw->choice("how") == 1; };
  raw->redraw();
  return form;
}

std::unique_ptr<Screen> make_vlan_form(App& app, const std::string& base, const std::string& label) {
  auto f = text_field("id", "VLAN number", "", "1 to 4094, as the switch sends it (tagged)");
  f.digits_only = true;
  return std::make_unique<FormScreen>(app, "Add a VLAN", std::vector<Field>{note_field("On " + label), f, button_field("save", "Add")}, [&app, base](FormScreen& fs, const std::string&) {
    const std::string id = fs.value("id");
    if (id.empty() || id.size() > 4) return fs.set_status("A VLAN number is between 1 and 4094", true);
    save_form(app, fs, [key = base + "/" + std::to_string(std::stoi(id))](json& c) { c["vlans"].push_back(key); }, "Added. Now choose what it does.");
  });
}

std::unique_ptr<Screen> make_port_form(App& app, const json& p) {
  const std::string key = p["key"], label = p["label"], job = p["job"];
  const bool wifi = p["wifi"], vlan = p["vlan"] != 0;
  std::vector<std::string> jobs{"not used", "internet side", "backup internet"};
  std::vector<int> ids;
  int now = job == "out" ? 1 : job == "backup" ? 2 : 0;
  for (const auto& n : app.config["networks"]) {
    if (std::to_string(n["id"].get<int>()) == job) now = static_cast<int>(jobs.size());
    jobs.push_back(n["name"]), ids.push_back(n["id"]);
  }
  if (jobs.size() < 12) jobs.push_back("a new network");
  json spot = {{"name", "ZeroRouter"}, {"password", ""}, {"five", false}};
  for (const auto& h : app.config["hotspots"]) if (h["port"] == key) spot = h;
  std::vector<Field> f{choice_field("job", "This port is", jobs, now, "Left and right change it")};
  if (wifi) {
    const json o = app.config["out"];
    f.push_back(text_field("join", "Wi-Fi to join", o.value("wifi_name", ""), p["built_in"].get<bool>() ? "Empty: the one the Zero is in" : "Empty: one that the Zero knows"));
    f.push_back(text_field("join_key", "Its password", o.value("wifi_password", "")));
    f.push_back(button_field("look", "Look for Wi-Fi networks"));
    f.push_back(text_field("name", "Wi-Fi name", spot["name"], "The hotspot's name"));
    f.push_back(text_field("password", "Password", spot["password"], "8 characters or more"));
    f.push_back(choice_field("band", "Band", {"2.4 GHz", "5 GHz"}, spot["five"].get<bool>() ? 1 : 0));
    auto channel = text_field("channel", "Channel", spot.value("channel", 0) ? std::to_string(spot["channel"].get<int>()) : "", "Empty: automatic");
    channel.digits_only = true;
    f.push_back(channel);
    f.push_back(toggle_field("hidden", "Hidden", spot.value("hidden", false), "The name is not shown to others"));
  }
  f.push_back(button_field("save", "Save"));
  if (!wifi && !vlan) f.push_back(button_field("vlan", "Add a VLAN on this port"));
  if (vlan) f.push_back(button_field("remove", "Remove this VLAN"));
  if (wifi && p["built_in"].get<bool>()) f.push_back(note_field("As a hotspot it leaves the Wi-Fi it is in now."));
  if (p.value("ap", -1) == 0) f.push_back(note_field("This one can't be a hotspot, only join."));
  if (const std::string m = p["model"].get<std::string>() + (p["driver"] == "" ? "" : " (" + p["driver"].get<std::string>() + ")"); !m.empty()) f.push_back(note_field(m));
  f.push_back(note_field(key.substr(0, key.find('/')) + (p["iface"].get<std::string>().empty() ? ", not plugged in" : ", " + p["iface"].get<std::string>())));
  auto form = std::make_unique<FormScreen>(app, label, std::move(f), [&app, key, label, ids, wifi](FormScreen& fs, const std::string& button) {
    if (button == "vlan") return app.nav->replace(make_vlan_form(app, key, label));
    if (button == "look") {
      return choose_wifi(app, fs.alive(), key, [&fs](const std::string& name, bool open) {
        fs.field("join")->value = name, fs.field("join_key")->value.clear();
        fs.focus(open ? "save" : "join_key");
      });
    }
    if (button == "remove") {
      return save_form(app, fs, [key](json& c) {
        free_port(c, key);
        c["vlans"].erase(std::remove(c["vlans"].begin(), c["vlans"].end(), json(key)), c["vlans"].end());
      }, "Removed");
    }
    const int to = fs.choice("job");
    json spot;
    const std::string channel = wifi ? fs.value("channel") : "", join = wifi ? fs.value("join") : "", join_key = wifi ? fs.value("join_key") : "";
    if (wifi && to > 2) spot = {{"port", key}, {"name", fs.value("name")}, {"password", fs.value("password")}, {"five", fs.choice("band") == 1}, {"channel", channel.empty() ? 0 : std::stoi(channel.substr(0, 4))}, {"hidden", fs.on("hidden")}};
    const std::string outside = app.status["outside"]["address"];
    save_form(app, fs, [=](json& c) {
      free_port(c, key);
      if (to == 0) return;
      if (to < 3) {
        c["out"][to == 1 ? "port" : "backup"] = key;
        if (wifi) c["out"]["wifi_name"] = join, c["out"]["wifi_password"] = join_key;
        return;
      }
      if (wifi) {
        auto& l = c["hotspots"];
        for (size_t i = l.size(); i-- > 0;) if (l[i]["port"] == key) l.erase(i);
        l.push_back(spot);
      }
      const int id = static_cast<size_t>(to - 3) < ids.size() ? ids[static_cast<size_t>(to - 3)] : add_network(c, outside);
      for (auto& n : c["networks"]) if (n["id"] == id) n["ports"].push_back(key);
    });
  });
  if (wifi) {
    FormScreen* raw = form.get();
    for (const char* k : {"name", "password", "band", "channel", "hidden"}) raw->field(k)->visible = [raw] { return raw->choice("job") > 2; };
    for (const char* k : {"join", "join_key", "look"}) raw->field(k)->visible = [raw] { return raw->choice("job") == 1 || raw->choice("job") == 2; };
    raw->redraw();
  }
  return form;
}

class PortsScreen : public LiveList {
 public:
  explicit PortsScreen(App& app) : LiveList(app, "Ports", "Enter: change") {
    foot("Enter: choose what a port does");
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
    if (i < ports_.size()) app_.nav->push(make_port_form(app_, ports_[i]));
    else app_.nav->push(make_outside_form(app_));
  }

 private:
  void fill() {
    if (!app_.status.is_object() || !app_.status.contains("ports")) return;
    ports_ = app_.status["ports"].get<std::vector<json>>();
    std::vector<ListView::Row> rows;
    for (const auto& p : ports_) {
      const bool here = p["here"], cable = p["cable"], used = p["job"] != "";
      const std::string state = !here ? " (not plugged in)" : cable || p["wifi"].get<bool>() ? "" : " (no cable)";
      rows.push_back({p["label"].get<std::string>() + state, job_text(app_, p["key"]), !here, 0, used ? color::kAccent : 0});
      rows.back().icon = port_icon(p), rows.back().icon_color = cable ? color::kGood : here ? color::kStopped : color::kWarn;
    }
    rows.push_back({"Internet side settings", app_.config["out"].value("fixed", false) ? "fixed address" : "DHCP", false, 0, 0});
    rows.back().icon = Icon::Settings;
    list_.set_rows(std::move(rows), true);
  }
  std::vector<json> ports_;
};
}  // namespace

std::unique_ptr<Screen> make_ports_screen(App& app) { return std::make_unique<PortsScreen>(app); }

}  // namespace zerorouter::ui
