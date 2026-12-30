// The ports: which one is the internet side, which ones belong to a network, VLANs, and the hotspot.
#include <algorithm>

#include "ui/common.h"

namespace zerorouter::ui {
namespace {

json port_of(const App& app, const std::string& key) {
  for (const auto& p : app.status["ports"]) if (p["key"] == key) return p;
  return {};
}

std::unique_ptr<Screen> make_address_form(App& app) {
  const json o = app.config["out"];
  auto form = std::make_unique<FormScreen>(app, "Address on this side", std::vector<Field>{
      choice_field("how", "Address", {"from the network (DHCP)", "a fixed one"}, o.value("fixed", false) ? 1 : 0, "Fixed: for a cable only"),
      text_field("address", "Zero's address", o.value("address", ""), "Like 10.0.0.5/24"), text_field("gateway", "Router", o.value("gateway", ""), "The next router there. Empty: none"),
      text_field("dns", "Name server", o.value("dns", ""), "Like 9.9.9.9. Empty: none"), button_field("save", "Save")},
      [&app](FormScreen& fs, const std::string&) {
    json n = {{"fixed", fs.choice("how") == 1}};
    for (const char* k : {"address", "gateway", "dns"}) n[k] = fs.value(k);
    save_form(app, fs, [n](json& c) { c["out"].update(n); });
  });
  FormScreen* raw = form.get();
  for (const char* k : {"address", "gateway", "dns"}) raw->field(k)->visible = [raw] { return raw->choice("how") == 1; };
  raw->redraw();
  return form;
}

std::unique_ptr<Screen> make_sharing_form(App& app) {
  const json o = app.config["out"];
  return std::make_unique<FormScreen>(app, "Sharing and access", std::vector<Field>{
      toggle_field("nat", "Hide machines", o.value("nat", true), "NAT: machines share the Zero's address"),
      toggle_field("main", "Zero uses it", o.value("main", true), "Off: the Zero itself stays on its Wi-Fi"),
      toggle_field("ssh", "SSH from there", o.value("ssh", true), "Lets you reach the Zero from this side"), button_field("save", "Save")},
      [&app](FormScreen& fs, const std::string&) {
    save_form(app, fs, [n = json{{"nat", fs.on("nat")}, {"main", fs.on("main")}, {"ssh", fs.on("ssh")}}](json& c) { c["out"].update(n); });
  });
}

std::unique_ptr<Screen> make_vlan_form(App& app, const std::string& base, const std::string& label) {
  auto f = text_field("id", "VLAN number", "", "1 to 4094, as the switch sends it (tagged)");
  f.digits_only = true;
  return std::make_unique<FormScreen>(app, "Add a VLAN", std::vector<Field>{note_field("On " + label), f, button_field("save", "Add")}, [&app, base](FormScreen& fs, const std::string&) {
    const std::string id = fs.value("id");
    if (id.empty() || id.size() > 4) return fs.set_status("A VLAN number is between 1 and 4094", true);
    save_form(app, fs, [key = base + "/" + std::to_string(std::stoi(id))](json& c) { c["vlans"].push_back(key); }, "Added. It is on the list of ports.");
  });
}

// What a port can be: 0 nothing, 1 the internet side, 2 its backup, then the networks, and at last a new one.
struct Jobs {
  std::vector<std::string> names{"not used", "internet side", "backup internet"};
  std::vector<int> ids;
  int now = 0;
};
Jobs jobs_for(const App& app, const std::string& key) {
  Jobs j;
  const json& c = app.config;
  if (c["out"].value("port", "") == key) j.now = 1;
  else if (c["out"].value("backup", "") == key) j.now = 2;
  for (const auto& n : c["networks"]) {
    for (const auto& p : n["ports"]) if (p == key) j.now = static_cast<int>(j.names.size());
    j.names.push_back(n["name"]), j.ids.push_back(n["id"]);
  }
  if (j.names.size() < 12) j.names.push_back("a new network");
  return j;
}
// Gives the port its job. `id` is the network's number, 0 for a new one.
void give_job(json& c, const std::string& key, int to, int id, const std::string& outside) {
  free_port(c, key);
  if (to == 0) return;
  if (to < 3) {
    c["out"][to == 1 ? "port" : "backup"] = key;
    return;
  }
  if (!id) id = add_network(c, outside);
  for (auto& n : c["networks"]) if (n["id"] == id) n["ports"].push_back(key);
}

json hotspot_of(const json& c, const std::string& key) {
  for (const auto& h : c["hotspots"]) if (h["port"] == key) return h;
  return {{"port", key}, {"name", "ZeroRouter"}, {"password", ""}, {"five", false}, {"channel", 0}, {"hidden", false}};
}
void put_hotspot(json& c, const std::string& key, const json& v) {
  json h = hotspot_of(c, key);
  h.update(v);
  auto& l = c["hotspots"];
  for (size_t i = l.size(); i-- > 0;) if (l[i]["port"] == key) l.erase(i);
  l.push_back(h);
}

// `job` is what else to save: the port's new job, or nothing.
std::unique_ptr<Screen> make_hotspot_form(App& app, const std::string& key, std::function<void(json&)> job) {
  const json h = hotspot_of(app.config, key), p = port_of(app, key);
  std::vector<Field> f{text_field("name", "Wi-Fi name", h["name"], "The hotspot's name"), text_field("password", "Password", h["password"], "8 characters or more"), button_field("save", "Save")};
  if (p.value("built_in", false)) f.push_back(note_field("As a hotspot it leaves the Wi-Fi it is in now."));
  if (p.value("ap", -1) == 0) f.push_back(note_field("This one can't be a hotspot, only join."));
  return std::make_unique<FormScreen>(app, "Hotspot", std::move(f), [&app, key, job](FormScreen& fs, const std::string&) {
    save_form(app, fs, [key, job, v = json{{"name", fs.value("name")}, {"password", fs.value("password")}}](json& c) {
      if (job) job(c);
      put_hotspot(c, key, v);
    });
  });
}

std::unique_ptr<Screen> make_radio_form(App& app, const std::string& key) {
  const json h = hotspot_of(app.config, key);
  auto channel = text_field("channel", "Channel", h.value("channel", 0) ? std::to_string(h["channel"].get<int>()) : "", "Empty: automatic");
  channel.digits_only = true;
  return std::make_unique<FormScreen>(app, "Band and channel", std::vector<Field>{choice_field("band", "Band", {"2.4 GHz", "5 GHz"}, h["five"].get<bool>() ? 1 : 0, "5 GHz is faster, 2.4 GHz reaches farther"), channel,
                                      toggle_field("hidden", "Hidden", h.value("hidden", false), "The name is not shown to others"), button_field("save", "Save")},
                                      [&app, key](FormScreen& fs, const std::string&) {
    const std::string c = fs.value("channel");
    save_form(app, fs, [key, v = json{{"five", fs.choice("band") == 1}, {"channel", c.empty() ? 0 : std::stoi(c.substr(0, 4))}, {"hidden", fs.on("hidden")}}](json& n) { put_hotspot(n, key, v); });
  });
}

std::unique_ptr<Screen> make_join_form(App& app, const std::string& key, std::function<void(json&)> job) {
  const json o = app.config["out"];
  return std::make_unique<FormScreen>(app, "Wi-Fi to join", std::vector<Field>{
      text_field("join", "Wi-Fi name", o.value("wifi_name", ""), port_of(app, key).value("built_in", false) ? "Empty: the one the Zero is in" : "Empty: one that the Zero knows"),
      text_field("join_key", "Its password", o.value("wifi_password", "")), button_field("look", "Look for Wi-Fi networks"), button_field("save", "Save")},
      [&app, key, job](FormScreen& fs, const std::string& button) {
    if (button == "look") {
      return choose_wifi(app, fs.alive(), key, [&fs](const std::string& name, bool open) {
        fs.field("join")->value = name, fs.field("join_key")->value.clear();
        fs.focus(open ? "save" : "join_key");
      });
    }
    save_form(app, fs, [job, v = json{{"wifi_name", fs.value("join")}, {"wifi_password", fs.value("join_key")}}](json& c) {
      if (job) job(c);
      c["out"].update(v);
    });
  });
}

void choose_job(App& app, const Worker::Alive& alive, const std::string& key, bool wifi) {
  const Jobs j = jobs_for(app, key);
  app.nav->push(make_picker_screen(app, "Use this port for", j.names, [&app, alive, key, wifi, j](int to) {
    if (to == j.now) return;
    const int id = to >= 3 && static_cast<size_t>(to - 3) < j.ids.size() ? j.ids[static_cast<size_t>(to - 3)] : 0;
    const std::string outside = app.status["outside"]["address"];
    const auto job = [key, to, id, outside](json& c) { give_job(c, key, to, id, outside); };
    // Wi-Fi needs a name first, unless it already is a hotspot.
    if (wifi && to >= 3 && hotspot_of(app.config, key)["password"] == "") return app.nav->push(make_hotspot_form(app, key, job));
    if (wifi && (to == 1 || to == 2)) return app.nav->push(make_join_form(app, key, job));
    save_now(app, alive, job);
  }, j.now));
}

std::unique_ptr<Screen> make_port_menu(App& app, const std::string& key) {
  return make_menu_screen(app, [&app, key](const Worker::Alive& alive) -> Menu {
    const json p = port_of(app, key), &c = app.config;
    if (p.is_null()) return {};
    const std::string label = p["label"], job = p["job"], iface = p["iface"];
    const bool wifi = p["wifi"], vlan = p["vlan"] != 0, out = job == "out", backup = job == "backup";
    Menu m{label, p["here"].get<bool>() ? "" : "Not plugged in", {}};
    m.lines.push_back({"Use it for", job_text(app, key), port_icon(p), [&app, alive, key, wifi] { choose_job(app, alive, key, wifi); }});
    if (wifi && (out || backup)) {
      const std::string name = c["out"].value("wifi_name", "");
      m.lines.push_back({"Wi-Fi to join", name.empty() ? "one the Zero knows" : name, Icon::Wifi, [&app, key] { app.nav->push(make_join_form(app, key, nullptr)); }});
    }
    if (wifi && !job.empty() && !out && !backup) {
      const json h = hotspot_of(c, key);
      m.lines.push_back({"Hotspot name and password", h["name"], Icon::Wifi, [&app, key] { app.nav->push(make_hotspot_form(app, key, nullptr)); }});
      m.lines.push_back({"Band and channel", std::string(h["five"].get<bool>() ? "5 GHz" : "2.4 GHz") + (h.value("channel", 0) ? ", " + std::to_string(h["channel"].get<int>()) : ""), Icon::Settings, [&app, key] { app.nav->push(make_radio_form(app, key)); }});
    }
    if (out) {
      m.lines.push_back({"Address on this side", c["out"].value("fixed", false) ? "fixed" : "DHCP", Icon::Globe, [&app] { app.nav->push(make_address_form(app)); }});
      m.lines.push_back({"Sharing and access", c["out"].value("nat", true) ? "machines hidden" : "no NAT", Icon::Rules, [&app] { app.nav->push(make_sharing_form(app)); }});
    }
    if (!wifi && !vlan) m.lines.push_back({"Add a VLAN", "", Icon::Networks, [&app, key, label] { app.nav->push(make_vlan_form(app, key, label)); }});
    if (vlan) {
      m.lines.push_back({"Remove this VLAN", "", Icon::Off, [&app, alive, key] {
        save_now(app, alive, [key](json& n) {
          free_port(n, key);
          n["vlans"].erase(std::remove(n["vlans"].begin(), n["vlans"].end(), json(key)), n["vlans"].end());
        }, "Removed");
      }});
    }
    m.lines.push_back({"About this port", p["speed"].get<int>() ? std::to_string(p["speed"].get<int>()) + " Mbit/s" : "", Icon::Bolt, [&app, p, key, label, iface, wifi] {
      const auto or_none = [](const std::string& v) { return v.empty() ? std::string("unknown") : v; };
      app.show_text(label, "Device: " + or_none(p["model"]) + "\nDriver: " + or_none(p["driver"]) + "\nInterface: " + (iface.empty() ? "not plugged in" : iface) + "\nHardware: " + key.substr(0, key.find('/')) +
                               "\nIn: " + speed_text(p["in"]) + ", out: " + speed_text(p["out"]) + (wifi ? std::string("\nCan be a hotspot: ") + (p.value("ap", -1) == 0 ? "no" : p.value("ap", -1) == 1 ? "yes" : "not known yet") : ""));
    }});
    return m;
  });
}

class PortsScreen : public LiveList {
 public:
  explicit PortsScreen(App& app) : LiveList(app, "Ports", "Enter: open") {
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
    if (i < ports_.size()) return app_.nav->push(make_port_menu(app_, ports_[i]["key"]));
    explain_asleep(app_, i - ports_.size());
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
    add_asleep(app_, rows);
    list_.set_rows(std::move(rows), true);
  }
  std::vector<json> ports_;
};
}  // namespace

std::unique_ptr<Screen> make_ports_screen(App& app) { return std::make_unique<PortsScreen>(app); }

}  // namespace zerorouter::ui
