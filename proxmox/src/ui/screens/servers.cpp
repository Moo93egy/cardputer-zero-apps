// Servers list, adding a server, signing in (certificate, password, second factor), settings.
#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdlib>

#include "core/log.h"
#include "pve/format.h"
#include "ui/app.h"
#include "ui/form.h"

namespace proxzero::ui {
namespace {

Field with_submit(Field f, const std::string& button) {
  f.submit = button;
  return f;
}

const std::vector<std::string> kRealms = {"pam", "pve", "other"};

class ServersScreen : public Screen {
 public:
  explicit ServersScreen(App& app)
      : Screen(app), header_(root_, app.fonts, "ProxZero"), list_(root_, app.fonts, 4, 22, 312, 128, 21) {
    header_.set_hint("A add  E edit  D delete  S settings");
    footer_ = make_label(root_, app.fonts.small, color::kDim, "Enter: connect   Esc: quit");
    lv_obj_set_pos(footer_, 6, 153);
    list_.set_empty_text("No servers yet.\nA: add your Proxmox VE server\nT: try a demo cluster (no server needed)");
  }

  void on_show() override { fill(); }

  void fill() {
    std::vector<ListView::Row> rows;
    for (const auto& s : app_.config.servers) {
      ListView::Row r;
      r.text = s.display_name();
      r.right = s.user_id() + (s.auth == store::Server::Auth::Token ? " (token)" : "");
      r.dot = s.id == app_.config.last_server ? color::kGood : color::kStopped;
      rows.push_back(r);
    }
    list_.set_rows(std::move(rows), true);
  }

  bool on_key(const KeyEvent& k) override {
    auto& servers = app_.config.servers;
    const int sel = list_.selected();
    const bool have = sel >= 0 && sel < static_cast<int>(servers.size());
    if (k.key == Key::Enter && have) {
      app_.connect(servers[static_cast<size_t>(sel)]);
      return true;
    }
    if (k.key == Key::Esc) {
      // A scripted stress run (random keys) must not quit here.
      if (++esc_ >= 2 && !std::getenv("PROXZERO_SCRIPT")) std::raise(SIGTERM);
      else app_.info("Press Esc again to quit");
      return true;
    }
    esc_ = 0;
    if (k.key == Key::Char) {
      const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch)));
      if (c == 'a' || c == 'n') {
        app_.nav->push(make_server_form(app_, nullptr));
        return true;
      }
      if (c == 'e' && have) {
        app_.nav->push(make_server_form(app_, &servers[static_cast<size_t>(sel)]));
        return true;
      }
      if (c == 'd' && have) {
        const std::string id = servers[static_cast<size_t>(sel)].id;
        app_.confirm("Remove " + servers[static_cast<size_t>(sel)].display_name() + "?",
                     "Its saved sign-in and trusted certificate are forgotten. Nothing changes on the server.", [this, id] {
                       auto& v = app_.config.servers;
                       v.erase(std::remove_if(v.begin(), v.end(), [&](const store::Server& s) { return s.id == id; }), v.end());
                       if (app_.config.last_server == id) app_.config.last_server.clear();
                       app_.save();
                       fill();
                     });
        return true;
      }
      if (c == 's') {
        app_.nav->push(make_settings_screen(app_));
        return true;
      }
      if (c == 't') {
        // A pretend cluster answered inside the app, to look around without a server.
        store::Server* demo = nullptr;
        for (auto& s : servers) if (s.host == "demo.pve" && s.auth == store::Server::Auth::Token) demo = &s;
        if (!demo) {
          store::Server s;
          s.id = "demo";
          s.name = "Demo cluster";
          s.host = "demo.pve";
          s.auth = store::Server::Auth::Token;
          s.token_id = "root@pam!proxzero";
          s.token_secret = "00000000-demo-demo-demo-000000000000";
          servers.push_back(s);
          app_.save();
          demo = &servers.back();
        }
        app_.connect(*demo);
        return true;
      }
    }
    return list_.handle_key(k);
  }

 private:
  Header header_;
  ListView list_;
  lv_obj_t* footer_;
  int esc_ = 0;
};

// ---------- connect flow ----------

// Shows progress while signing in; pushes the certificate, password and code questions as needed.
class ConnectScreen : public Screen {
 public:
  ConnectScreen(App& app, store::Server server) : Screen(app), header_(root_, app.fonts, server.display_name()), server_(std::move(server)) {
    header_.set_hint("Esc: cancel");
    title_ = make_label(root_, app.fonts.title, color::kText, "Connecting...");
    lv_obj_set_pos(title_, 12, 40);
    detail_ = make_label(root_, app.fonts.small, color::kDim, server_.base_url());
    lv_obj_set_width(detail_, 296);
    lv_label_set_long_mode(detail_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(detail_, 12, 68);
    client_ = std::make_shared<pve::Client>(*app.http, server_);
  }

  void on_show() override {
    if (!started_) {
      started_ = true;
      start();
    }
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter && failed_) {
      failed_ = false;
      start();
      return true;
    }
    return true;
  }

