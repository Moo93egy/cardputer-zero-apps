// Which networks are answered, who knows the rest of the internet, how machines find this server, tests, settings.
#include <algorithm>
#include <sstream>

#include "ui/app.h"
#include "ui/form.h"

namespace zonekeeper::ui {
namespace {
using nlohmann::json;

std::string label(const json& n) { return std::string(n.value("wifi", false) ? "Wi-Fi " : "Ethernet ") + n.value("address", ""); }
json agreement(const json& n) { return {{"iface", n.value("iface", "")}, {"subnet", n.value("subnet", "")}, {"gateway", n.value("gateway", "")}}; }

class NetworksScreen : public Screen {
 public:
  explicit NetworksScreen(App& app) : Screen(app), header_(root_, app.fonts, "Networks"), list_(root_, app.fonts, 4, 21, 312, 118, 19) {
    lv_obj_t* foot = make_label(root_, app.fonts.small, color::kDim, "Enter: answer this network, or stop.\nOnly machines on the networks you choose get answers.");
    lv_obj_set_pos(foot, 6, 140);
    list_.set_empty_text("No Wi-Fi or Ethernet connection.");
  }
  void on_show() override { refresh(); }
  void tick(uint32_t now) override {
    if (now - last_ >= 2000) refresh();
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      if (i < actions_.size()) actions_[i]();
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  void refresh() {
    last_ = app_.now;
    if (loading_) return;
    loading_ = true;
    app_.ask(alive_, {{"do", "status"}}, [this](json r) {
      loading_ = false;
      if (r.value("ok", false)) app_.status = std::move(r);
      fill();
    });
  }
  void fill() {
    std::vector<ListView::Row> rows;
    actions_.clear();
    size_t here = 0;
    const json all = app_.status.value("networks", json::array());
    for (const auto& n : all) {
      const bool agreed = n.value("agreed", false), serving = n.value("serving", false), known = n.value("known", true);
      here += agreed;
      const std::string error = n.value("error", "");
      const std::string state = !known && !agreed ? "looking for the router" : !agreed ? "not answered" : !error.empty() ? "port taken" : serving ? "answered" : "chosen, server is off";
      rows.push_back({label(n), state, false, serving ? color::kGood : !error.empty() ? color::kBad : agreed ? color::kInfo : color::kStopped, 0});
      actions_.push_back([this, n, agreed, known] {
        if (!agreed && !known) return app_.info("The router did not answer yet. Try again in a moment.");
        app_.change(alive_, [a = agreement(n), agreed](json& c) {
          auto& l = c["networks"];
          for (size_t i = l.size(); i-- > 0;) if (l[i]["iface"] == a["iface"] && l[i]["subnet"] == a["subnet"] && (agreed || l[i]["gateway"] == a["gateway"])) l.erase(i);
          if (!agreed) l.push_back(a);
        }, [this](const std::string& e) {
          if (!e.empty()) app_.error(e);
          refresh();
        });
      });
    }
    const size_t saved = app_.config.value("networks", json::array()).size();
    if (saved > here) {
      rows.push_back({"Forget networks from elsewhere", std::to_string(saved - here), true, 0, 0});
      actions_.push_back([this, all] {
        app_.change(alive_, [all](json& c) {
          json keep = json::array();
          for (const auto& k : c["networks"]) if (std::any_of(all.begin(), all.end(), [&](const json& n) { return agreement(n) == k; })) keep.push_back(k);
          c["networks"] = keep;
        }, [this](const std::string& e) {
          if (!e.empty()) app_.error(e);
          refresh();
        });
      });
    }
    list_.set_rows(std::move(rows), true);
  }

  Header header_;
  ListView list_;
  std::vector<std::function<void()>> actions_;
  uint32_t last_ = 0;
  bool loading_ = false;
};

struct Provider {
  const char* name;
  std::vector<std::string> servers;
};
const std::vector<Provider>& providers() {
  static const std::vector<Provider> p = {{"this network's server", {}}, {"Quad9", {"9.9.9.9", "149.112.112.112"}}, {"Cloudflare", {"1.1.1.1", "1.0.0.1"}},
                                          {"Google", {"8.8.8.8", "8.8.4.4"}}};
  return p;
}
}  // namespace

std::unique_ptr<Screen> make_networks_screen(App& app) { return std::make_unique<NetworksScreen>(app); }

std::unique_ptr<Screen> make_turn_on_form(App& app) {
  std::vector<Field> f;
  const bool first = app.config.value("zones", json::array()).empty();
  if (first) f.push_back(text_field("zone", "Your zone", "home.arpa", "The end of your names: nas.home.arpa"));
  const json nets = app.status.value("networks", json::array());
  const bool none_chosen = std::none_of(nets.begin(), nets.end(), [](const json& n) { return n.value("agreed", false); });
  for (size_t i = 0; i < nets.size(); ++i) {
    // On the first start the networks that are connected now are proposed.
    f.push_back(toggle_field("net" + std::to_string(i), std::string(nets[i].value("wifi", false) ? "Wi-Fi " : "Ethernet ") + nets[i].value("iface", ""), nets[i].value("agreed", false) || (none_chosen && nets[i].value("known", true)),
                             nets[i].value("known", true) ? "Answer the machines on " + nets[i].value("subnet", "") : "The router did not answer yet. Go back and wait a moment"));
  }
  if (nets.empty()) f.push_back(note_field("No Wi-Fi or Ethernet yet. Choose it later under Networks."));
  f.push_back(button_field("on", "Turn on"));
  f.push_back(note_field("Machines ask only after you tell them to. The server"));
  f.push_back(note_field("runs in the background, also after a restart."));
  return std::make_unique<FormScreen>(app, "Turn the name server on", std::move(f), [&app, first, nets](FormScreen& fs, const std::string&) {
    const std::string zone = fs.value("zone");
    std::vector<std::pair<json, bool>> choice;
    for (size_t i = 0; i < nets.size(); ++i) if (nets[i].value("known", true)) choice.emplace_back(agreement(nets[i]), fs.on("net" + std::to_string(i)));
    fs.set_busy(true, "Turning on...");
    app.change(fs.alive(), [first, zone, choice](json& c) {
      if (first && c["zones"].empty() && !zone.empty()) c["zones"].push_back({{"name", zone}, {"entries", json::array()}});
      auto& l = c["networks"];
      for (const auto& [a, on] : choice) {
        for (size_t i = l.size(); i-- > 0;) if (l[i] == a) l.erase(i);
        if (on) l.push_back(a);
      }
      c["enabled"] = true;
    }, [&app, &fs](const std::string& e) {
      fs.set_busy(false);
      if (!e.empty()) return fs.set_status(e, true);
      app.info("The server is on");
      app.nav->pop();
    });
  });
}

std::unique_ptr<Screen> make_upstream_form(App& app) {
  const auto now = app.config.value("upstreams", std::vector<std::string>{});
  std::vector<std::string> names;
  int chosen = -1;
  for (size_t i = 0; i < providers().size(); ++i) {
    names.emplace_back(providers()[i].name);
    if (providers()[i].servers == now) chosen = static_cast<int>(i);
  }
  names.emplace_back("my own choice");
  if (chosen < 0) chosen = static_cast<int>(names.size()) - 1;
  std::string typed, network;
  for (const auto& s : now) typed += (typed.empty() ? "" : " ") + s;
  for (const auto& s : app.status.value("network_servers", json::array())) network += (network.empty() ? "" : ", ") + s.get<std::string>();
  auto form = std::make_unique<FormScreen>(app, "Names on the internet", std::vector<Field>{
      choice_field("who", "Ask", names, chosen, "Who answers for names that are not yours"), text_field("own", "Addresses", typed, "One or more, with a space between"),
      button_field("save", "Save"), note_field("This network's server: " + (network.empty() ? "none found" : network))},
      [&app](FormScreen& fs, const std::string&) {
    std::vector<std::string> v;
    const auto i = static_cast<size_t>(fs.choice("who"));
    if (i < providers().size()) v = providers()[i].servers;
    else {
      std::stringstream ss(fs.value("own"));
      for (std::string s; ss >> s;) {
        while (!s.empty() && s.back() == ',') s.pop_back();
        if (!s.empty()) v.push_back(s);
      }
      if (v.empty()) return fs.set_status("Type an address", true);
    }
    fs.set_busy(true, "Saving...");
    app.change(fs.alive(), [v](json& c) { c["upstreams"] = v; }, [&app, &fs](const std::string& e) {
      fs.set_busy(false);
      if (!e.empty()) return fs.set_status(e, true);
      app.info("Saved");
      app.nav->pop();
    });
  });
  FormScreen* raw = form.get();
  raw->field("own")->visible = [raw, last = static_cast<int>(names.size()) - 1] { return raw->choice("who") == last; };
  return form;
}

std::unique_ptr<Screen> make_test_form(App& app) {
  std::string start;
  const json zones = app.config.value("zones", json::array());
  if (!zones.empty()) start = "ns." + zones[0].value("name", "");
  static const std::vector<std::string> kTypes = {"A", "AAAA", "CNAME", "MX", "TXT", "SRV", "PTR", "NS", "SOA"};
  return std::make_unique<FormScreen>(app, "Test a name", std::vector<Field>{text_field("name", "Name", start, "nas.home.arpa or www.example.com"),
                                      choice_field("type", "Type", kTypes), button_field("ask", "Ask the server")}, [&app](FormScreen& fs, const std::string&) {
    if (fs.value("name").empty()) return fs.set_status("Type a name", true);
    fs.set_busy(true, "Asking...");
    app.ask(fs.alive(), {{"do", "lookup"}, {"name", fs.value("name")}, {"type", fs.choice_text("type")}}, [&app, &fs](json r) {
      fs.set_busy(false);
      if (!r.value("ok", false)) return fs.set_status(r.value("error", ""), true);
      const int rc = r.value("rcode", 0);
      std::string t = fs.value("name") + "  " + fs.choice_text("type") + "\n";
      t += rc == 3 ? "There is no such name.\n" : rc == 2 ? "No server answered.\n" : rc ? "The server said no, code " + std::to_string(rc) + ".\n" : r["answers"].empty() ? "The name exists, but has nothing of this type.\n" : "";
      for (const auto& a : r["answers"]) t += "\n" + a.value("name", "") + "\n  " + a.value("type", "") + "  " + a.value("value", "") + "\n  kept for " + std::to_string(a.value("ttl", 0u)) + " s\n";
      t += "\n" + std::string(r.value("own", false) ? "From your zones" : "From the internet's servers") + ", " + std::to_string(r.value("ms", 0)) + " ms";
      app.show_text("Answer", t);
    });
  });
}

std::unique_ptr<Screen> make_settings_form(App& app) {
  return std::make_unique<FormScreen>(app, "Settings", std::vector<Field>{
      toggle_field("short", "Short names", app.config.value("short_names", true), "\"nas\" alone finds nas in your zones"),
      toggle_field("keep", "List questions", app.config.value("keep_questions", true), "The last 400, in memory only, never on the card"),
      button_field("save", "Save"), button_field("clear", "Forget remembered answers"),
      note_field("Remembered answers from the internet: " + std::to_string(app.status.value("cached", 0))), note_field("ZoneKeeper " ZONEKEEPER_VERSION)},
      [&app](FormScreen& fs, const std::string& b) {
    if (b == "clear") {
      app.ask(fs.alive(), {{"do", "clear_cache"}}, [&app](json r) { r.value("ok", false) ? app.info("Forgotten") : app.error(r.value("error", "")); });
      return;
    }
    fs.set_busy(true, "Saving...");
    app.change(fs.alive(), [s = fs.on("short"), k = fs.on("keep")](json& c) { c["short_names"] = s, c["keep_questions"] = k; }, [&app, &fs](const std::string& e) {
      fs.set_busy(false);
      if (!e.empty()) return fs.set_status(e, true);
      app.info("Saved");
      app.nav->pop();
    });
  });
}

void show_connect_help(App& app) {
  std::string where, router;
  for (const auto& n : app.status.value("networks", json::array())) {
    if (!n.value("serving", false)) continue;
    where += " " + std::string(n.value("wifi", false) ? "Wi-Fi:    " : "Ethernet: ") + n.value("address", "") + "\n";
    if (router.empty()) router = n.value("router", "");
  }
  std::string t = where.empty() ? "The server answers on no network yet. Turn it on first.\n\n" : "This name server's address:\n" + where + "\n";
  t += "ONE MACHINE\nIn its network settings, set the DNS server to the address above. Leave a second DNS server empty: machines ask either one, and only this one knows your names.\n\n"
       "ALL MACHINES\nIn the router" + (router.empty() ? "" : " (" + router + ")") + ", under DHCP, set the DNS server to the address above. Machines learn it when they connect again. "
       "Also let the router always give the Zero the same address.\n\n"
       "DIRECT CABLE\nThe Zero hands out no addresses. Give both ends one by hand.\n\n"
       "Keep the Zero on: while it is off, these machines find no names.\n\n"
       "Phones and browsers with \"private DNS\" or \"secure DNS\" switched on ask somewhere else and don't find your names.";
  app.show_text("How to use it", t);
}

}  // namespace zonekeeper::ui
