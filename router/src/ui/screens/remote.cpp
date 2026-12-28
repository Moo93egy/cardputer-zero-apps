// Access from home: what to share through Tailscale, for how long, and how to get there.
#include <algorithm>

#include "net/ip.h"
#include "ui/common.h"

namespace zerorouter::ui {
namespace {
constexpr int kHours[] = {1, 4, 8, 24, 168, 0};
const std::vector<std::string> kHourNames{"1 hour", "4 hours", "8 hours", "1 day", "1 week", "until I switch it off"};
constexpr const char* kKeep = "Opens again with the router";

std::string machine_name(const json& m) {
  for (const char* k : {"name", "own_name", "maker"}) if (const std::string n = m.value(k, ""); !n.empty()) return n;
  return m.value("ip", "");
}

std::unique_ptr<Screen> make_door_form(App& app) {
  auto port = text_field("port", "Its port", "", "80 web page, 102 S7, 502 Modbus, 22 SSH"), at = text_field("at", "Port at the Zero", "", "Empty: the same number");
  port.digits_only = at.digits_only = true;
  return std::make_unique<FormScreen>(app, "One port of a machine", std::vector<Field>{text_field("ip", "Machine", "", "Its address, like 192.168.10.20"), port, at, choice_field("kind", "Kind", {"TCP", "UDP"}, 0, "Nearly everything uses TCP"), button_field("save", "Share")},
                                      [&app](FormScreen& fs, const std::string&) {
    const auto number = [&](const char* k) { return fs.value(k).empty() ? 0 : std::stoi(fs.value(k).substr(0, 6)); };
    if (!number("port")) return fs.set_status("Type the machine's port, like 80", true);
    save_form(app, fs, [v = json{{"ip", fs.value("ip")}, {"port", number("port")}, {"at", number("at")}, {"udp", fs.choice("kind") == 1}}](json& c) { c["remote"]["shares"].push_back(v); }, "Shared");
  });
}

void share(App& app, const Worker::Alive& alive) {
  app.ask(alive, {{"do", "machines"}}, [&app, alive](json r) {
    if (!r.value("ok", false)) return app.error(r.value("error", ""));
    std::vector<std::string> names{"One port of a machine..."};
    std::vector<json> what{json()};
    std::vector<json> machines;
    for (const auto& m : r["machines"]) if (m["network"] != 0 && m["ip"] != "") machines.push_back(m);
    std::stable_sort(machines.begin(), machines.end(), [](const json& a, const json& b) { return a["here"].get<bool>() > b["here"].get<bool>(); });
    for (const auto& m : machines) names.push_back(machine_name(m) + "  " + m["ip"].get<std::string>()), what.push_back(m);
    for (const auto& n : app.config["networks"]) names.push_back("All of " + n["name"].get<std::string>() + "  " + n["address"].get<std::string>()), what.push_back(n);
    app.nav->push(make_picker_screen(app, "Share", names, [&app, alive, what](int i) {
      const json w = what[static_cast<size_t>(i)];
      if (w.is_null()) return app.nav->push(make_door_form(app));
      const auto add = [&app, alive, w] {
        save_now(app, alive, [w](json& c) {
          if (w.contains("mac")) {
            // The machine keeps this address from now on, so that another one can't take its place.
            auto& l = c["machines"];
            const auto it = std::find_if(l.begin(), l.end(), [&](const json& m) { return m["mac"] == w["mac"]; });
            if (it == l.end()) l.push_back({{"mac", w["mac"]}, {"name", ""}, {"ip", w["ip"]}, {"blocked", false}});
            else if ((*it)["ip"] == "") (*it)["ip"] = w["ip"];
            c["remote"]["shares"].push_back({{"ip", w["ip"]}});
          } else c["remote"]["shares"].push_back({{"net", w["id"]}});
        }, "Shared");
      };
      if (w.contains("mac")) return add();
      app.confirm("Share all of " + w["name"].get<std::string>() + "?", "Everybody in your Tailscale network can then reach every machine in it. PLCs often ask for no password.", add);
    }, 0));
  });
}

class SharesScreen : public LiveList {
 public:
  explicit SharesScreen(App& app) : LiveList(app, "What to share", "N: add  Enter: stop") { list_.set_empty_text("Nothing yet. Press N."); }