  void status(const std::string& title, const std::string& detail, bool error = false) {
    lv_label_set_text(title_, title.c_str());
    lv_label_set_text(detail_, detail.c_str());
    lv_obj_set_style_text_color(title_, lv_color_hex(error ? color::kBad : color::kText), 0);
  }

  void fail(const pve::Error& e) {
    failed_ = true;
    status(e.kind == pve::ErrorKind::Network ? "Cannot reach the server" : "Could not sign in",
           e.message + "\n\nEnter: try again   Esc: back", true);
  }

  void start() {
    status("Connecting...", server_.base_url());
    auto c = client_;
    if (c->has_session()) {
      // API token or a saved ticket: just check it.
      app_.api->run(alive_, [c] { return c->check(); }, [this](pve::Result<std::string> r) {
        if (r.ok()) return done(r.value);
        if (r.error.kind == pve::ErrorKind::Untrusted) return ask_certificate(r.error.pin_changed);
        if (r.error.kind == pve::ErrorKind::Auth && server_.auth == store::Server::Auth::Password) {
          client_->forget_session();
          return sign_in();
        }
        fail(r.error);
      });
      return;
    }
    if (server_.auth == store::Server::Auth::Token) {
      fail(pve::Error{pve::ErrorKind::Auth, "Enter the API token id and secret (E on the server list)", 0, false});
      return;
    }
    sign_in();
  }

  void sign_in() {
    if (server_.remember_password && !server_.password.empty()) {
      login(server_.password);
      return;
    }
    ask_password("");
  }

  void ask_password(const std::string& error) {
    std::vector<Field> f = {note_field(server_.user_id() + " on " + server_.display_name()),
                            with_submit(password_field("password", "Password"), "ok"),
                            toggle_field("remember", "Remember", server_.remember_password, "Keep the password on this device"),
                            button_field("ok", "Sign in")};
    auto form = std::make_unique<FormScreen>(app_, "Sign in", std::move(f), [this](FormScreen& fs, const std::string&) {
      const std::string pw = fs.value("password");
      if (pw.empty()) {
        fs.set_status("Enter the password", true);
        return;
      }
      server_.remember_password = fs.on("remember");
      if (store::Server* s = app_.config.find(server_.id)) {
        s->remember_password = server_.remember_password;
        s->password = server_.remember_password ? pw : "";
        app_.save();
      }
      app_.nav->pop();
      login(pw);
    });
    form->on_back = [this] {
      app_.nav->pop();
      app_.nav->pop();
    };
    form->focus("password");
    if (!error.empty()) form->set_status(error, true);
    app_.nav->push(std::move(form));
  }

  void login(const std::string& password) {
    status("Signing in...", server_.user_id());
    auto c = client_;
    app_.api->run(alive_, [c, password] { return c->login(password); }, [this, password](pve::Result<pve::LoginStep> r) {
      if (!r.ok()) {
        if (r.error.kind == pve::ErrorKind::Untrusted) {
          pending_password_ = password;
          return ask_certificate(r.error.pin_changed);
        }
        if (r.error.kind == pve::ErrorKind::Auth) return ask_password(r.error.message);
        return fail(r.error);
      }
      if (r.value.need_tfa) return ask_code(r.value.tfa_types, "");
      app_.client = client_;
      app_.signed_in();
    });
  }

  void ask_code(const std::vector<std::string>& types, const std::string& error) {
    types_.clear();
    std::vector<std::string> names;
    for (const auto& t : types) {
      if (t == "totp") types_.push_back(t), names.push_back("Authenticator app (TOTP)");
      else if (t == "recovery") types_.push_back(t), names.push_back("Recovery key");
      else if (t == "yubico") types_.push_back(t), names.push_back("Yubico OTP");
    }
    if (types_.empty()) {
      fail(pve::Error{pve::ErrorKind::Auth,
                      "This account only has a security key (WebAuthn/U2F) as second factor; add TOTP or recovery keys, "
                      "or use an API token.", 0, false});
      return;
    }
    std::vector<Field> f = {note_field("Second factor for " + server_.user_id()),
                            choice_field("type", "Method", names, 0),
                            with_submit(text_field("code", "Code", "", "The code from your authenticator app"), "ok"),
                            button_field("ok", "Verify")};
    auto form = std::make_unique<FormScreen>(app_, "Two-factor sign in", std::move(f), [this, types](FormScreen& fs, const std::string&) {
      std::string code = fs.value("code");
      code.erase(std::remove(code.begin(), code.end(), ' '), code.end());
      if (code.empty()) {
        fs.set_status("Enter the code", true);
        return;
      }
      const std::string type = types_[static_cast<size_t>(fs.choice("type"))];
      app_.nav->pop();
      status("Checking the code...", "");
      auto c = client_;
      app_.api->run(alive_, [c, type, code] { return c->submit_tfa(type, code); }, [this, types](pve::Result<pve::LoginStep> r) {
        if (!r.ok()) {
          if (r.error.kind == pve::ErrorKind::Auth) return ask_code(types, r.error.message);
          return fail(r.error);
        }
        app_.client = client_;
        app_.signed_in();
      });
    });
    form->on_back = [this] {
      app_.nav->pop();
      app_.nav->pop();
    };
    form->focus("code");
    if (!error.empty()) form->set_status(error, true);
    app_.nav->push(std::move(form));
  }

