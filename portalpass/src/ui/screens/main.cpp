// The first screen: is the network open, and if not, why and what to do.
#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdlib>
#include <sstream>

#include "ui/app.h"
#include "ui/form.h"

namespace portalpass::ui {
namespace {

using Kind = portal::State::Kind;
using Level = portal::Finding::Level;

uint32_t level_color(Level l) { return l == Level::Problem ? color::kBad : l == Level::Warning ? color::kWarn : color::kInfo; }

std::vector<std::string> wrap(const std::string& text, size_t width) {
  std::vector<std::string> out;
  std::stringstream ss(text);
  std::string word, line;
  while (ss >> word) {
    if (!line.empty() && line.size() + 1 + word.size() > width) out.push_back(line), line.clear();
    line += (line.empty() ? "" : " ") + word;
  }
  if (!line.empty()) out.push_back(line);
  return out;
}

class MainScreen : public Screen {
 public:
  explicit MainScreen(App& app) : Screen(app), header_(root_, app.fonts, "PortalPass"), list_(root_, app.fonts, 4, 66, 312, 102, 20) {
    dot_ = lv_obj_create(root_);
    lv_obj_remove_style_all(dot_);
    lv_obj_set_size(dot_, 12, 12);
    lv_obj_set_pos(dot_, 10, 28);
    lv_obj_set_style_radius(dot_, 6, 0);
    lv_obj_set_style_bg_opa(dot_, LV_OPA_COVER, 0);
    title_ = make_label(root_, app.fonts.title, color::kText, "");
    lv_obj_set_pos(title_, 30, 23);
    lv_obj_set_width(title_, 284);
    lv_obj_set_height(title_, 22);
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
    detail_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(detail_, 10, 47);
    lv_obj_set_width(detail_, 304);
    lv_obj_set_height(detail_, 15);
    lv_label_set_long_mode(detail_, LV_LABEL_LONG_MODE_DOTS);
  }

  void on_show() override {
    if (!started_) {
      started_ = true;
      check();
    } else {
      fill();
    }
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      if (++esc_ >= 2 && !std::getenv("PORTALPASS_SCRIPT")) std::raise(SIGTERM);
      else app_.info("Press Esc again to quit");
      return true;
    }
    esc_ = 0;
    if (busy_) return true;
    if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      if (i < actions_.size()) actions_[i]();
      return true;
    }
    if (k.key == Key::Char) {
      switch (std::tolower(static_cast<unsigned char>(k.ch))) {
        case 'r': check(); return true;
        case 'b': browser(); return true;
        case 'w': restart_wifi(); return true;
        case 'o': ask_address(); return true;
        case 'p': report(); return true;
        case 's': app_.nav->push(make_settings_screen(app_)); return true;
        default: break;
      }
    }
    return list_.handle_key(k);
  }

 private:
  void busy(const std::string& what, const std::string& detail) {
    busy_ = true;
    paint(color::kInfo, what, detail);
    header_.set_hint("");
    list_.set_rows({});
    actions_.clear();
    list_.set_empty_text("");
  }

  void paint(uint32_t c, const std::string& title, const std::string& detail) {
    lv_obj_set_style_bg_color(dot_, lv_color_hex(c), 0);
    lv_label_set_text(title_, title.c_str());
    lv_label_set_text(detail_, detail.c_str());
  }

  void check() {
    busy("Checking the network...", "Looking for a sign-in page");
    auto e = app_.engine;
    app_.work->run(alive_, [e] { return e->check(); }, [this](portal::State s) { arrived(std::move(s)); });
  }

  void open(const std::string& url) {
    busy("Opening the page...", url);
    auto e = app_.engine;
    app_.work->run(alive_, [e, url] { return e->open(url); }, [this](portal::State s) { arrived(std::move(s)); });
  }

  // A new state from the engine: show it, and go on by itself where that is safe.
  void arrived(portal::State s) {
    busy_ = false;
    app_.state = std::move(s);
    app_.checked = true;
    const portal::State& st = app_.state;
    if (st.kind != Kind::Online || st.after_submit) app_.write_report();
    if (st.kind == Kind::SignIn) {
      if (!st.after_submit && automatic()) return;
      sign_in(st.after_submit ? st.message : "");
    } else if (st.kind == Kind::Online && st.after_submit) {
      app_.info("Signed in. You are online.");
    }
    fill();
  }

