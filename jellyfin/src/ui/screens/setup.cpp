// Server address, sign-in choice, password form and Quick Connect.
#include <memory>

#include "core/log.h"
#include "net/url.h"
#include "ui/app.h"

namespace finch::ui {
namespace {

// ---------- Server address ----------

class ServerScreen : public Screen {
 public:
  explicit ServerScreen(App& app) : Screen(app), header_(root_, app.fonts, "Finch  ·  Jellyfin server") {
    header_.set_hint("Enter: connect");
    field_ = std::make_unique<TextField>(root_, app.fonts, 8, 24, 304, "Server address (e.g. 192.168.1.5)");
    field_->set_text(app.config.server_url);
    field_->set_focused(true);
    status_ = make_label(root_, app.fonts.small, color::kDim, "Looking for servers on your network...");
    lv_obj_set_pos(status_, 8, 66);
    list_ = std::make_unique<ListView>(root_, app.fonts, 4, 82, 312, 86);
    list_->set_focused(false);
    discover();
  }

  bool wants_text() const override { return in_field_; }

  bool on_key(const KeyEvent& k) override {
    if (busy_) return k.key == Key::Esc ? (cancel(), true) : true;
    if (in_field_) {
      if (k.key == Key::Enter) {
        connect(field_->text());
        return true;
      }
      if (k.key == Key::Down && list_->size() > 0) {
        focus_list(true);
        return true;
      }
      if (k.key == Key::Tab) {
        discover();
        return true;
      }
      return field_->handle_key(k);
    }
    if (k.key == Key::Up && list_->selected() == 0) {
      focus_list(false);
      return true;
    }
    if (k.key == Key::Enter && list_->size() > 0) {
      connect(found_[static_cast<size_t>(list_->selected())].second);
      return true;
    }
    if (k.key == Key::Esc || k.key == Key::Tab) {
      focus_list(false);
      return true;
    }
    return list_->handle_key(k);
  }

 private:
  void focus_list(bool on) {
    in_field_ = !on;
    field_->set_focused(!on);
    list_->set_focused(on);
  }

  void cancel() {
    ++attempt_;  // the running attempt's result is ignored
    busy_ = false;
    lv_label_set_text(status_, "Cancelled.");
  }

  void discover() {
    lv_label_set_text(status_, "Looking for servers on your network...");
    if (app_.demo) {
      found_ = {{"Demo server", "http://demo.local:8096"}};
      show_found();
      return;
    }
    app_.api->run(
        alive_, [] { return jf::discover_servers(1500); },
        [this](std::vector<std::pair<std::string, std::string>> found) {
          found_ = std::move(found);
          show_found();
        });
  }

  void show_found() {
    std::vector<ListView::Row> rows;
    for (const auto& f : found_) rows.push_back({f.first, f.second, false});
    list_->set_rows(rows);
    lv_label_set_text(status_, found_.empty() ? "No server found automatically. Type its address above."
                                              : "Servers found (Down to pick one):");
  }

  void connect(const std::string& typed) {
    const auto candidates = net::candidate_addresses(typed);
    if (candidates.empty()) {
      app_.toast->show("That does not look like a server address", Toast::Kind::Warning);
      return;
    }
    busy_ = true;
    lv_label_set_text(status_, ("Connecting to " + typed + " ...  (Esc cancels)").c_str());
    const int attempt = ++attempt_;
    auto make = [this](const std::string& u) { return app_.make_client(u); };
    app_.api->run(
        alive_,
        [candidates, make] {
          std::pair<std::string, jf::Result<jf::PublicInfo>> best{"", jf::Result<jf::PublicInfo>::fail(jf::ErrorKind::Network, "no answer")};
          for (const auto& url : candidates) {
            auto c = make(url);
            auto r = c->public_info(3500);
            if (r.ok()) return std::make_pair(url, r);
            best = {url, r};
          }
          return best;
        },
        [this, attempt](std::pair<std::string, jf::Result<jf::PublicInfo>> res) {
          if (attempt != attempt_) return;
          busy_ = false;
          if (!res.second.ok()) {
            lv_label_set_text(status_, "No Jellyfin server answered at that address.");
            app_.toast->show(res.second.error.message, Toast::Kind::Error, 3500);
            return;
          }
          log::info("server %s (%s) at %s", res.second.value.name.c_str(), res.second.value.version.c_str(), res.first.c_str());
          app_.config.server_url = res.first;
          app_.config.server_name = res.second.value.name;
          app_.config.token.clear();
          app_.config.user_id.clear();
          app_.save();
          app_.client = app_.make_client(res.first);
          app_.nav->replace(make_login_screen(app_));
        });
  }

