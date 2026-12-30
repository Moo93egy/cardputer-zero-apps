// How to get in: the web page's address with a QR code and its password, and the hotspot's.
#include <algorithm>

#include "ui/common.h"

namespace zerorouter::ui {
namespace {

class ConnectScreen : public Screen {
 public:
  explicit ConnectScreen(App& app) : Screen(app), header_(root_, app.fonts, "Web page") {
    frame_ = lv_obj_create(root_);
    lv_obj_remove_style_all(frame_);
    lv_obj_set_pos(frame_, 8, 25);
    lv_obj_set_size(frame_, 122, 122);
    lv_obj_set_style_radius(frame_, 6, 0);
    lv_obj_set_style_bg_opa(frame_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(frame_, lv_color_hex(0xFFFFFF), 0);
    code_ = lv_qrcode_create(frame_);
    lv_qrcode_set_size(code_, 108);
    lv_qrcode_set_dark_color(code_, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(code_, lv_color_hex(0xFFFFFF));
    lv_obj_center(code_);
    none_ = make_icon(root_, Icon::Web, 28, color::kStopped);
    lv_obj_set_pos(none_, 55, 70);
    const auto text = [&](const lv_font_t* f, uint32_t c, int y, int h) {
      lv_obj_t* l = make_label(root_, f, c, "");
      lv_obj_set_pos(l, 140, y);
      lv_obj_set_size(l, 174, h);
      lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
      return l;
    };
    what_ = text(app.fonts.small, color::kDim, 25, 28), big_ = text(app.fonts.bold, color::kAccent, 56, 18);
    key_ = text(app.fonts.small, color::kDim, 82, 14), password_ = text(app.fonts.title, color::kText, 96, 24), more_ = text(app.fonts.small, color::kDim, 122, 28);
    foot_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(foot_, 8, 153);
    fill();
  }

  void tick(uint32_t now) override {
    if (now - last_ < 2000 || busy_) return;
    last_ = now;
    app_.refresh(alive_, [this](bool ok) {
      if (ok) fill();
    });
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (busy_ || !app_.status.contains("web")) return true;
    const bool on = app_.status["web"]["on"], has = app_.status["web"]["password"];
    const size_t spots = app_.config["hotspots"].size();
    if (spots && (k.key == Key::Tab || k.key == Key::Right || k.key == Key::Left)) return page_ = (page_ + 1) % (spots + 1), fill(), true;
    if (page_) return k.key == Key::Enter ? (app_.nav->pop(), true) : false;
    if (k.key == Key::Enter) {
      if (on) app_.nav->pop();
      else turn_on(!has);
      return true;
    }
    if (k.key != Key::Char) return false;
    if (k.ch == 'n' || k.ch == 'N') {
      app_.confirm("Make a new password?", "The old one stops working at once.", [this] { turn_on(true); });
      return true;
    }
    if (k.ch == 'o' || k.ch == 'O') {
      own();
      return true;
    }
    if (on && k.ch == ' ') return save(false), true;
    return false;
  }

 private:
  static std::string escaped(const std::string& s) {
    std::string o;
    for (const char c : s) {
      if (std::string("\\;,:\"").find(c) != std::string::npos) o += '\\';
      o += c;
    }
    return o;
  }
  void save(bool on) {
    busy_ = true;
    app_.change(alive_, [on](json& c) { c["web"]["on"] = on; }, [this](const std::string& e) {
      busy_ = false;
      if (!e.empty()) return app_.error(e);
      app_.refresh(alive_, [this](bool) { fill(); });
    });
  }
  void turn_on(bool fresh) {
    if (!fresh) return save(true);
    set_password(new_password(), true);
  }
  void set_password(const std::string& p, bool show) {
    busy_ = true;
    app_.ask(alive_, {{"do", "password"}, {"password", p}}, [this, p, show](json r) {
      busy_ = false;
      if (!r.value("ok", false)) return app_.error(r.value("error", ""));
      app_.web_password = show ? p : "";
      save(true);
    });
  }
  void own() {
    app_.nav->push(std::make_unique<FormScreen>(app_, "Your own password", std::vector<Field>{password_field("password", "Password", "8 characters or more"), button_field("save", "Save")}, [this](FormScreen& fs, const std::string&) {
      if (fs.value("password").size() < 8) return fs.set_status("The password needs at least 8 characters", true);
      set_password(fs.value("password"), false);
      app_.nav->pop();
    }));
  }

  void set(lv_obj_t* l, const std::string& t) { lv_label_set_text(l, t.c_str()); }
  void fill() {
    if (!app_.status.contains("web")) return;
    const json& w = app_.status["web"];
    const auto& spots = app_.config["hotspots"];
    std::string code;
    if (page_ > spots.size()) page_ = 0;
    if (page_) {
      const json& h = spots[page_ - 1];
      header_.set_title("Hotspot");
      code = "WIFI:T:WPA;S:" + escaped(h["name"]) + ";P:" + escaped(h["password"]) + ";" + (h.value("hidden", false) ? "H:true;" : "") + ";";
      set(what_, "Point a phone's camera at the code to join"), set(big_, h["name"]), set(key_, "Password"), set(password_, h["password"]);
      set(more_, ""), set(foot_, "Tab: web page   Esc: back");
    } else {
      const bool on = w["on"], running = app_.status["on"];
      header_.set_title("Web page");
      const std::string url = w["urls"].empty() ? "" : w["urls"][0].get<std::string>();
      if (on && !url.empty()) {
        code = url;
        set(what_, running ? "On a machine behind the Zero, open" : "Works while the router is on. Then open"), set(big_, url), set(key_, "Password");
        set(password_, app_.web_password.empty() ? "the one you chose" : app_.web_password);
        set(more_, app_.web_password.empty() ? "" : "Write it down. It is not shown again after you close the app.");
        set(foot_, spots.empty() ? "N: new password  O: your own  Space: off" : "N: new password  O: your own  Space: off  Tab: hotspot");
      } else {
        set(what_, "Manage the router in a browser."), set(big_, "It is off"), set(key_, ""), set(password_, ""), set(more_, "Enter: switch it on");
        set(foot_, "Esc: back");
      }
      lv_obj_set_style_text_font(password_, on && app_.web_password.empty() ? app_.fonts.normal : app_.fonts.title, 0);
    }
    header_.set_hint(page_ || !w["on"].get<bool>() ? "" : "Enter: done");
    if (code.empty()) {
      lv_obj_add_flag(frame_, LV_OBJ_FLAG_HIDDEN), lv_obj_remove_flag(none_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_remove_flag(frame_, LV_OBJ_FLAG_HIDDEN), lv_obj_add_flag(none_, LV_OBJ_FLAG_HIDDEN);
      if (code != shown_) lv_qrcode_update(code_, code.data(), static_cast<uint32_t>(code.size())), shown_ = code;
    }
  }

  Header header_;
  lv_obj_t *frame_, *code_, *none_, *what_, *big_, *key_, *password_, *more_, *foot_;
  std::string shown_;
  size_t page_ = 0;  // 0: the web page, then the hotspots
  uint32_t last_ = 0;
  bool busy_ = false;
};
}  // namespace

std::unique_ptr<Screen> make_connect_screen(App& app) { return std::make_unique<ConnectScreen>(app); }

}  // namespace zerorouter::ui
