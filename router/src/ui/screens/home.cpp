// The first screen: internet side, the Zero, and what is behind it, with the way to everything else.
#include <algorithm>
#include <array>
#include <csignal>
#include <cstdlib>

#include "ui/common.h"

namespace zerorouter::ui {
namespace {
struct Item {
  const char* title;
  std::unique_ptr<Screen> (*open)(App&);
};
constexpr int kItems = 6;
const Item kList[kItems] = {{"Ports", make_ports_screen}, {"Networks", make_networks_screen}, {"Machines", make_machines_screen},
                            {"Rules", make_rules_screen}, {"Routes", make_routes_screen}, {"Settings", make_settings_screen}};

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app) : Screen(app), header_(root_, app.fonts, "ZeroRouter") {
    header_.set_hint("Space: on/off  I: details");
    left_ = card(4, 106, "Internet side");
    middle_ = card(121, 78, "This Zero");
    right_ = card(210, 106, "Behind it");
    for (const int x : {110, 199}) {
      lv_obj_t* line = lv_obj_create(root_);
      lv_obj_remove_style_all(line);
      lv_obj_set_pos(line, x, 45);
      lv_obj_set_size(line, 11, 3);
      lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
      (x == 110 ? wire_out_ : wire_in_) = line;
    }
    pill_ = box(middle_.box, 22, 18, 34, 16, 8);
    knob_ = box(pill_, 2, 2, 12, 12, 6);
    text_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(text_, 6, 76);
    lv_obj_set_size(text_, 308, 14);
    lv_label_set_long_mode(text_, LV_LABEL_LONG_MODE_DOTS);
    for (int i = 0; i < kItems; ++i) {
      Row& r = rows_[static_cast<size_t>(i)];
      r.box = box(root_, 4 + i % 2 * 158, 93 + i / 2 * 26, 154, 23, 5);
      r.title = make_label(r.box, app.fonts.bold, color::kText, kList[i].title);
      lv_obj_align(r.title, LV_ALIGN_LEFT_MID, 8, 0);
      r.small = make_label(r.box, app.fonts.small, color::kDim, "");
      lv_obj_align(r.small, LV_ALIGN_RIGHT_MID, -8, 0);
    }
    fill();
  }