  Header header_;
  std::unique_ptr<TextField> field_;
  std::unique_ptr<ListView> list_;
  lv_obj_t* status_;
  std::vector<std::pair<std::string, std::string>> found_;
  bool in_field_ = true;
  bool busy_ = false;
  int attempt_ = 0;
};

// ---------- Password ----------

class PasswordScreen : public Screen {
 public:
  explicit PasswordScreen(App& app) : Screen(app), header_(root_, app.fonts, "Sign in") {
    header_.set_hint("Tab: next  Enter: sign in");
    user_ = std::make_unique<TextField>(root_, app.fonts, 8, 24, 304, "User name");
    pass_ = std::make_unique<TextField>(root_, app.fonts, 8, 68, 304, "Password", true);
    user_->set_text(app.config.user_name);
    status_ = make_label(root_, app.fonts.small, color::kDim, app.demo ? "Demo: any name, password \"demo\"" : "");
    lv_obj_set_pos(status_, 8, 116);
    focus(app.config.user_name.empty() ? 0 : 1);
  }

  bool wants_text() const override { return true; }

  bool on_key(const KeyEvent& k) override {
    if (busy_) return true;
    switch (k.key) {
      case Key::Esc: app_.nav->pop(); return true;
      case Key::Tab:
      case Key::Down:
      case Key::Up: focus(1 - focus_); return true;
      case Key::Enter:
        if (focus_ == 0) focus(1);
        else submit();
        return true;
      default: return (focus_ == 0 ? user_ : pass_)->handle_key(k);
    }
  }

 private:
  void focus(int f) {
    focus_ = f;
    user_->set_focused(f == 0);
    pass_->set_focused(f == 1);
  }

  void submit() {
    if (user_->text().empty()) {
      focus(0);
      return;
    }
    busy_ = true;
    lv_label_set_text(status_, "Signing in...");
    auto client = app_.client;
    const std::string u = user_->text(), p = pass_->text();
    app_.api->run(
        alive_, [client, u, p] { return client->authenticate(u, p); },
        [this](jf::Result<jf::Session> r) {
          busy_ = false;
          if (!r.ok()) {
            lv_label_set_text(status_, r.error.message.c_str());
            app_.toast->show(r.error.message, Toast::Kind::Error);
            return;
          }
          app_.signed_in(app_.config.server_url, app_.config.server_name, r.value);
        });
  }

  Header header_;
  std::unique_ptr<TextField> user_, pass_;
  lv_obj_t* status_;
  int focus_ = 0;
  bool busy_ = false;
};

// ---------- Quick Connect ----------

class QuickConnectScreen : public Screen {
 public:
  explicit QuickConnectScreen(App& app) : Screen(app), header_(root_, app.fonts, "Quick Connect") {
    header_.set_hint("Esc: back");
    info_ = make_label(root_, app.fonts.small, color::kDim, "Asking the server for a code...");
    lv_obj_set_width(info_, 300);
    lv_label_set_long_mode(info_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(info_, 10, 24);
    code_ = make_label(root_, app.fonts.huge, color::kAccent, "");
    lv_obj_align(code_, LV_ALIGN_CENTER, 0, 12);
    initiate();
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter && secret_.empty() && !busy_) initiate();
    return true;
  }

