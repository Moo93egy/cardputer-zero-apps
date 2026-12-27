// The first screen: is the server on, does it work, and the way to everything else.
#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdlib>

#include "ui/app.h"

namespace zonekeeper::ui {
namespace {
using nlohmann::json;

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app) : Screen(app), header_(root_, app.fonts, "ZoneKeeper"), list_(root_, app.fonts, 4, 66, 312, 102, 20) {
    dot_ = lv_obj_create(root_);
    lv_obj_remove_style_all(dot_);
    lv_obj_set_size(dot_, 12, 12);
    lv_obj_set_pos(dot_, 10, 28);
    lv_obj_set_style_radius(dot_, 6, 0);
    lv_obj_set_style_bg_opa(dot_, LV_OPA_COVER, 0);
    title_ = make_label(root_, app.fonts.title, color::kText, "");
    lv_obj_set_pos(title_, 30, 23);
    lv_obj_set_size(title_, 284, 22);
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
    detail_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(detail_, 10, 47);
    lv_obj_set_size(detail_, 304, 15);
    lv_label_set_long_mode(detail_, LV_LABEL_LONG_MODE_DOTS);
    paint(color::kStopped, "Looking for the server...", "");
  }

  void on_show() override {
    fill();
    refresh();
  }

  void tick(uint32_t now) override {
    if (now - last_ >= 2000) refresh();
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      if (++esc_ >= 2 && !std::getenv("ZONEKEEPER_SCRIPT")) std::raise(SIGTERM);
      else app_.info(app_.status.value("enabled", false) ? "Esc again to quit. The server stays on." : "Press Esc again to quit");
      return true;
    }
    esc_ = 0;
    if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      if (i < actions_.size()) actions_[i]();
      return true;
    }
    if (k.key == Key::Char && ready_) {
      switch (std::tolower(static_cast<unsigned char>(k.ch))) {
        case 'o': on_off(); return true;
        case 'm': app_.nav->push(make_machines_screen(app_)); return true;
        case 'd': app_.nav->push(make_zones_screen(app_)); return true;
        case 'q': app_.nav->push(make_questions_screen(app_, "", "")); return true;
        case 'n': app_.nav->push(make_networks_screen(app_)); return true;
        case 'u': app_.nav->push(make_upstream_form(app_)); return true;
        case 'h': show_connect_help(app_); return true;
        case 't': app_.nav->push(make_test_form(app_)); return true;
        case 's': app_.nav->push(make_settings_form(app_)); return true;
        default: break;
      }
    }
    return list_.handle_key(k);
  }

 private:
  void paint(uint32_t c, const std::string& title, const std::string& detail) {
    lv_obj_set_style_bg_color(dot_, lv_color_hex(c), 0);
    lv_label_set_text(title_, title.c_str());
    lv_label_set_text(detail_, detail.c_str());
  }

  void refresh() {
    last_ = app_.now;
    if (loading_) return;
    loading_ = true;
    app_.work->run(alive_, [l = app_.link] {
      json s = l->call({{"do", "status"}});
      if (!s.value("ok", false)) return json{{"status", s}};
      return json{{"status", s}, {"config", l->call({{"do", "config"}})}, {"machines", l->call({{"do", "machines"}})}};
    }, [this](json r) {
      loading_ = false;
      app_.status = r["status"];
      ready_ = app_.status.value("ok", false);
      if (ready_) {
        app_.config = r["config"].value("config", json::object());
        machines_ = r["machines"].value("machines", json::array()).size();
      }
      fill();
    });
  }

  void on_off() {
    if (!app_.status.value("enabled", false)) {
      app_.nav->push(make_turn_on_form(app_));
      return;
    }
    app_.confirm("Turn the name server off?", "Machines that ask this Zero then find no names, unless they know a second name server.", [this] {
      app_.change(alive_, [](json& c) { c["enabled"] = false; }, [this](const std::string& e) {
        if (e.empty()) app_.info("The server is off");
        else app_.error(e);
        refresh();
      });
    }, true);
  }

  void fill() {
    const json& s = app_.status;
    if (s.is_null()) return;
    std::vector<ListView::Row> rows;
    actions_.clear();
    const auto add = [&](const std::string& text, const std::string& right, std::function<void()> go, uint32_t dot = 0) {
      rows.push_back({text, right, false, dot, 0});
      actions_.push_back(std::move(go));
    };
    if (!ready_) {
      paint(color::kBad, "The service is not running", s.value("error", ""));
      add("What to do", "", [this] {
        app_.show_text("The service", "ZoneKeeper's server runs in the background as the system service \"zonekeeper\". It can't be reached.\n\nIn a terminal:\n"
                                      " sudo systemctl restart zonekeeper.socket\n systemctl status zonekeeper\n\nIf that does not help, install the package again.");
      });
      list_.set_rows(std::move(rows), true);
      return;
    }
    const bool on = s.value("enabled", false);
    std::string answering, problem, waiting;
    bool live = false;
    int offered = 0, unknown = 0;
    for (const auto& n : s["networks"]) {
      if (const std::string idle = n.value("idle", ""); !idle.empty()) {
        if (n.value("agreed", false)) waiting = "Ethernet is chosen, but has " + idle;
        continue;
      }
      live = true;
      if (n.value("serving", false)) answering += (answering.empty() ? "" : ", ") + n.value("address", "");
      else if (!n.value("error", "").empty()) problem = n.value("address", "") + ": " + n.value("error", "");
      else if (!n.value("known", true)) ++unknown;
      else if (!n.value("agreed", false)) ++offered;
    }
    const json& t = s["totals"];
    if (!on) paint(color::kStopped, "The server is off", "No machine gets an answer from this Zero");
    else if (!answering.empty()) {
      const uint64_t all = t.value("all", uint64_t{0});
      paint(problem.empty() ? color::kGood : color::kWarn, "Answering on " + answering,
            std::to_string(all) + (all == 1 ? " question, " : " questions, ") + std::to_string(t.value("local", uint64_t{0})) + " from own zones, " + std::to_string(t.value("cache", uint64_t{0})) + " from memory");
    } else if (!problem.empty()) paint(color::kBad, "Not answering", problem);
    else paint(color::kWarn, "Not answering", !waiting.empty() ? waiting : !live ? "No Wi-Fi or Ethernet connection" : unknown ? "Looking for the router..." : "No network is chosen");

    if (on) {
      if (offered && answering.empty() && waiting.empty()) add("Choose a network to answer", "", [this] { app_.nav->push(make_networks_screen(app_)); }, color::kWarn);
      if (!problem.empty()) add("Port 53 is taken", "", [this, problem] {
        app_.show_text("Port 53", problem + ".\n\nName servers use port 53, and only one program can have it on each address. Often it is dnsmasq: a Wi-Fi hotspot or shared connection made on "
                                            "this Zero starts it.\n\nTo see which one, in a terminal:\n sudo ss -lunp sport = :53\n\nZoneKeeper starts by itself once the port is free.");
      }, color::kBad);
      if (s.value("loop", false)) add("The router asks back", "", [this] {
        app_.show_text("A loop", "The Zero asks the router for names on the internet, and the router asks the Zero for the same names. Nobody knows the answer.\n\n"
                                 "In the router, keep the internet provider's name server for the router itself, and only give the Zero's address to the machines (DHCP settings). "
                                 "Or choose another server here under \"Names on the internet\".");
      }, color::kBad);
      if (s["upstreams"].empty() || s.value("upstream_failures", 0) >= 3) add("Names on the internet fail", "", [this] { app_.nav->push(make_upstream_form(app_)); }, color::kWarn);
    }
    size_t zones = 0;
    if (app_.config.contains("zones")) zones = app_.config["zones"].size();
    size_t serving = 0;
    for (const auto& n : s["networks"]) serving += n.value("serving", false);
    add(on ? "Turn off" : "Turn on", "O", [this] { on_off(); });
    add("Machines", std::to_string(machines_) + "   M", [this] { app_.nav->push(make_machines_screen(app_)); });
    add("Zones and records", std::to_string(zones) + "   D", [this] { app_.nav->push(make_zones_screen(app_)); });
    add("Questions", "Q", [this] { app_.nav->push(make_questions_screen(app_, "", "")); });
    add("Networks", std::to_string(serving) + " of " + std::to_string(s["networks"].size()) + "   N", [this] { app_.nav->push(make_networks_screen(app_)); });
    add("Names on the internet", (s["upstreams"].empty() ? "" : s["upstreams"][0].get<std::string>()) + "   U", [this] { app_.nav->push(make_upstream_form(app_)); });
    add("How machines use this server", "H", [this] { show_connect_help(app_); });
    add("Test a name", "T", [this] { app_.nav->push(make_test_form(app_)); });
    add("Settings", "S", [this] { app_.nav->push(make_settings_form(app_)); });
    list_.set_rows(std::move(rows), true);
  }

  Header header_;
  lv_obj_t* dot_;
  lv_obj_t* title_;
  lv_obj_t* detail_;
  ListView list_;
  std::vector<std::function<void()>> actions_;
  size_t machines_ = 0;
  uint32_t last_ = 0;
  bool loading_ = false;
  bool ready_ = false;
  int esc_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }

}  // namespace zonekeeper::ui
