// The first screen: internet, the Zero and the machines, what is wrong with a cure, and the way to everything else.
#include <algorithm>
#include <array>
#include <csignal>
#include <cstdlib>

#include "ui/common.h"

namespace zerorouter::ui {
namespace {
struct Item {
  const char* title;
  Icon icon;
  std::unique_ptr<Screen> (*open)(App&);
};
// Simple: a row of tiles. Advanced: a menu in two columns, everything else is deeper.
constexpr int kSimple = 5, kMenu = 6;
const Item kTiles[kSimple] = {{"Set up", Icon::Setup, make_setup_screen}, {"Machines", Icon::Machines, make_machines_screen}, {"Traffic", Icon::Traffic, make_traffic_screen},
                              {"Web page", Icon::Web, make_connect_screen}, {"Settings", Icon::Settings, make_settings_screen}};
const Item kLines[kMenu] = {{"Ports", Icon::Ports, make_ports_screen}, {"Networks", Icon::Networks, make_networks_screen}, {"Machines", Icon::Machines, make_machines_screen},
                            {"Rules", Icon::Rules, make_rules_screen}, {"Routes", Icon::Routes, make_routes_screen}, {"Settings", Icon::Settings, make_settings_screen}};
constexpr int kDots = 3;

lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h, int radius, uint32_t c) {
  lv_obj_t* b = lv_obj_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_radius(b, radius, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(c), 0);
  lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
  return b;
}
void paint(lv_obj_t* o, uint32_t c) { lv_obj_set_style_bg_color(o, lv_color_hex(c), 0); }

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app) : Screen(app) {
    lv_obj_set_pos(make_label(root_, app.fonts.bold, color::kText, "ZeroRouter"), 7, 2);
    keys_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(keys_, 92, 3);
    pill_ = box(root_, 262, 3, 52, 15, 8, color::kCard);
    state_ = make_label(pill_, app.fonts.small, color::kText, "");
    lv_obj_center(state_);

    hero_ = box(root_, 4, 21, 312, 60, 7, color::kPanel);
    lv_obj_set_style_bg_grad_color(hero_, lv_color_hex(0x10202A), 0);
    lv_obj_set_style_bg_grad_dir(hero_, LV_GRAD_DIR_VER, 0);
    for (size_t i = 0; i < 3; ++i) {
      const int x = 48 + static_cast<int>(i) * 108;
      Node& n = nodes_[i];
      n.icon = make_icon(hero_, i == 0 ? Icon::Globe : i == 1 ? Icon::Router : Icon::Machines, 28, color::kStopped);
      lv_obj_set_pos(n.icon, x - 14, 3);
      n.name = caption(app.fonts.small, color::kText, x, 31), n.small = caption(app.fonts.small, color::kDim, x, 44);
    }
    for (size_t i = 0; i < 2; ++i) {
      Wire& w = wires_[i];
      const int x = 70 + static_cast<int>(i) * 108;
      w.line = box(hero_, x, 17, 64, 2, 1, color::kCard);
      w.above = caption(app.fonts.small, color::kDim, x + 32, 1, 64);
      for (int d = 0; d < kDots; ++d) w.dots[static_cast<size_t>(d)] = box(hero_, x, 15, 5, 5, 3, color::kAccent), lv_obj_add_flag(w.dots[static_cast<size_t>(d)], LV_OBJ_FLAG_HIDDEN);
    }

    banner_ = box(root_, 4, 84, 312, 17, 5, color::kPanel);
    sign_ = make_icon(banner_, Icon::Check, 16, color::kGood);
    lv_obj_set_pos(sign_, 4, 0);
    text_ = make_label(banner_, app.fonts.small, color::kText, "");
    lv_obj_set_pos(text_, 25, 1);
    lv_obj_set_height(text_, 14);
    lv_label_set_long_mode(text_, LV_LABEL_LONG_MODE_DOTS);
    fix_ = make_label(banner_, app.fonts.small, color::kAccent, "");
    lv_obj_align(fix_, LV_ALIGN_RIGHT_MID, -6, 0);

    for (Tile& t : tiles_) {
      t.box = box(root_, 4, 105, 60, 62, 6, color::kPanel);
      t.icon = make_icon(t.box, Icon::Setup, 24, color::kAccent);
      t.title = make_label(t.box, app.fonts.small, color::kText, "");
      t.small = make_label(t.box, app.fonts.small, color::kDim, "");
    }
    fill();
  }

  void on_show() override {
    fill();
    refresh();
  }
  void tick(uint32_t now) override {
    if (now - last_ >= 1000) refresh();
    if (now - drawn_ >= 60) drawn_ = now, move_dots(now);
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      if (++esc_ >= 2 && !std::getenv("ZEROROUTER_SCRIPT")) std::raise(SIGTERM);
      else app_.info(on() ? "Esc again to quit. The router stays on." : "Press Esc again to quit");
      return true;
    }
    esc_ = 0;
    const int count = app_.advanced() ? kMenu : kSimple, wide = app_.advanced() ? 2 : 5;
    const auto go = [&](int to) { return sel_ = to, fill(), true; };
    if (sel_ < 0) {
      if (k.key == Key::Down || k.key == Key::Up) return go(k.key == Key::Down ? 0 : count - wide);
    } else {
      if (k.key == Key::Up) return go(sel_ >= wide ? sel_ - wide : cure() ? -1 : sel_ + count - wide);
      if (k.key == Key::Down) return go(sel_ + wide < count ? sel_ + wide : cure() ? -1 : sel_ % wide);
      if (k.key == Key::Left) return go((sel_ + count - 1) % count);
      if (k.key == Key::Right) return go((sel_ + 1) % count);
    }
    if (k.key == Key::Enter) {
      if (!ready_) details();
      else if (sel_ < 0) mend();
      else app_.nav->push((app_.advanced() ? kLines : kTiles)[sel_].open(app_));
      return true;
    }
    if (k.key != Key::Char) return false;
    if (k.ch == 'i' || k.ch == 'I') return details(), true;
    if (k.repeat || busy_ || !ready_) return true;
    if (k.ch == 'a' || k.ch == 'A') {
      const bool more = !app_.advanced();
      app_.change(alive_, [more](json& c) { c["advanced"] = more; }, [this, more](const std::string& e) {
        if (!e.empty()) return app_.error(e);
        app_.info(more ? "Advanced: the whole menu" : "Simple: what most people need");
        sel_ = std::min(sel_, 0), fill();
      });
      return true;
    }
    if (k.ch != ' ') return false;
    if (on()) app_.confirm("Switch the router off?", "The machines behind it lose their network. Ports go back to what they were.", [this] { turn(false); });
    else if (!app_.status["set_up"].get<bool>() && app_.config["networks"].empty()) app_.nav->push(make_setup_screen(app_));
    else turn(true);
    return true;
  }

 private:
  struct Node {
    lv_obj_t *icon, *name, *small;
  };
  struct Wire {
    lv_obj_t *line, *above;
    std::array<lv_obj_t*, kDots> dots;
    double down = 0, up = 0;
  };
  struct Tile {
    lv_obj_t *box, *icon, *title, *small;
  };
  bool on() const { return app_.status.is_object() && app_.status.value("on", false); }
  // The first thing that one key can mend.
  const json* cure() const {
    if (!ready_ || busy_) return nullptr;
    for (const auto& h : app_.status["hints"]) if (h["fix"] != "") return &h;
    return nullptr;
  }

  lv_obj_t* caption(const lv_font_t* f, uint32_t c, int x, int y, int w = 102) {
    lv_obj_t* l = make_label(hero_, f, c, "");
    lv_obj_set_pos(l, x - w / 2, y);
    lv_obj_set_size(l, w, 14);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
  }

  void details() {
    const json& s = app_.status;
    if (!ready_) {
      return app_.show_text("The service", "ZeroRouter works in the background as the system service \"zerorouter\". It can't be reached:\n " + (s.is_object() ? s.value("error", "") : "") +
                                               "\n\nIn a terminal:\n sudo systemctl restart zerorouter.socket\n systemctl status zerorouter\n\nIf that does not help, install the package again.");
    }
    std::string t;
    for (const auto& p : s["problems"]) t += p.get<std::string>() + "\n\n";
    for (const auto& h : s["hints"]) t += h["text"].get<std::string>() + "\n\n";
    const json& o = s["outside"];
    std::string dns;
    for (const auto& d : o["dns"]) dns += (dns.empty() ? "" : ", ") + d.get<std::string>();
    const auto or_none = [](const std::string& v) { return v.empty() ? std::string("none") : v; };
    t += "INTERNET SIDE\n " + or_none(o["label"]) + "\n Address: " + or_none(o["address"]) + "\n Router: " + or_none(o["gateway"]) + "\n Name servers: " + or_none(dns) + "\n In: " + speed_text(o["in"]) + ", out: " + speed_text(o["out"]) + "\n";
    for (const auto& n : s["networks"]) {
      const std::string d = n["dhcp"];
      t += "\n" + n["name"].get<std::string>() + "\n Address: " + n["address"].get<std::string>() + (n["up"].get<bool>() ? "" : " (not up)") + "\n Machines: " + std::to_string(n["machines"].get<int>()) +
           "\n Addresses by DHCP: " + (d == "other" ? "another server is there" : d == "looking" ? "checking" : d) + "\n To them: " + speed_text(n["out"]) + ", from them: " + speed_text(n["in"]) + "\n";
    }
    app_.show_text("Details", t);
  }

  void mend() {
    const json* h = cure();
    if (!h) return;
    const std::string id = (*h)["id"];
    if (id == "setup" || id == "wifi") return app_.nav->push(make_setup_screen(app_));
    busy_ = true, doing_ = "One moment...";
    fill();
    app_.ask(alive_, {{"do", "fix"}, {"id", id}}, [this](json r) {
      busy_ = false, sel_ = 0;
      if (r.value("ok", false)) app_.status = r, app_.info("Done");
      else app_.error(r.value("error", ""));
      fill();
    });
  }

  void turn(bool on) {
    busy_ = true, doing_ = on ? "Switching on..." : "Switching off...";
    fill();
    app_.ask(alive_, {{"do", "switch"}, {"on", on}}, [this, on](json r) {
      busy_ = false;
      if (r.value("ok", false)) app_.status = r;
      else app_.error(r.value("error", ""));
      if (on && r.value("ok", false)) app_.start_helper(alive_);
      fill();
    });
  }

  void refresh() {
    last_ = app_.now;
    if (loading_ || busy_) return;
    loading_ = true;
    app_.refresh(alive_, [this](bool ok) {
      loading_ = false;
      if (ok && !ready_ && on()) app_.start_helper(alive_);
      const bool first = ok && !ready_;
      ready_ = ok;
      // The person came to a router that needs something: Enter does it.
      if (first && cure() && (*cure())["id"].get<std::string>().rfind("use:", 0) != 0) sel_ = -1;
      if (!busy_) fill();
    });
  }

  void move_dots(uint32_t now) {
    for (Wire& w : wires_) {
      for (size_t d = 0; d < kDots; ++d) {
        // Down goes right, up goes left. The more, the quicker and the more dots.
        const double most = std::max(w.down, w.up) * 8;
        const size_t shown = most < 2e3 ? 0 : most < 5e5 ? 1 : most < 2e7 ? 2 : 3;
        if (d >= shown) {
          lv_obj_add_flag(w.dots[d], LV_OBJ_FLAG_HIDDEN);
          continue;
        }
        lv_obj_remove_flag(w.dots[d], LV_OBJ_FLAG_HIDDEN);
        const uint32_t period = most < 5e5 ? 2400 : most < 2e7 ? 1500 : 900;
        const int at = static_cast<int>((now + period * d / shown) % period * 59 / period);
        lv_obj_set_x(w.dots[d], lv_obj_get_x(w.line) + (w.down >= w.up ? at : 59 - at));
        paint(w.dots[d], w.down >= w.up ? color::kAccent : color::kUp);
      }
    }
  }

  void fill() {
    const json& s = app_.status;
    const bool more = app_.advanced();
    if (sel_ >= (more ? kMenu : kSimple)) sel_ = 0;  // the mode was changed elsewhere
    for (int i = 0; i < kMenu; ++i) {
      const Tile& t = tiles_[static_cast<size_t>(i)];
      if (i >= kSimple && !more) {
        lv_obj_add_flag(t.box, LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      lv_obj_remove_flag(t.box, LV_OBJ_FLAG_HIDDEN);
      const Item& it = (more ? kLines : kTiles)[i];
      const bool chosen = i == sel_;
      paint(t.box, chosen ? color::kSelect : color::kPanel);
      lv_obj_set_style_border_width(t.box, chosen ? 1 : 0, 0);
      lv_obj_set_style_border_color(t.box, lv_color_hex(color::kAccent), 0);
      lv_label_set_text(t.title, it.title);
      lv_obj_set_style_text_font(t.title, more ? app_.fonts.bold : app_.fonts.small, 0);
      const int size = more ? 16 : 24;
      lv_obj_set_size(t.icon, size, size);
      set_icon(t.icon, it.icon, size, chosen ? color::kText : color::kAccent);
      if (more) {
        lv_obj_set_pos(t.box, 4 + i % 2 * 158, 105 + i / 2 * 21);
        lv_obj_set_size(t.box, 154, 20);
        lv_obj_align(t.icon, LV_ALIGN_LEFT_MID, 6, 0), lv_obj_align(t.title, LV_ALIGN_LEFT_MID, 28, 0), lv_obj_align(t.small, LV_ALIGN_RIGHT_MID, -8, 0);
      } else {
        lv_obj_set_pos(t.box, 4 + i * 63, 105);
        lv_obj_set_size(t.box, 60, 62);
        lv_obj_align(t.icon, LV_ALIGN_TOP_MID, 0, 6), lv_obj_align(t.title, LV_ALIGN_TOP_MID, 0, 32), lv_obj_align(t.small, LV_ALIGN_TOP_MID, 0, 46);
      }
    }

    lv_label_set_text(keys_, !ready_ ? "" : on() ? (more ? "Space: off   A: simple" : "Space: off   A: advanced") : more ? "Space: on   A: simple" : "Space: on   A: advanced");
    std::string text = s.is_null() ? "Starting..." : "The service is not running. Enter: what to do", pill = "...";
    uint32_t c = s.is_null() ? color::kDim : color::kBad;
    Icon sign = s.is_null() ? Icon::Bolt : Icon::Warn;
    std::array<uint32_t, 3> tone{color::kStopped, color::kStopped, color::kStopped};
    std::array<uint32_t, 2> wire{color::kCard, color::kCard};
    for (Wire& w : wires_) w.down = w.up = 0;
    if (ready_) {
      const std::string state = s["state"], online = s["outside"]["online"]["state"];
      const json &o = s["outside"], &nets = s["networks"];
      const bool running = on();
      text = s["text"];
      c = state == "on" ? color::kGood : state == "waiting" ? color::kWarn : state == "problem" ? color::kBad : color::kDim;
      sign = state == "on" ? Icon::Check : state == "off" ? Icon::Off : Icon::Warn;
      pill = running ? (state == "on" ? "On" : "Check") : "Off";
      if (state == "on" && !s["hints"].empty()) text = s["hints"][0]["text"], c = color::kInfo, sign = Icon::Bolt;

      std::string address = o["address"], network;
      address = address.substr(0, address.find('/'));
      const bool any = !o["port"].get<std::string>().empty();
      for (const auto& p : s["ports"]) if (p["key"] == o["port"]) network = p.value("network", "");
      set_icon(nodes_[0].icon, any && o["wifi"].get<bool>() ? Icon::Wifi : Icon::Globe, 28, color::kStopped);
      lv_label_set_text(nodes_[0].name, !any ? "Internet" : !network.empty() ? network.c_str() : o["label"].get<std::string>().c_str());
      lv_label_set_text(nodes_[0].small, !any ? "no port" : !running ? "" : online == "none" ? "no internet" : !address.empty() ? address.c_str() : o["wifi"].get<bool>() ? "not connected" : o["cable"].get<bool>() ? "no address" : "no cable");
      int machines = 0, cables = 0;
      double down = 0, up = 0;
      bool ready = false;
      for (const auto& n : nets) machines += n["machines"].get<int>(), cables += n["cables"].get<int>(), ready = ready || n["up"].get<bool>(), down += n["out"].get<double>(), up += n["in"].get<double>();
      const auto many = [](size_t n, const std::string& one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); };
      std::string own = nets.empty() ? "" : nets[0]["address"].get<std::string>();
      // Somebody can come in from home: that must not be forgotten.
      const bool home = s["remote"]["open"];
      lv_label_set_text(nodes_[1].name, "This Zero");
      lv_label_set_text(nodes_[1].small, home ? "open from home" : own.substr(0, own.find('/')).c_str());
      lv_obj_set_style_text_color(nodes_[1].small, lv_color_hex(home ? color::kWarn : color::kDim), 0);
      lv_label_set_text(nodes_[2].name, running ? many(static_cast<size_t>(machines), "machine").c_str() : "Machines");
      lv_label_set_text(nodes_[2].small, nets.size() == 1 ? nets[0]["name"].get<std::string>().c_str() : nets.empty() ? "no port" : many(nets.size(), "network").c_str());
      if (running) {
        tone[1] = color::kAccent;
        tone[0] = wire[0] = address.empty() ? (any ? color::kWarn : color::kCard) : online == "none" ? color::kBad : color::kGood;
        if (!any) tone[0] = color::kStopped;
        tone[2] = wire[1] = machines ? color::kGood : ready && cables ? color::kInfo : color::kWarn;
        wires_[0].down = o["in"], wires_[0].up = o["out"], wires_[1].down = down, wires_[1].up = up;
      }
      const int ms = o["online"]["ms"];
      lv_label_set_text(wires_[0].above, running && ms >= 0 ? (std::to_string(ms) + " ms").c_str() : "");
      lv_label_set_text(wires_[1].above, running && machines ? (short_speed(std::max(down, up)) + "bit/s").c_str() : "");
      const auto small = [&](int i, const std::string& t) { lv_label_set_text(tiles_[static_cast<size_t>(i)].small, t.c_str()); };
      if (more) {
        const json& cfg = app_.config;
        const auto count = [](size_t n) { return n ? std::to_string(n) : std::string(); };
        size_t free = 0;
        for (const auto& p : s["ports"]) free += p["job"] == "";
        std::string p = s["dynamic"];
        std::transform(p.begin(), p.end(), p.begin(), [](unsigned char x) { return static_cast<char>(std::toupper(x)); });
        small(0, free ? std::to_string(free) + " free" : count(s["ports"].size()));
        small(1, count(nets.size()));
        small(2, running ? count(static_cast<size_t>(machines)) : "");
        small(3, count(cfg["forwards"].size() + cfg["maps"].size() + cfg["names"].size()));
        small(4, p != "OFF" ? p : count(cfg["routes"].size()));
        small(5, s["remote"]["open"].get<bool>() ? "open" : "");
      } else {
        small(0, s["set_up"].get<bool>() ? "done" : "start here");
        small(1, running ? std::to_string(machines) + " here" : "");
        small(2, running ? short_speed(o["in"].get<double>() + o["out"].get<double>()) : "");
        small(3, s["web"]["on"].get<bool>() ? "on" : "off");
        small(4, s["remote"]["open"].get<bool>() ? "open" : app_.config["boot"].get<bool>() ? "starts itself" : "");
      }
    }
    const json* h = cure();
    if (!h && sel_ < 0) sel_ = 0;
    if (busy_) text = doing_, c = color::kInfo, sign = Icon::Off, pill = "...";
    else if (h && (sel_ < 0 || !on())) text = (*h)["text"];
    lv_label_set_text(state_, pill.c_str());
    paint(pill_, pill == "On" ? 0x23803A : pill == "Check" ? 0x8A5A12 : 0x3A4350);
    set_icon(sign_, sign, 16, c);
    lv_label_set_text(text_, text.c_str());
    lv_label_set_text(fix_, !h ? "" : sel_ < 0 ? ("Enter: " + (*h)["fix"].get<std::string>()).c_str() : ("\xE2\x96\xB2 " + (*h)["fix"].get<std::string>()).c_str());
    lv_obj_update_layout(fix_);
    lv_obj_set_width(text_, 280 - (h ? lv_obj_get_width(fix_) + 6 : 0));
    paint(banner_, sel_ < 0 ? color::kSelect : color::kPanel);
    lv_obj_set_style_border_width(banner_, sel_ < 0 ? 1 : 0, 0);
    lv_obj_set_style_border_color(banner_, lv_color_hex(color::kAccent), 0);
    for (size_t i = 0; i < 3; ++i) lv_obj_set_style_image_recolor(nodes_[i].icon, lv_color_hex(tone[i]), 0);
    for (size_t i = 0; i < 2; ++i) paint(wires_[i].line, wire[i]);
  }

  lv_obj_t *keys_, *pill_, *state_, *hero_, *banner_, *sign_, *text_, *fix_;
  std::array<Node, 3> nodes_{};
  std::array<Wire, 2> wires_{};
  std::array<Tile, kMenu> tiles_{};
  int sel_ = 0, esc_ = 0;  // sel_ -1: the banner
  uint32_t last_ = 0, drawn_ = 0;
  bool loading_ = false, busy_ = false, ready_ = false;
  std::string doing_;
};
}  // namespace

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }

}  // namespace zerorouter::ui