  void on_show() override {
    fill();
    refresh();
  }
  void tick(uint32_t now) override {
    if (now - last_ >= 1000) refresh();
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      if (++esc_ >= 2 && !std::getenv("ZEROROUTER_SCRIPT")) std::raise(SIGTERM);
      else app_.info(on() ? "Esc again to quit. The router stays on." : "Press Esc again to quit");
      return true;
    }
    esc_ = 0;
    int to = sel_;
    if (k.key == Key::Up) to -= 2;
    else if (k.key == Key::Down) to += 2;
    else if (k.key == Key::Left) to -= 1;
    else if (k.key == Key::Right) to += 1;
    if (to != sel_) {
      sel_ = (to + kItems) % kItems;
      fill();
      return true;
    }
    if (k.key == Key::Enter) {
      if (ready_) app_.nav->push(kList[sel_].open(app_));
      else details();
      return true;
    }
    if (k.key != Key::Char) return false;
    if (k.ch == 'i' || k.ch == 'I') return details(), true;
    if (k.ch != ' ') return false;
    if (k.repeat || switching_ || !ready_) return true;
    if (app_.config["networks"].empty() && !on()) {
      app_.info("First choose what each port does");
      app_.nav->push(make_ports_screen(app_));
      return true;
    }
    if (on()) app_.confirm("Switch the router off?", "The machines behind it lose their network. Ports go back to what they were.", [this] { turn(false); });
    else turn(true);
    return true;
  }

 private:
  struct Card {
    lv_obj_t *box, *head, *big, *small;
  };
  struct Row {
    lv_obj_t *box, *title, *small;
  };
  bool on() const { return app_.status.is_object() && app_.status.value("on", false); }

  static lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h, int radius) {
    lv_obj_t* b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, radius, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color::kPanel), 0);
    return b;
  }
  Card card(int x, int w, const char* title) {
    Card c{};
    c.box = box(root_, x, 21, w, 52, 6);
    lv_obj_set_style_border_width(c.box, 1, 0);
    lv_obj_set_style_border_color(c.box, lv_color_hex(color::kCard), 0);
    const auto line = [&](const lv_font_t* f, uint32_t col, int y, const char* t) {
      lv_obj_t* l = make_label(c.box, f, col, t);
      lv_obj_set_pos(l, 2, y);
      lv_obj_set_width(l, w - 6);
      lv_obj_set_height(l, lv_font_get_line_height(f));
      lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
      lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
      return l;
    };
    c.head = line(app_.fonts.small, color::kDim, 1, title);
    c.big = line(app_.fonts.bold, color::kText, 17, "");
    c.small = line(app_.fonts.small, color::kDim, 34, "");
    return c;
  }

  void details() {
    const json& s = app_.status;
    if (!ready_) {
      return app_.show_text("The service", "ZeroRouter works in the background as the system service \"zerorouter\". It can't be reached:\n " + (s.is_object() ? s.value("error", "") : "") +
                                               "\n\nIn a terminal:\n sudo systemctl restart zerorouter.socket\n systemctl status zerorouter\n\nIf that does not help, install the package again.");
    }
    std::string t;
    for (const auto& p : s["problems"]) t += p.get<std::string>() + "\n\n";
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

  void turn(bool on) {
    switching_ = true;
    app_.status["on"] = on;
    fill();
    app_.ask(alive_, {{"do", "switch"}, {"on", on}}, [this, on](json r) {
      switching_ = false;
      if (r.value("ok", false)) app_.status = r;
      else app_.error(r.value("error", ""));
      if (on && r.value("ok", false)) app_.start_helper(alive_);
      fill();
    });
  }

  void refresh() {
    last_ = app_.now;
    if (loading_ || switching_) return;
    loading_ = true;
    app_.refresh(alive_, [this](bool ok) {
      loading_ = false;
      if (ok && !ready_ && on()) app_.start_helper(alive_);
      ready_ = ok;
      if (!switching_) fill();
    });
  }

  void set(const Card& c, const std::string& big, const std::string& small, bool good) {
    lv_label_set_text(c.big, big.c_str());
    lv_label_set_text(c.small, small.c_str());
    lv_obj_set_style_text_color(c.big, lv_color_hex(good ? color::kText : color::kDim), 0);
  }

  void fill() {
    const json& s = app_.status;
    for (int i = 0; i < kItems; ++i) lv_obj_set_style_bg_color(rows_[static_cast<size_t>(i)].box, lv_color_hex(i == sel_ ? color::kSelect : color::kPanel), 0);
    lv_obj_set_style_bg_color(pill_, lv_color_hex(on() ? color::kGood : 0x3A4350), 0);
    lv_obj_set_style_bg_color(knob_, lv_color_hex(on() ? 0xFFFFFF : 0xAAB4C0), 0);
    lv_obj_set_x(knob_, on() ? 20 : 2);
    std::string text = s.is_null() ? "Starting..." : "The service is not running. Enter: what to do";
    uint32_t c = s.is_null() ? color::kDim : color::kBad, out = color::kCard, in = color::kCard;
    if (ready_) {
      const std::string state = s["state"];
      text = s["text"];
      c = state == "on" ? color::kGood : state == "waiting" ? color::kWarn : state == "problem" ? color::kBad : color::kDim;
      const json& o = s["outside"];
      std::string address = o["address"];
      address = address.substr(0, address.find('/'));
      const bool any = !o["port"].get<std::string>().empty();
      set(left_, !address.empty() ? address : !any ? "no port" : !on() ? o["label"].get<std::string>() : o["cable"].get<bool>() ? "no address" : "no cable",
          !address.empty() ? speed_text(o["in"].get<double>() + o["out"].get<double>()) : any && on() ? o["label"].get<std::string>() : "", !address.empty());
      if (!address.empty()) out = color::kGood;
      else if (on() && any) out = color::kWarn;
      int machines = 0, cables = 0;
      bool up = false;
      for (const auto& n : s["networks"]) machines += n["machines"].get<int>(), cables += n["cables"].get<int>(), up = up || n["up"].get<bool>();
      const size_t nets = s["networks"].size();
      const auto many = [](size_t n, const std::string& one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); };
      set(right_, on() ? many(static_cast<size_t>(machines), "machine") : many(nets, "network"), on() ? many(nets, "network") : "", on());
      if (up && cables) in = color::kGood;
      else if (on() && nets) in = color::kWarn;
      set(middle_, "", on() ? "on" : "off", true);
      const json& cfg = app_.config;
      const auto small = [&](int i, const std::string& t) { lv_label_set_text(rows_[static_cast<size_t>(i)].small, t.c_str()); };
      const auto count = [&](size_t n) { return n ? std::to_string(n) : std::string(); };
      size_t free = 0;
      for (const auto& p : s["ports"]) free += p["job"] == "";
      small(0, free ? std::to_string(free) + " free" : count(s["ports"].size()));
      small(1, count(nets));
      small(2, on() ? count(static_cast<size_t>(machines)) : "");
      small(3, count(cfg["forwards"].size() + cfg["maps"].size() + cfg["names"].size()));
      std::string p = s["dynamic"];
      std::transform(p.begin(), p.end(), p.begin(), [](unsigned char x) { return static_cast<char>(std::toupper(x)); });
      small(4, p != "OFF" ? p : count(cfg["routes"].size()));
      small(5, s["web"]["on"].get<bool>() ? "web page on" : "");
    }
    lv_obj_set_style_bg_color(wire_out_, lv_color_hex(out), 0);
    lv_obj_set_style_bg_color(wire_in_, lv_color_hex(in), 0);
    lv_label_set_text(text_, text.c_str());
    lv_obj_set_style_text_color(text_, lv_color_hex(c), 0);
  }

  Header header_;
  Card left_{}, middle_{}, right_{};
  lv_obj_t *wire_out_ = nullptr, *wire_in_ = nullptr, *pill_, *knob_, *text_;
  std::array<Row, kItems> rows_{};
  int sel_ = 0, esc_ = 0;
  uint32_t last_ = 0;
  bool loading_ = false, switching_ = false, ready_ = false;
};
}  // namespace

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }

}  // namespace zerorouter::ui