  void tick(uint32_t now) override {
    if (secret_.empty() || busy_ || done_) return;
    if (now - last_poll_ < 3000) return;
    last_poll_ = now;
    // Codes expire on the server after a few minutes.
    if (now - started_ > 5 * 60 * 1000) {
      secret_.clear();
      lv_label_set_text(code_, "");
      lv_label_set_text(info_, "The code expired. Press Enter for a new one.");
      return;
    }
    busy_ = true;
    auto client = app_.client;
    const std::string secret = secret_;
    app_.api->run(
        alive_,
        [client, secret]() -> jf::Result<jf::Session> {
          auto st = client->quick_connect_check(secret);
          if (!st.ok()) return jf::Result<jf::Session>::fail(st.error.kind, st.error.message, st.error.status);
          if (!st.value.authenticated) return jf::Result<jf::Session>::fail(jf::ErrorKind::None, "", 0);
          return client->quick_connect_authenticate(secret);
        },
        [this](jf::Result<jf::Session> r) {
          busy_ = false;
          if (r.ok() && !r.value.token.empty()) {
            done_ = true;
            app_.signed_in(app_.config.server_url, app_.config.server_name, r.value);
            return;
          }
          if (r.error.kind == jf::ErrorKind::NotFound || r.error.kind == jf::ErrorKind::Unauthorized) {
            secret_.clear();
            lv_label_set_text(code_, "");
            lv_label_set_text(info_, "The code is no longer valid. Press Enter for a new one.");
          }
          // Network errors: keep polling, the Wi-Fi may come back.
        });
  }

 private:
  void initiate() {
    busy_ = true;
    lv_label_set_text(info_, "Asking the server for a code...");
    auto client = app_.client;
    app_.api->run(
        alive_, [client] { return client->quick_connect_initiate(); },
        [this](jf::Result<jf::QuickConnectState> r) {
          busy_ = false;
          if (!r.ok()) {
            lv_label_set_text(info_, (r.error.message + ". Press Esc and sign in with a password.").c_str());
            return;
          }
          secret_ = r.value.secret;
          started_ = app_.now;
          last_poll_ = app_.now;
          std::string spaced;
          for (size_t i = 0; i < r.value.code.size(); ++i) {
            if (i == 3) spaced += ' ';
            spaced += r.value.code[i];
          }
          lv_label_set_text(code_, spaced.c_str());
          lv_label_set_text(info_, "On a signed-in Jellyfin app, open your profile, then Quick Connect, and enter this code:");
        });
  }

  Header header_;
  lv_obj_t* info_;
  lv_obj_t* code_;
  std::string secret_;
  uint32_t started_ = 0;
  uint32_t last_poll_ = 0;
  bool busy_ = false;
  bool done_ = false;
};

// ---------- Sign-in choice ----------

class LoginScreen : public Screen {
 public:
  explicit LoginScreen(App& app) : Screen(app), header_(root_, app.fonts, "Sign in") {
    const std::string server = app.config.server_name.empty() ? app.config.server_url : app.config.server_name;
    header_.set_title("Sign in  ·  " + server);
    list_ = std::make_unique<ListView>(root_, app.fonts, 4, 24, 312, 142);
    list_->set_rows({{"Quick Connect", "code", false}, {"User name and password", "", false}, {"Change server", "", true}});
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Enter) {
      switch (list_->selected()) {
        case 0: app_.nav->push(std::make_unique<QuickConnectScreen>(app_)); break;
        case 1: app_.nav->push(std::make_unique<PasswordScreen>(app_)); break;
        default: app_.nav->reset(make_server_screen(app_)); break;
      }
      return true;
    }
    return list_->handle_key(k);
  }

 private:
  Header header_;
  std::unique_ptr<ListView> list_;
};

}  // namespace

std::unique_ptr<Screen> make_server_screen(App& app) { return std::make_unique<ServerScreen>(app); }
std::unique_ptr<Screen> make_login_screen(App& app) { return std::make_unique<LoginScreen>(app); }

}  // namespace finch::ui
