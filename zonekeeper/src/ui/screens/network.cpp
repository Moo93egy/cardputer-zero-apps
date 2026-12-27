// Which networks are answered, who knows the rest of the internet, how machines find this server, tests, settings.
#include <algorithm>
#include <sstream>

#include "ui/app.h"
#include "ui/form.h"

namespace zonekeeper::ui {
namespace {
using nlohmann::json;

std::string label(const json& n) { return std::string(n.value("wifi", false) ? "Wi-Fi " : "Ethernet ") + n.value(n.value("idle", "").empty() ? "address" : "iface", ""); }
json agreement(const json& n) { return {{"iface", n.value("iface", "")}, {"subnet", n.value("subnet", "")}, {"gateway", n.value("gateway", "")}}; }
// "Any network on this cable", chosen while the port had none.
bool any_on(const json& saved, const json& n) { return saved["iface"] == n.value("iface", "") && saved["subnet"] == "*" && !n.value("wifi", false); }

std::string fixed_address(const json& config, const std::string& iface) {
  for (const auto& f : config.value("fixed", json::array())) if (f["iface"] == iface) return f["address"];
  return "";
}
void set_fixed(json& c, const std::string& iface, const std::string& address) {
  json keep = json::array();
  for (const auto& f : c.value("fixed", json::array())) if (f["iface"] != iface) keep.push_back(f);
  if (!address.empty()) keep.push_back({{"iface", iface}, {"address", address}});
  c["fixed"] = keep;
}
const char* const kFixedHint = "Other machines use it as their DNS server";

// An Ethernet port: where its address comes from, and whether its machines get answers.
std::unique_ptr<Screen> make_port_form(App& app, const json& n) {
  const std::string iface = n.value("iface", ""), now = fixed_address(app.config, iface);
  auto form = std::make_unique<FormScreen>(app, "Ethernet " + iface, std::vector<Field>{
      choice_field("how", "Address", {"from the network", "fixed"}, !now.empty() || n.value("idle", "") == "no address" ? 1 : 0, "Fixed: for a direct cable, or a switch without a router"),
      text_field("address", "Fixed address", now, kFixedHint),
      toggle_field("answer", "Answer its machines", n.value("agreed", false), "Machines on this cable may ask for names"),
      button_field("save", "Save"), note_field("The other machines need an address too, set by hand:"), note_field("192.168.50.2, .3 and so on, mask 255.255.255.0."),
      note_field("For another mask add it: 10.1.2.3/16")},
      [&app, n, iface](FormScreen& fs, const std::string&) {
    const bool fixed = fs.choice("how") == 1, answer = fs.on("answer");
    const std::string address = fixed ? fs.value("address") : "";
    if (fixed && address.empty()) return fs.set_status("Type an address, like 192.168.50.1", true);
    fs.set_busy(true, "Saving...");
    app.change(fs.alive(), [n, iface, address, fixed, answer](json& c) {
      set_fixed(c, iface, address);
      if (fixed) return;
      auto& l = c["networks"];
      const json a = agreement(n);
      for (size_t i = l.size(); i-- > 0;) if (any_on(l[i], n) || l[i] == a) l.erase(i);
      if (answer) l.push_back(n.value("idle", "").empty() && n.value("known", true) ? a : json{{"iface", iface}, {"subnet", "*"}, {"gateway", ""}});
    }, [&app, &fs](const std::string& e) {
      fs.set_busy(false);
      if (!e.empty()) return fs.set_status(e, true);
      app.info(app.config.value("enabled", false) ? "Saved" : "Saved. The server is off");
      app.nav->pop();
    });
  });
  FormScreen* raw = form.get();
  const auto fixed = [raw] { return raw->choice("how") == 1; };
  raw->field("address")->visible = fixed;
  raw->field("answer")->visible = [fixed] { return !fixed(); };
  for (const char* t : {"The other machines need an address too, set by hand:", "192.168.50.2, .3 and so on, mask 255.255.255.0.", "For another mask add it: 10.1.2.3/16"}) raw->note_visible(t, fixed);
  return form;
}

class NetworksScreen : public Screen {
 public:
  explicit NetworksScreen(App& app) : Screen(app), header_(root_, app.fonts, "Networks"), list_(root_, app.fonts, 4, 21, 312, 118, 19) {
    foot_ = make_label(root_, app.fonts.small, color::kDim, "Enter: answer or stop. Ethernet: also its address.\nOnly machines on the networks you choose get answers.");
    lv_obj_set_pos(foot_, 6, 140);
    list_.set_empty_text("No Wi-Fi or Ethernet port found.");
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
    const bool on = app_.status.value("enabled", false);
    const json all = app_.status.value("networks", json::array());
    for (const auto& n : all) {
      const bool agreed = n.value("agreed", false), serving = n.value("serving", false), known = n.value("known", true);
      const std::string error = n.value("error", ""), idle = n.value("idle", "");
      const std::string fixed = idle.empty() ? "" : fixed_address(app_.config, n.value("iface", ""));
      const std::string state = !idle.empty() ? (!error.empty() ? "address not set" : agreed ? "chosen, " + (fixed.empty() || idle == "no cable" ? idle : on ? "setting address" : "server is off") : idle) : !known && !agreed ? "looking for the router" : !agreed ? "not answered" : !error.empty() ? "port taken" : serving ? "answered" : "chosen, server is off";
      rows.push_back({fixed.empty() ? label(n) : "Ethernet " + fixed.substr(0, fixed.find('/')), state, false, serving ? color::kGood : !error.empty() ? color::kBad : agreed ? color::kInfo : color::kStopped, 0});
      actions_.push_back([this, n, agreed, known] {
        if (!n.value("wifi", false)) return app_.nav->push(make_port_form(app_, n));
        if (!agreed && !known) return app_.info("The router did not answer yet. Try again in a moment.");
        app_.change(alive_, [n, a = agreement(n), agreed](json& c) {
          auto& l = c["networks"];
          for (size_t i = l.size(); i-- > 0;) if (any_on(l[i], n) || (l[i]["iface"] == a["iface"] && l[i]["subnet"] == a["subnet"] && (agreed || l[i]["gateway"] == a["gateway"]))) l.erase(i);
          if (!agreed) l.push_back(a);
        }, [this](const std::string& e) {
          if (!e.empty()) app_.error(e);
          refresh();
        });
      });
    }
    const auto elsewhere = [all](const json& k) { return std::none_of(all.begin(), all.end(), [&](const json& n) { return agreement(n) == k || any_on(k, n); }); };
    const json saved = app_.config.value("networks", json::array());
    if (const auto count = std::count_if(saved.begin(), saved.end(), elsewhere)) {
      rows.push_back({"Forget networks from elsewhere", std::to_string(count), true, 0, 0});
      actions_.push_back([this, elsewhere] {
        app_.change(alive_, [elsewhere](json& c) {
          json keep = json::array();
          for (const auto& k : c["networks"]) if (!elsewhere(k)) keep.push_back(k);
          c["networks"] = keep;
        }, [this](const std::string& e) {
          if (!e.empty()) app_.error(e);
          refresh();
        });
      });
    }
    list_.set_rows(std::move(rows), true);
    std::string problem;
    for (const auto& n : all) if (!n.value("idle", "").empty() && !n.value("error", "").empty()) problem = n.value("error", "");
    lv_label_set_text(foot_, problem.empty() ? "Enter: answer or stop. Ethernet: also its address.\nOnly machines on the networks you choose get answers." : problem.c_str());
    lv_obj_set_style_text_color(foot_, lv_color_hex(problem.empty() ? color::kDim : color::kBad), 0);
  }