  void ask_certificate(bool changed) {
    status("Checking the certificate...", "");
    auto c = client_;
    app_.api->run(alive_, [c] { return c->fetch_certificate(); }, [this, changed](pve::Result<net::CertInfo> r) {
      if (!r.ok()) return fail(r.error);
      const net::CertInfo cert = r.value;
      // 11 bytes ("AB:" x 11) per line so it fits the dialog.
      std::string detail = "SHA-256 fingerprint:";
      for (size_t i = 0; i < cert.fingerprint.size(); i += 33) detail += "\n" + cert.fingerprint.substr(i, 32);
      detail += "\n" + cert.subject + (cert.issuer == cert.subject ? " (self-signed)" : ", by " + cert.issuer) +
                ", until " + cert.not_after;
      const std::string q = changed ? "The certificate CHANGED. Trust the new one?"
                                    : "Trust this server's certificate?";
      if (changed) detail = "Only if you renewed it yourself!\n" + detail;
      app_.nav->push(make_confirm_screen(
          app_, q, detail,
          [this, cert] {
            client_->trust(cert);
            server_.pin = cert.pin;
            server_.fingerprint = cert.fingerprint;
            if (store::Server* s = app_.config.find(server_.id)) {
              s->pin = cert.pin;
              s->fingerprint = cert.fingerprint;
              app_.save();
            }
            log::info("trusted certificate %s", cert.fingerprint.c_str());
            if (!pending_password_.empty()) {
              const std::string pw = pending_password_;
              pending_password_.clear();
              login(pw);
            } else {
              start();
            }
          },
          changed));
      status("Certificate not trusted", "Compare the fingerprint with the one in the Proxmox web UI (node > System > Certificates).\n\nEnter: try again   Esc: back", true);
      failed_ = true;
    });
  }

  void done(const std::string& version) {
    log::info("connected to %s (PVE %s)", server_.base_url().c_str(), version.c_str());
    app_.client = client_;
    app_.signed_in();
  }

 private:
  Header header_;
  store::Server server_;
  std::shared_ptr<pve::Client> client_;
  lv_obj_t* title_;
  lv_obj_t* detail_;
  bool started_ = false;
  bool failed_ = false;
  std::string pending_password_;
  std::vector<std::string> types_;
};

}  // namespace

std::unique_ptr<Screen> make_servers_screen(App& app) { return std::make_unique<ServersScreen>(app); }

std::unique_ptr<Screen> make_connect_screen(App& app, const store::Server& server) {
  return std::make_unique<ConnectScreen>(app, server);
}