 protected:
  void refresh() override {
    app_.ask(alive_, {{"do", "remote"}}, [this](json r) {
      loaded();
      if (!r.value("ok", false)) return app_.error(r.value("error", ""));
      list_json_ = r["shares"];
      std::vector<ListView::Row> rows;
      for (const auto& s : list_json_) {
        rows.push_back({s["name"], s["reach"], false, 0, 0});
        rows.back().icon = s["net"] != 0 ? Icon::Networks : s["port"] != 0 ? Icon::Ports : Icon::Machines, rows.back().icon_color = s["ready"].get<bool>() ? color::kGood : color::kStopped;
      }
      list_.set_rows(std::move(rows), true);
      foot(list_json_.empty() ? "Only what is in this list can be reached" : "Right: the address to use at home");
    });
  }
  void open(size_t i) override {
    if (i >= list_json_.size()) return;
    const json s = list_json_[i];
    app_.confirm("Stop sharing " + s["name"].get<std::string>() + "?", "It can't be reached from home any more.", [this, s] {
      save_now(app_, alive_, [s](json& c) {
        auto& l = c["remote"]["shares"];
        for (size_t k = l.size(); k-- > 0;) if (l[k]["net"] == s["net"] && l[k]["ip"] == s["ip"] && l[k]["port"] == s["port"] && l[k]["udp"] == s["udp"]) l.erase(k);
      }, "Removed");
    });
  }
  bool letter(char c) override { return c == 'n' && (share(app_, alive_), true); }

 private:
  json list_json_ = json::array();
};

std::unique_ptr<Screen> make_away_screen(App& app) {
  return make_menu_screen(app, [&app](const Worker::Alive&) {
    Menu m{"Other addresses at home", "For when home uses the same addresses", {}};
    for (const auto& n : app.config["networks"]) {
      const std::string away = n["away"];
      m.lines.push_back({n["name"], away.empty() ? "its own" : away, Icon::Networks, [&app, id = n["id"].get<int>(), away, name = n["name"].get<std::string>(), own = n["address"].get<std::string>()] {
        const std::string idea = "10.77." + std::to_string(id) + ".0" + own.substr(own.find('/'));
        app.nav->push(std::make_unique<FormScreen>(app, name + " from home", std::vector<Field>{text_field("away", "Addresses", away, "Like " + idea + ". Empty: its own"), button_field("save", "Save"), button_field("idea", "Use " + idea),
                                                                                                note_field("Machine " + own.substr(0, own.rfind('.')) + ".20 is then 10.77." + std::to_string(id) + ".20 at home.")},
                                                   [&app, id, idea](FormScreen& fs, const std::string& b) {
          save_form(app, fs, [id, v = b == "idea" ? idea : fs.value("away")](json& c) {
            for (auto& x : c["networks"]) if (x["id"] == id) x["away"] = v;
          });
        }));
      }});
    }
    return m;
  });
}

std::string how_text(const json& r) {
  const std::string step = r["step"], command = r["command"];
  std::string t;
  if (step == "choose") return "Choose what to share first: a machine, one port of it, or a whole network.";
  if (step == "install") return "This uses Tailscale, a free private network between your own devices. Install it on the Zero and on your computer at home:\n\n tailscale.com/download\n\nThen on the Zero:\n sudo tailscale up";
  if (step == "login") return r["text"].get<std::string>() + ". In a terminal on the Zero:\n\n sudo tailscale up";
  if (step == "allow") {
    return "Tailscale lets only the administrator change what is shared. In a terminal on the Zero, choose one:\n\nA. Only this list. Type it again when you share something else:\n " + command +
           "\n\nB. For good. ZeroRouter then does it by itself, and takes it back when you close the access. Every program of your user on the Zero can then change Tailscale's settings:\n sudo tailscale set --operator=$USER\n\nSingle ports work without this.";
  }
  if (step == "approve") {
    return "One step is left, and only the first time. In a browser:\n\n1. Open console.tailscale.com/admin/machines\n2. Open the menu of " + (r["name"] == "" ? std::string("the Zero") : r["name"].get<std::string>().substr(0, r["name"].get<std::string>().find('.'))) +
           ", then \"Edit subnet routes\"\n3. Tick the new entries and save\n\nThen it opens by itself.";
  }
  if (step != "ready" && step != "off" && step != "router") return r["text"].get<std::string>();
  t = step == "ready" ? "It is open. At home, with Tailscale on, use:\n\n" : "It is closed. Once it is open, use at home:\n\n";
  for (const auto& s : r["shares"]) t += " " + s["name"].get<std::string>() + "\n   " + s["reach"].get<std::string>() + "\n";
  if (r["routes"].get<bool>()) t += "\nOn a Linux computer, once:\n sudo tailscale set --accept-routes\nWindows, Mac, iPhone and Android need nothing.\n\nDoes your home use the same addresses? Then share single machines, or give the network other addresses (advanced mode).";
  if (r["key_ends"] != "") t += "\n\nThe Zero's Tailscale sign-in ends on " + r["key_ends"].get<std::string>() + ". A Zero that stays on site is out of reach then. In Tailscale's page you can switch that off: \"Disable key expiry\".";
  return t;
}

class RemoteScreen : public LiveList {
 public:
  explicit RemoteScreen(App& app) : LiveList(app, "Access from home", "Enter: open") { fill(); }