  Header header_;
  lv_obj_t* foot_;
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
  std::vector<std::pair<std::string, std::string>> asks;  // idle ports: the address field and its switch
  const bool none_chosen = std::none_of(nets.begin(), nets.end(), [](const json& n) { return n.value("agreed", false); });
  // A port with a fixed address, or with none: the address is asked here too.
  const auto own_address = [&app](const json& n) { return !n.value("idle", "").empty() || (!n.value("wifi", false) && n.value("address", "") + "/" == fixed_address(app.config, n.value("iface", "")).substr(0, n.value("address", "").size() + 1)); };
  for (size_t i = 0; i < nets.size(); ++i) {
    if (const std::string idle = nets[i].value("idle", ""); own_address(nets[i])) {
      f.push_back(toggle_field("net" + std::to_string(i), "Ethernet " + nets[i].value("iface", ""), nets[i].value("agreed", false),
                               idle == "no cable" ? "No cable now. Yes: starts when one is plugged in" : idle.empty() ? "It has a fixed address" : "No address from the network. Yes: type a fixed one"));
      const std::string id = "address" + std::to_string(i);
      f.push_back(text_field(id, "Its address", fixed_address(app.config, nets[i].value("iface", "")), "Fixed, like 192.168.50.1. Empty: from the network"));
      asks.emplace_back(id, "net" + std::to_string(i));
      continue;
    }
    // On the first start the networks that are connected now are proposed.
    f.push_back(toggle_field("net" + std::to_string(i), std::string(nets[i].value("wifi", false) ? "Wi-Fi " : "Ethernet ") + nets[i].value("iface", ""), nets[i].value("agreed", false) || (none_chosen && nets[i].value("known", true)),
                             nets[i].value("known", true) ? "Answer the machines on " + nets[i].value("subnet", "") : "The router did not answer yet. Go back and wait a moment"));
  }
  if (nets.empty()) f.push_back(note_field("No Wi-Fi or Ethernet yet. Choose it later under Networks."));
  f.push_back(button_field("on", "Turn on"));
  f.push_back(note_field("Machines ask only after you tell them to. The server"));
  f.push_back(note_field("runs in the background, also after a restart."));
  auto form = std::make_unique<FormScreen>(app, "Turn the name server on", std::move(f), [&app, first, nets, own_address](FormScreen& fs, const std::string&) {
    const std::string zone = fs.value("zone");
    std::vector<std::pair<json, bool>> choice;  // the network, answer it
    std::vector<std::pair<std::string, std::string>> fixed;  // port, address
    for (size_t i = 0; i < nets.size(); ++i) {
      if (!nets[i].value("known", true)) continue;
      const std::string n = std::to_string(i), idle = nets[i].value("idle", "");
      std::string address;
      if (own_address(nets[i])) {
        if (fs.on("net" + n)) address = fs.value("address" + n);
        if (fs.on("net" + n) && address.empty() && idle == "no address") return fs.set_status("Ethernet has no address: type one", true);
        fixed.emplace_back(nets[i].value("iface", ""), address);
      }
      choice.emplace_back(nets[i], fs.on("net" + n) && address.empty());
    }
    fs.set_busy(true, "Turning on...");
    app.change(fs.alive(), [first, zone, choice, fixed](json& c) {
      if (first && c["zones"].empty() && !zone.empty()) c["zones"].push_back({{"name", zone}, {"entries", json::array()}});
      auto& l = c["networks"];
      for (const auto& [n, on] : choice) {
        const json a = agreement(n);
        if (on && std::any_of(l.begin(), l.end(), [&n = n](const json& k) { return any_on(k, n); })) continue;
        for (size_t i = l.size(); i-- > 0;) if (l[i] == a || any_on(l[i], n)) l.erase(i);
        if (on) l.push_back(a);
      }
      for (const auto& [iface, address] : fixed) set_fixed(c, iface, address);
      c["enabled"] = true;
    }, [&app, &fs](const std::string& e) {
      fs.set_busy(false);
      if (!e.empty()) return fs.set_status(e, true);
      app.info("The server is on");
      app.nav->pop();
    });
  });
  for (const auto& [id, port] : asks) form->field(id)->visible = [raw = form.get(), p = port] { return raw->on(p); };
  return form;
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
       "DIRECT CABLE OR SWITCH WITHOUT A ROUTER\nGive the Zero's Ethernet port a fixed address under Networks (N), for example 192.168.50.1. The Zero hands out no addresses, so give each other machine "
       "one by hand too: 192.168.50.2, .3 and so on, mask 255.255.255.0, DNS server 192.168.50.1.\n\n"
       "Keep the Zero on: while it is off, these machines find no names.\n\n"
       "Phones and browsers with \"private DNS\" or \"secure DNS\" switched on ask somewhere else and don't find your names.";
  app.show_text("How to use it", t);
}

}  // namespace zonekeeper::ui