  // A saved sign-in marked "by itself", for an encrypted portal whose certificate is trusted.
  bool automatic() {
    const store::Login* l = app_.saved_login();
    const portal::Form* f = app_.state.sign_in_form();
    if (!l || !l->automatic || l->values.empty() || !f || !net::parse_url(f->action).tls()) return false;
    busy("Signing in...", "With the saved sign-in for " + app_.state.net.ssid);
    int button = -1;
    for (size_t i = 0; i < f->inputs.size() && button < 0; ++i) if (f->inputs[i].is_button()) button = static_cast<int>(i);
    auto e = app_.engine;
    app_.typed = l->values;
    app_.work->run(alive_, [e, at = app_.state, v = l->values, button] { return e->submit(at, v, button); },
                   [this](portal::State s) { arrived(std::move(s)); });
    return true;
  }

  void sign_in(const std::string& error) {
    app_.nav->push(make_sign_in_screen(app_, error, [this](portal::State s) {
      app_.nav->pop();
      arrived(std::move(s));
    }));
  }

  void browser() {
    if (app_.demo) {
      app_.info("The demo has no real page to open");
      return;
    }
    app_.nav->push(make_browser_screen(app_, [this] { check(); }));
  }

  void restart_wifi() {
    if (app_.demo || app_.state.net.connection.empty()) {
      app_.info("No Wi-Fi connection to restart");
      return;
    }
    app_.confirm("Restart the Wi-Fi connection?", "It drops for a few seconds and asks the network for a new address. Some networks open only after that.", [this] {
      busy("Restarting the Wi-Fi...", "This can take half a minute");
      app_.work->run(alive_, [n = app_.state.net] { return net::reconnect(n); }, [this](std::string error) {
        busy_ = false;
        if (!error.empty()) {
          app_.error(error);
          fill();
          return;
        }
        check();
      });
    });
  }

  void ask_address() {
    auto f = std::make_unique<FormScreen>(app_, "Open an address", std::vector<Field>{
        note_field("The sign-in page's address, as your phone shows it"), text_field("url", "Address", "", "For example portal.example.com/login"),
        button_field("go", "Open")}, [this](FormScreen& fs, const std::string&) {
      const std::string url = fs.value("url");
      if (url.empty()) return fs.set_status("Type an address", true);
      app_.nav->pop();
      open(url);
    });
    app_.nav->push(std::move(f));
  }

  void certificate() {
    const net::CertInfo c = app_.state.cert;
    const std::string host = app_.state.host, url = app_.state.page.url;
    if (!c.ok) {
      app_.error("The certificate could not be read");
      return;
    }
    std::string d = "For: " + c.subject + (c.issuer == c.subject ? " (made by itself)" : ", by " + c.issuer) + ", until " + c.not_after + "\nSHA-256:";
    for (size_t i = 0; i < c.fingerprint.size(); i += 33) d += "\n" + c.fingerprint.substr(i, 32);
    d += "\nOnly on a Wi-Fi you know: your password goes to this server.";
    app_.confirm("Trust " + host + "?", d, [this, host, url, pin = c.pin] {
      app_.config.pins[host] = pin;
      app_.save();
      app_.engine->trust(host, pin);
      // After a sign-in the portal is asked from the start; a form is never sent twice by itself.
      if (app_.state.after_submit) check();
      else open(url);
    }, true);
  }

  void finding(const portal::Finding& f) {
    std::vector<std::string> lines = wrap(f.title, 42);
    lines.emplace_back("");
    for (auto& l : wrap(f.detail, 42)) lines.push_back(l);
    app_.show_text("What this means", std::move(lines));
  }

  void report() {
    if (!app_.checked) return;
    app_.write_report();
    std::vector<std::string> lines;
    std::stringstream ss(app_.engine->report(app_.state, app_.browser_log));
    if (!app_.report_path.empty()) lines.push_back("Saved as " + app_.report_path);
    std::string l;
    while (std::getline(ss, l)) {
      const std::string indent = l.substr(0, std::min(l.find_first_not_of(' '), l.size()));
      if (l.size() <= 42) lines.push_back(l);
      else for (const auto& w : wrap(l, 42 - std::min<size_t>(indent.size(), 4))) lines.push_back(indent + w);
    }
    app_.show_text("Report", std::move(lines));
  }