std::unique_ptr<Screen> make_server_form(App& app, const store::Server* existing) {
  store::Server s = existing ? *existing : store::Server();
  const bool token = s.auth == store::Server::Auth::Token;
  int realm = 2;
  for (size_t i = 0; i < 2; ++i) if (kRealms[i] == s.realm) realm = static_cast<int>(i);
  std::vector<Field> f;
  f.push_back(text_field("name", "Name", s.name, "Any name, e.g. Homelab"));
  f.push_back(text_field("host", "Address", s.host, "IP or host name; port 8006 is added"));
  f.push_back(choice_field("auth", "Sign in with", {"User + password", "API token"}, token ? 1 : 0));
  auto form_ptr = std::make_shared<FormScreen*>(nullptr);
  auto is_pw = [form_ptr] { return *form_ptr && (*form_ptr)->choice("auth") == 0; };
  auto is_token = [form_ptr] { return *form_ptr && (*form_ptr)->choice("auth") == 1; };
  Field user = text_field("user", "User", s.username.empty() ? "root" : s.username, "root, or a user name");
  user.visible = is_pw;
  f.push_back(user);
  Field rlm = choice_field("realm", "Realm", {"Linux PAM (pam)", "Proxmox VE (pve)", "Other..."}, realm);
  rlm.visible = is_pw;
  f.push_back(rlm);
  Field other = text_field("realm_other", "Realm id", realm == 2 ? s.realm : "", "The realm id, e.g. ad or ldap");
  other.visible = [form_ptr] { return *form_ptr && (*form_ptr)->choice("auth") == 0 && (*form_ptr)->choice("realm") == 2; };
  f.push_back(other);
  Field pw = password_field("password", "Password", "Optional: empty asks each time");
  pw.value = s.remember_password ? s.password : "";
  pw.visible = is_pw;
  f.push_back(pw);
  Field tid = text_field("token_id", "Token ID", s.token_id, "user@realm!tokenname");
  tid.visible = is_token;
  f.push_back(tid);
  Field tsec = password_field("token_secret", "Secret", "The token's UUID secret");
  tsec.value = s.token_secret;
  tsec.visible = is_token;
  f.push_back(tsec);
  f.push_back(button_field("save", existing ? "Save and connect" : "Add and connect"));

  const std::string id = existing ? existing->id : "";
  auto form = std::make_unique<FormScreen>(app, existing ? "Edit server" : "Add a Proxmox VE server", std::move(f),
                                           [&app, id](FormScreen& fs, const std::string&) {
    store::Server n;
    if (const store::Server* old = app.config.find(id)) n = *old;
    n.name = fs.value("name");
    n.host = fs.value("host");
    if (n.base_url().empty()) {
      fs.focus("host");
      fs.set_status("Enter the address of the server", true);
      return;
    }
    const store::Server::Auth auth = fs.choice("auth") == 1 ? store::Server::Auth::Token : store::Server::Auth::Password;
    if (auth != n.auth || n.host != fs.value("host")) n.ticket.clear();
    n.auth = auth;
    if (n.auth == store::Server::Auth::Password) {
      std::string u = fs.value("user");
      if (u.empty()) u = "root";
      std::string realm = fs.choice("realm") == 2 ? fs.value("realm_other") : kRealms[static_cast<size_t>(fs.choice("realm"))];
      const auto at = u.find('@');
      if (at != std::string::npos) {  // "user@realm" typed in the user field wins
        realm = u.substr(at + 1);
        u = u.substr(0, at);
      }
      if (realm.empty()) realm = "pam";
      if (u != n.username || realm != n.realm) n.ticket.clear();
      n.username = u;
      n.realm = realm;
      n.password = fs.value("password");
      n.remember_password = !n.password.empty();
    } else {
      n.token_id = fs.value("token_id");
      n.token_secret = fs.value("token_secret");
      if (n.token_id.find('!') == std::string::npos || n.token_secret.empty()) {
        fs.focus("token_id");
        fs.set_status("Token ID looks like root@pam!mytoken, plus its secret", true);
        return;
      }
    }
    if (n.id.empty()) {
      n.id = store::new_id();
      app.config.servers.push_back(n);
    } else if (store::Server* old = app.config.find(n.id)) {
      if (old->base_url() != n.base_url()) n.pin.clear(), n.fingerprint.clear();
      *old = n;
    }
    app.save();
    app.nav->pop();
    app.connect(n);
  });
  *form_ptr = form.get();
  form->redraw();
  return form;
}

std::unique_ptr<Screen> make_settings_screen(App& app) {
  const std::vector<int> refresh = {2, 3, 5, 10, 30};
  int ri = 2;
  for (size_t i = 0; i < refresh.size(); ++i) if (refresh[i] == app.config.refresh_s) ri = static_cast<int>(i);
  std::vector<Field> f = {
      choice_field("refresh", "Refresh every", {"2 s", "3 s", "5 s", "10 s", "30 s"}, ri, "How often lists and status update"),
      toggle_field("confirm", "Ask first", app.config.confirm_actions, "Ask before stop, reboot, rollback, delete..."),
      toggle_field("clock", "24-hour clock", app.config.clock_24h),
      toggle_field("templates", "Templates", app.config.show_templates, "List VM templates with the guests"),
      note_field("ProxZero " PROXZERO_VERSION " - unofficial Proxmox VE client"),
      note_field("Not affiliated with Proxmox Server Solutions GmbH"),
      button_field("save", "Save")};
  return std::make_unique<FormScreen>(app, "Settings", std::move(f), [&app, refresh](FormScreen& fs, const std::string&) {
    app.config.refresh_s = refresh[static_cast<size_t>(fs.choice("refresh"))];
    app.config.confirm_actions = fs.on("confirm");
    app.config.clock_24h = fs.on("clock");
    app.config.show_templates = fs.on("templates");
    app.save();
    app.info("Settings saved");
    app.nav->pop();
  });
}

}  // namespace proxzero::ui