 protected:
  void refresh() override {
    app_.ask(alive_, {{"do", "remote"}}, [this](json r) {
      state_ = r;
      app_.refresh(alive_, [this](bool) { loaded(), fill(); });
    });
  }
  void open(size_t row) override {
    if (!state_.value("ok", false)) return;
    if (row == 0) return turn();
    if (row == 1) return app_.nav->push(std::make_unique<SharesScreen>(app_));
    if (row == 2) return app_.show_text("How to get there", how_text(state_));
    if (row == 3) {
      return app_.nav->push(make_picker_screen(app_, "Close by itself after", kHourNames, [this](int i) {
        save_now(app_, alive_, [i](json& c) { c["remote"]["hours"] = kHours[i]; }, state_["on"].get<bool>() ? "Counts from the next time" : "Saved");
      }, hours()));
    }
    if (row == 4) {
      return app_.nav->push(make_picker_screen(app_, "After a restart of the Zero", {"Stays closed", kKeep}, [this](int i) {
        save_now(app_, alive_, [i](json& c) {
          c["remote"]["keep"] = i == 1;
          if (i == 1) c["boot"] = true;
        }, i == 1 ? "The router now starts with the Zero" : "Saved");
      }, app_.config["remote"]["keep"].get<bool>() ? 1 : 0));
    }
    if (row == 5) app_.nav->push(make_away_screen(app_));
  }

 private:
  int hours() const {
    for (int i = 0; i < 6; ++i) if (app_.config["remote"]["hours"] == kHours[i]) return i;
    return 2;
  }
  void turn() {
    const bool on = state_["on"];
    const auto send = [this, on] {
      app_.ask(alive_, {{"do", "remote_switch"}, {"on", !on}}, [this, on](json r) {
        if (!r.value("ok", false)) return app_.error(r.value("error", ""));
        state_ = r, fill();
        const std::string step = r["step"];
        if (on) app_.info("Closed");
        else if (step == "ready") app_.info("Open");
        else if (step == "approve") app_.info("Open, once Tailscale's page knows it");
        else app_.show_text("How to get there", how_text(r));
      });
    };
    if (!on && app_.config["remote"]["shares"].empty()) return app_.nav->push(std::make_unique<SharesScreen>(app_)), app_.info("Choose what to share: press N");
    send();
  }
  void fill() {
    if (!state_.value("ok", false) || !app_.config.is_object()) return state_.contains("error") ? foot(state_["error"], color::kBad) : foot("One moment...");
    const std::string step = state_["step"];
    const bool on = state_["on"];
    const size_t n = state_["shares"].size();
    std::vector<ListView::Row> rows{{on ? "Close it" : "Open it", on ? state_["left_text"].get<std::string>() : "closed", false, 0, 0},
                                    {"What to share", n == 0 ? "nothing yet" : n == 1 ? state_["shares"][0]["name"].get<std::string>() : std::to_string(n) + " things", false, 0, 0},
                                    {"How to get there", step == "ready" ? "ready" : step == "allow" || step == "approve" || step == "install" || step == "login" ? "one step left" : "", false, 0, 0},
                                    {"Close by itself after", kHourNames[static_cast<size_t>(hours())], false, 0, 0},
                                    {"After a restart", app_.config["remote"]["keep"].get<bool>() ? "opens again" : "stays closed", false, 0, 0}};
    if (app_.advanced()) rows.push_back({"Other addresses at home", "", false, 0, 0});
    const Icon icons[] = {Icon::Home, Icon::Machines, Icon::Globe, Icon::Bolt, Icon::Off, Icon::Networks};
    for (size_t i = 0; i < rows.size(); ++i) rows[i].icon = icons[i], rows[i].icon_color = i == 0 && on ? color::kWarn : color::kAccent;
    list_.set_rows(std::move(rows), true);
    foot(step == "ready" ? "Open. Only what you share can be reached" : step == "off" ? "Closed. Nobody gets in" : state_["text"].get<std::string>(), step == "ready" ? color::kGood : step == "off" ? color::kDim : color::kWarn);
  }
  json state_ = json::object();
};
}  // namespace

std::unique_ptr<Screen> make_remote_screen(App& app) { return std::make_unique<RemoteScreen>(app); }

}  // namespace zerorouter::ui