  void fill() {
    if (busy_ || !app_.checked) return;
    const portal::State& s = app_.state;
    const std::string where = s.net.ssid.empty() ? s.net.interface : s.net.ssid;
    header_.set_hint(app_.demo ? "DEMO  " + where : where);
    std::vector<ListView::Row> rows;
    actions_.clear();
    auto add = [&](const std::string& text, uint32_t dot, std::function<void()> go, const std::string& right = "") {
      rows.push_back({text, right, false, dot, 0});
      actions_.push_back(std::move(go));
    };
    const std::string site = s.page.title.empty() ? s.host : s.page.title;
    switch (s.kind) {
      case Kind::NoNetwork:
        paint(color::kStopped, "Not connected", s.message.empty() ? "Join a Wi-Fi in the Zero's settings first" : s.message);
        add("Check again", 0, [this] { check(); }, "R");
        break;
      case Kind::Online:
        paint(color::kGood, "You are online", where + (s.net.ip.empty() ? "" : ", address " + s.net.address()));
        add("Check again", 0, [this] { check(); }, "R");
        break;
      case Kind::SignIn:
        paint(color::kWarn, "Sign-in needed", s.message.empty() ? site : s.message);
        add("Sign in", 0, [this] { sign_in(""); }, s.host);
        break;
      case Kind::NeedsBrowser:
        paint(color::kWarn, "Sign-in needed", s.message.empty() ? site : s.message);
        add("Open the page in Chromium", 0, [this] { browser(); }, "B");
        break;
      case Kind::Untrusted:
        paint(color::kBad, "Certificate not trusted", s.host);
        add("Look at the certificate", 0, [this] { certificate(); });
        break;
      case Kind::Stuck:
        paint(color::kBad, "The portal is stuck", s.message);
        add("Try again", 0, [this] { check(); }, "R");
        break;
      case Kind::Blocked:
        paint(color::kBad, "No internet", s.message.empty() ? "And no sign-in page either" : s.message);
        add("Try again", 0, [this] { check(); }, "R");
        break;
    }
    for (const auto& f : s.findings) add(f.title, level_color(f.level), [this, f] { finding(f); });
    if (s.kind != Kind::NeedsBrowser && s.kind != Kind::NoNetwork && s.kind != Kind::Online) add("Open the page in Chromium", 0, [this] { browser(); }, "B");
    if (s.kind != Kind::Online && s.kind != Kind::NoNetwork) {
      add("Type the portal's address", 0, [this] { ask_address(); }, "O");
      add("Restart the Wi-Fi", 0, [this] { restart_wifi(); }, "W");
    }
    add("Report of what happened", 0, [this] { report(); }, "P");
    add("Settings and saved sign-ins", 0, [this] { app_.nav->push(make_settings_screen(app_)); }, "S");
    list_.set_rows(std::move(rows), true);
  }

  Header header_;
  lv_obj_t* dot_;
  lv_obj_t* title_;
  lv_obj_t* detail_;
  ListView list_;
  std::vector<std::function<void()>> actions_;
  bool started_ = false;
  bool busy_ = false;
  int esc_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_main_screen(App& app) { return std::make_unique<MainScreen>(app); }

std::unique_ptr<Screen> make_settings_screen(App& app) {
  std::vector<Field> f = {
      toggle_field("phone", "Phone page", app.config.phone_page, "Ask portals for the page they show to phones"),
      choice_field("zoom", "Page size", {"50%", "65%", "75%", "90%", "100%"}, app.config.zoom <= 55 ? 0 : app.config.zoom <= 70 ? 1 : app.config.zoom <= 80 ? 2 : app.config.zoom <= 95 ? 3 : 4,
                   "Text size in the full browser")};
  for (size_t i = 0; i < app.config.logins.size(); ++i) {
    f.push_back(button_field("forget" + std::to_string(i), "Forget the sign-in for " + app.config.logins[i].network));
  }
  if (!app.config.pins.empty()) f.push_back(button_field("pins", "Forget " + std::to_string(app.config.pins.size()) + " trusted certificates"));
  f.push_back(button_field("demo", app.demo ? "Leave the demo" : "Try the demo portal"));
  f.push_back(button_field("save", "Save"));
  f.push_back(note_field("PortalPass " PORTALPASS_VERSION ", for sign-ins with your own account"));
  return std::make_unique<FormScreen>(app, "Settings", std::move(f), [&app](FormScreen& fs, const std::string& b) {
    static const int kZoom[] = {50, 65, 75, 90, 100};
    if (b.rfind("forget", 0) == 0) {
      const auto i = static_cast<size_t>(std::atoi(b.c_str() + 6));
      if (i < app.config.logins.size()) app.config.logins.erase(app.config.logins.begin() + static_cast<long>(i));
      app.typed.clear();
      app.save();
      app.info("Forgotten");
      app.nav->pop();
      return;
    }
    if (b == "pins") {
      app.config.pins.clear();
    } else if (b != "demo") {
      app.config.phone_page = fs.on("phone");
      app.config.zoom = kZoom[fs.choice("zoom")];
    }
    if (b != "demo") app.save();
    // The engine starts fresh with the new settings.
    app.use_demo(b == "demo" ? !app.demo : app.demo);
    app.nav->reset(make_main_screen(app));
  });
}

}  // namespace portalpass::ui
