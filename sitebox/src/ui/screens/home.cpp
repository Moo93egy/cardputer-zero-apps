// The first screen: the four services with their switches, and the Ethernet port they work on.
#include <algorithm>
#include <array>
#include <csignal>
#include <cstdlib>

#include "ui/app.h"

namespace sitebox::ui {
namespace {
using nlohmann::json;

struct Service {
  const char* id;
  const char* title;
  std::unique_ptr<Screen> (*open)(App&);
};
constexpr int kServices = 4, kRows = 5, kRowH = 29, kTop = 21;
const Service kList[kRows] = {{"dhcp", "Addresses", make_devices_screen}, {"files", "Files", make_files_screen}, {"time", "Time", make_clock_screen},
                              {"log", "Messages", make_messages_screen}, {"", "Ethernet port", make_port_form}};
const char* const kSmall[kRows] = {"DHCP", "TFTP and FTP", "NTP", "syslog", ""};

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app) : Screen(app), header_(root_, app.fonts, "SiteBox") {
    header_.set_hint("Space: on/off  Enter: open");
    for (int i = 0; i < kRows; ++i) {
      Row& r = rows_[static_cast<size_t>(i)];
      r.box = lv_obj_create(root_);
      lv_obj_remove_style_all(r.box);
      lv_obj_set_size(r.box, 312, kRowH - 2);
      lv_obj_set_pos(r.box, 4, kTop + i * (kRowH + 1));
      lv_obj_set_style_radius(r.box, 5, 0);
      lv_obj_set_style_bg_opa(r.box, LV_OPA_COVER, 0);
      r.title = make_label(r.box, app.fonts.bold, color::kText, kList[i].title);
      lv_obj_set_pos(r.title, 8, 0);
      r.small = make_label(r.box, app.fonts.small, color::kDim, kSmall[i]);
      lv_obj_align_to(r.small, r.title, LV_ALIGN_OUT_RIGHT_BOTTOM, 6, -1);
      r.text = make_label(r.box, app.fonts.small, color::kDim, "");
      lv_obj_set_pos(r.text, 8, 13);
      lv_obj_set_size(r.text, i < kServices ? 252 : 296, 14);
      lv_label_set_long_mode(r.text, LV_LABEL_LONG_MODE_DOTS);
      if (i >= kServices) continue;
      r.pill = lv_obj_create(r.box);
      lv_obj_remove_style_all(r.pill);
      lv_obj_set_size(r.pill, 34, 16);
      lv_obj_align(r.pill, LV_ALIGN_RIGHT_MID, -8, 0);
      lv_obj_set_style_radius(r.pill, 8, 0);
      lv_obj_set_style_bg_opa(r.pill, LV_OPA_COVER, 0);
      r.knob = lv_obj_create(r.pill);
      lv_obj_remove_style_all(r.knob);
      lv_obj_set_size(r.knob, 12, 12);
      lv_obj_set_style_radius(r.knob, 6, 0);
      lv_obj_set_style_bg_opa(r.knob, LV_OPA_COVER, 0);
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
      if (++esc_ >= 2 && !std::getenv("SITEBOX_SCRIPT")) std::raise(SIGTERM);
      else app_.info(app_.status.value("any_on", false) ? "Esc again to quit. What is on stays on." : "Press Esc again to quit");
      return true;
    }
    esc_ = 0;
    if (k.key == Key::Up || k.key == Key::Down) {
      sel_ = (sel_ + (k.key == Key::Down ? 1 : kRows - 1)) % kRows;
      fill();
      return true;
    }
    if (k.key == Key::Enter) {
      if (ready_) app_.nav->push(kList[sel_].open(app_));
      else app_.show_text("The service", "SiteBox works in the background as the system service \"sitebox\". It can't be reached:\n " + app_.status.value("error", "") +
                                             "\n\nIn a terminal:\n sudo systemctl restart sitebox.socket\n systemctl status sitebox\n\nIf that does not help, install the package again.");
      return true;
    }
    if (k.key == Key::Char && k.ch == ' ' && ready_ && sel_ < kServices) {
      if (k.repeat || switching_) return true;
      const std::string id = kList[sel_].id;
      const bool on = !app_.status[id].value("on", false);
      switching_ = true;
      app_.status[id]["on"] = on;
      fill();
      app_.ask(alive_, {{"do", "switch"}, {"service", id}, {"on", on}}, [this](json r) {
        switching_ = false;
        if (r.value("ok", false)) app_.status = r;
        else app_.error(r.value("error", ""));
        fill();
      });
      return true;
    }
    return false;
  }

 private:
  struct Row {
    lv_obj_t *box, *title, *small, *text, *pill = nullptr, *knob = nullptr;
  };

  void refresh() {
    last_ = app_.now;
    if (loading_ || switching_) return;
    loading_ = true;
    app_.work->run(alive_, [l = app_.link] {
      const json s = l->call({{"do", "status"}});
      return json{{"status", s}, {"config", s.value("ok", false) ? l->call({{"do", "config"}}) : json::object()}};
    }, [this](json r) {
      loading_ = false;
      if (switching_) return;  // it was asked before the switch
      app_.status = r["status"];
      ready_ = app_.status.value("ok", false);
      if (ready_) app_.config = r["config"].value("config", json::object());
      fill();
    });
  }

  void fill() {
    const json& s = app_.status;
    for (int i = 0; i < kRows; ++i) {
      Row& r = rows_[static_cast<size_t>(i)];
      lv_obj_set_style_bg_color(r.box, lv_color_hex(i == sel_ ? color::kSelect : color::kPanel), 0);
      uint32_t c = color::kDim;
      std::string text;
      if (!ready_) text = i ? "" : s.is_null() ? "Starting..." : "The service is not running. Enter: what to do", c = s.is_null() ? color::kDim : color::kBad;
      else if (i < kServices) {
        const json& v = s[kList[i].id];
        const std::string state = v.value("state", "off");
        text = state == "off" ? "Off" : v.value("text", "");
        c = state == "on" ? color::kGood : state == "waiting" ? color::kWarn : state == "problem" ? color::kBad : color::kDim;
      } else {
        const json& p = s["port"];
        const std::string set = app_.config.value("fixed", true) ? app_.config.value("address", "") : "address from the network";
        text = p.value("name", "").empty() ? "There is no Ethernet port" : std::string(p.value("cable", false) ? "Cable is in" : "No cable") + ", " + (p.value("address", "").empty() ? set : p.value("address", ""));
        if (!p.value("error", "").empty()) text = p.value("error", ""), c = color::kBad;
      }
      lv_label_set_text(r.text, text.c_str());
      lv_obj_set_style_text_color(r.text, lv_color_hex(c), 0);
      if (!r.pill) continue;
      const bool on = ready_ && s[kList[i].id].value("on", false);
      lv_obj_set_style_bg_color(r.pill, lv_color_hex(on ? color::kGood : 0x3A4350), 0);
      lv_obj_set_style_bg_color(r.knob, lv_color_hex(on ? 0xFFFFFF : 0xAAB4C0), 0);
      lv_obj_set_pos(r.knob, on ? 20 : 2, 2);
    }
  }

  Header header_;
  std::array<Row, kRows> rows_{};
  int sel_ = 0, esc_ = 0;
  uint32_t last_ = 0;
  bool loading_ = false, switching_ = false, ready_ = false;
};
}  // namespace

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }

}  // namespace sitebox::ui
