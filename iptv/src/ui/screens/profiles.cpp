// Profiles: the list of providers (Xtream Codes accounts and M3U playlists), adding and editing
// one, and the account page.
#include <csignal>
#include <cstdlib>
#include <memory>

#include "core/log.h"
#include "net/url.h"
#include "platform/platform.h"
#include "ui/app.h"

namespace smartzeros::ui {
namespace {

std::string type_name(const store::Profile& p) { return p.type == store::Profile::Type::Xtream ? "Xtream Codes" : "M3U playlist"; }

std::string host_of(const std::string& url) {
  std::string h = url;
  const size_t s = h.find("://");
  if (s != std::string::npos) h = h.substr(s + 3);
  const size_t slash = h.find_first_of("/?");
  if (slash != std::string::npos) h = h.substr(0, slash);
  return h;
}

// A pasted "http://host:port/get.php?username=u&password=p&type=m3u_plus" is an Xtream account:
// read it as one, which gives films and shows with posters and the guide.
bool xtream_from_m3u_url(const std::string& url, store::Profile& p) {
  const size_t g = url.find("/get.php?");
  if (g == std::string::npos) return false;
  auto param = [&url](const std::string& key) {
    size_t p = url.find(key + "=");
    while (p != std::string::npos && p > 0 && url[p - 1] != '?' && url[p - 1] != '&') p = url.find(key + "=", p + 1);
    if (p == std::string::npos) return std::string();
    p += key.size() + 1;
    const size_t end = url.find('&', p);
    std::string v = url.substr(p, end == std::string::npos ? std::string::npos : end - p), out;
    for (size_t i = 0; i < v.size(); ++i) {
      if (v[i] == '%' && i + 2 < v.size()) {
        out += static_cast<char>(std::strtol(v.substr(i + 1, 2).c_str(), nullptr, 16));
        i += 2;
      } else {
        out += v[i] == '+' ? ' ' : v[i];
      }
    }
    return out;
  };
  const std::string u = param("username"), pw = param("password");
  if (u.empty() || pw.empty()) return false;
  p.type = store::Profile::Type::Xtream;
  p.server = url.substr(0, g);
  p.username = u;
  p.password = pw;
  return true;
}

// ---------- Profile list ----------

class ProfilesScreen : public Screen {
 public:
  explicit ProfilesScreen(App& app) : Screen(app) {
    // A wide banner on the left: the app's name over the gradient, then the list on the right.
    lv_obj_t* side = lv_obj_create(root_);
    lv_obj_remove_style_all(side);
    lv_obj_set_size(side, 104, platform::kScreenH);
    lv_obj_set_pos(side, 0, 0);
    style_gradient(side);
    lv_obj_remove_flag(side, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* badge = make_badge(side, app.fonts, 34);
    lv_obj_set_style_bg_color(badge, lv_color_hex(0x0E1116), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(badge, 0), lv_color_hex(color::kAccent), 0);
    lv_obj_align(badge, LV_ALIGN_TOP_MID, 0, 22);
    lv_obj_t* sub = make_label(side, app.fonts.title, 0x1A1208, "IPTV");
    lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 62);
    lv_obj_t* name = make_label(side, app.fonts.bold, 0x2A1A08, "SmartZeros");
    lv_obj_align(name, LV_ALIGN_TOP_MID, 0, 86);
    lv_obj_t* ver = make_label(side, app.fonts.small, 0x3A2408, "v" SMARTZEROS_VERSION);
    lv_obj_align(ver, LV_ALIGN_BOTTOM_MID, 0, -6);

    title_ = make_label(root_, app.fonts.bold, color::kText, "Who's watching?");
    lv_obj_set_pos(title_, 112, 4);
    hint_ = make_label(root_, app.fonts.small, color::kDim, "Enter open \xC2\xB7 e edit \xC2\xB7 d delete");
    lv_obj_set_pos(hint_, 112, 152);
    list_ = std::make_unique<ListView>(root_, app.fonts, 108, 24, 210, 124);
    list_->set_empty_text("No profiles yet");
    status_ = make_label(root_, app.fonts.normal, color::kAccent, "");
    lv_obj_set_width(status_, 200);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(status_, 112, 70);
    lv_obj_add_flag(status_, LV_OBJ_FLAG_HIDDEN);
  }

  void on_show() override {
    rebuild();
    if (first_show_) {
      first_show_ = false;
      // Straight into the last profile, as the TV apps do.
      for (int i = 0; i < static_cast<int>(app_.config.profiles.size()); ++i) {
        if (app_.config.profiles[static_cast<size_t>(i)].id == app_.config.active_profile) {
          list_->select(i);
          connect(i);
          return;
        }
      }
      if (app_.config.profiles.empty()) app_.nav->push(make_profile_edit_screen(app_, nullptr));
    }
  }

  bool on_key(const KeyEvent& k) override {
    if (connecting_) {
      if (k.key == Key::Esc) {
        ++generation_;  // the answer, when it comes, is ignored
        set_connecting(false, "");
      }
      return true;
    }
    const int n = static_cast<int>(app_.config.profiles.size());
    const int i = list_->selected();
    if (k.key == Key::Esc) {
      if (std::getenv("SMARTZEROS_NO_QUIT")) return true;
      if (app_.now - esc_at_ < 2000) std::raise(SIGTERM);
      esc_at_ = app_.now;
      app_.toast->show("Press Esc again to quit", Toast::Kind::Info, 1800);
      return true;
    }
    if (k.key == Key::Enter) {
      if (i >= n) app_.nav->push(make_profile_edit_screen(app_, nullptr));
      else connect(i);
      return true;
    }
    if (k.key == Key::Char && i < n) {
      if (k.ch == 'e') {
        app_.nav->push(make_profile_edit_screen(app_, &app_.config.profiles[static_cast<size_t>(i)]));
        return true;
      }
      if (k.ch == 'd') {
        if (delete_armed_ == i && app_.now - delete_at_ < 3000) {
          const std::string name = app_.config.profiles[static_cast<size_t>(i)].name;
          app_.config.profiles.erase(app_.config.profiles.begin() + i);
          app_.save();
          app_.toast->show("Deleted " + name, Toast::Kind::Info);
          delete_armed_ = -1;
          rebuild();
        } else {
          delete_armed_ = i;
          delete_at_ = app_.now;
          app_.toast->show("Press d again to delete this profile", Toast::Kind::Warning, 2500);
        }
        return true;
      }
    }
    if (k.key == Key::Char && (k.ch == 'a' || k.ch == 'n')) {
      app_.nav->push(make_profile_edit_screen(app_, nullptr));
      return true;
    }
    return list_->handle_key(k);
  }

 private:
  void rebuild() {
    std::vector<ListView::Row> rows;
    for (const auto& p : app_.config.profiles) {
      rows.push_back({p.name.empty() ? host_of(p.server) : p.name,
                      p.type == store::Profile::Type::Xtream ? "Xtream" : "M3U", false});
    }
    rows.push_back({"+ Add a profile", "", true});
    list_->set_rows(std::move(rows), true);
  }

  void set_connecting(bool on, const std::string& text) {
    connecting_ = on;
    if (on) {
      lv_label_set_text(status_, text.c_str());
      lv_obj_remove_flag(status_, LV_OBJ_FLAG_HIDDEN);
      list_->set_visible(false);
      lv_label_set_text(hint_, "Esc: cancel");
    } else {
      lv_obj_add_flag(status_, LV_OBJ_FLAG_HIDDEN);
      list_->set_visible(true);
      lv_label_set_text(hint_, "Enter open \xC2\xB7 e edit \xC2\xB7 d delete");
    }
  }

  void connect(int i) {
    const store::Profile p = app_.config.profiles[static_cast<size_t>(i)];
    const bool m3u = p.type == store::Profile::Type::M3u;
    set_connecting(true, "Connecting to " + (p.name.empty() ? host_of(p.server) : p.name) + "..." +
                             (m3u ? "\n\nBig playlists take a while to load." : ""));
    auto src = std::make_shared<iptv::Source>(*app_.http, p);
    const int gen = ++generation_;
    app_.api->run(
        alive_, [src] { return src->login(); },
        [this, p, src, gen](iptv::Result<iptv::Account> r) {
          if (gen != generation_) return;
          set_connecting(false, "");
          if (!r.ok()) {
            if (r.error.kind == iptv::ErrorKind::Expired) {
              app_.toast->show(r.error.message + ". Check with your provider.", Toast::Kind::Error, 5000);
            } else {
              app_.error(r.error);
            }
            return;
          }
          app_.use_profile(p, r.value, src);
        });
  }

  std::unique_ptr<ListView> list_;
  lv_obj_t* title_;
  lv_obj_t* hint_;
  lv_obj_t* status_;
  bool first_show_ = true;
  bool connecting_ = false;
  int generation_ = 0;
  int delete_armed_ = -1;
  uint32_t delete_at_ = 0;
  uint32_t esc_at_ = 0;
};

// ---------- Add / edit ----------

class ProfileEditScreen : public Screen {
 public:
  ProfileEditScreen(App& app, const store::Profile* existing) : Screen(app), header_(root_, app.fonts, "") {
    if (existing) {
      profile_ = *existing;
      editing_ = true;
    } else {
      profile_.id = store::new_profile_id();
    }
    header_.set_title(editing_ ? "Edit profile" : "Add a profile");
    header_.set_hint("Tab next \xC2\xB7 Enter save");
    list_ = std::make_unique<ListView>(root_, app.fonts, 2, 20, 316, 96);
    field_ = std::make_unique<TextField>(root_, app.fonts, 6, 120, 308, "");
    load_field();
  }

  bool wants_text() const override { return true; }

  bool on_key(const KeyEvent& k) override {
    if (busy_) {
      if (k.key == Key::Esc) {
        ++generation_;
        busy_ = false;
        header_.set_hint("Tab next \xC2\xB7 Enter save");
      }
      return true;
    }
    const auto fields = visible();
    const Field f = fields[static_cast<size_t>(sel_)];
    switch (k.key) {
      case Key::Esc: app_.nav->pop(); return true;
      case Key::Down:
      case Key::Tab:
        store_field();
        sel_ = (sel_ + 1) % static_cast<int>(fields.size());
        load_field();
        return true;
      case Key::Up:
        store_field();
        sel_ = (sel_ + static_cast<int>(fields.size()) - 1) % static_cast<int>(fields.size());
        load_field();
        return true;
      case Key::Left:
      case Key::Right:
        if (f == Field::Type) {
          toggle_type();
          return true;
        }
        return true;
      case Key::Enter:
        if (f == Field::Type) {
          toggle_type();
          return true;
        }
        store_field();
        save();
        return true;
      default:
        if (f == Field::Type) {
          if (k.key == Key::Char && k.ch == ' ') toggle_type();
          return true;
        }
        if (field_->handle_key(k)) {
          store_field();
          redraw_rows();
        }
        return true;
    }
  }

 private:
  enum class Field { Type, Name, Server, User, Password, M3u, Epg, Agent };

  std::vector<Field> visible() const {
    if (profile_.type == store::Profile::Type::Xtream) {
      return {Field::Type, Field::Name, Field::Server, Field::User, Field::Password, Field::Agent};
    }
    return {Field::Type, Field::Name, Field::M3u, Field::Epg, Field::Agent};
  }

  std::string* slot(Field f) {
    switch (f) {
      case Field::Name: return &profile_.name;
      case Field::Server: return &profile_.server;
      case Field::User: return &profile_.username;
      case Field::Password: return &profile_.password;
      case Field::M3u: return &profile_.m3u_url;
      case Field::Epg: return &profile_.epg_url;
      case Field::Agent: return &profile_.user_agent;
      default: return nullptr;
    }
  }

  static const char* label(Field f) {
    switch (f) {
      case Field::Type: return "Type";
      case Field::Name: return "Profile name";
      case Field::Server: return "Server URL (http://host:port)";
      case Field::User: return "User name";
      case Field::Password: return "Password";
      case Field::M3u: return "Playlist URL (M3U / M3U8)";
      case Field::Epg: return "TV guide URL (XMLTV, optional)";
      case Field::Agent: return "User agent (optional)";
    }
    return "";
  }

  void toggle_type() {
    profile_.type = profile_.type == store::Profile::Type::Xtream ? store::Profile::Type::M3u : store::Profile::Type::Xtream;
    load_field();
  }

  void load_field() {
    const auto fields = visible();
    sel_ = std::clamp(sel_, 0, static_cast<int>(fields.size()) - 1);
    const Field f = fields[static_cast<size_t>(sel_)];
    if (f == Field::Type) {
      field_->set_label("Type (Enter or arrows to change)");
      field_->set_password(false);
      field_->set_text(type_name(profile_));
      field_->set_focused(false);
    } else {
      field_->set_label(label(f));
      field_->set_password(f == Field::Password);
      field_->set_text(*slot(f));
      field_->set_focused(true);
    }
    redraw_rows();
  }

  void store_field() {
    const Field f = visible()[static_cast<size_t>(sel_)];
    if (std::string* s = slot(f)) *s = field_->text();
  }

  void redraw_rows() {
    std::vector<ListView::Row> rows;
    for (Field f : visible()) {
      std::string v;
      if (f == Field::Type) v = type_name(profile_);
      else if (f == Field::Password) v = std::string(std::min<size_t>(profile_.password.size(), 12), '*');
      else v = *slot(f);
      if (v.size() > 30) v = "..." + v.substr(v.size() - 27);
      std::string name = label(f);
      const size_t paren = name.find(" (");
      if (paren != std::string::npos) name = name.substr(0, paren);
      rows.push_back({name, v.empty() ? "-" : v, false});
    }
    list_->set_rows(std::move(rows), true);
    list_->select(sel_);
  }

  void save() {
    // Tidy what was typed.
    for (std::string* s : {&profile_.server, &profile_.m3u_url, &profile_.epg_url, &profile_.username, &profile_.name}) {
      while (!s->empty() && s->back() == ' ') s->pop_back();
      while (!s->empty() && s->front() == ' ') s->erase(0, 1);
    }
    if (profile_.type == store::Profile::Type::M3u && xtream_from_m3u_url(profile_.m3u_url, profile_)) {
      app_.toast->show("That is an Xtream Codes link: using it as one (films, shows, guide).", Toast::Kind::Info, 3500);
    }
    if (profile_.type == store::Profile::Type::Xtream) {
      if (profile_.server.empty() || profile_.username.empty() || profile_.password.empty()) {
        app_.toast->show("Fill in the server, user name and password", Toast::Kind::Warning);
        return;
      }
      if (profile_.server.find("://") == std::string::npos) profile_.server = "http://" + profile_.server;
    } else if (profile_.m3u_url.empty()) {
      app_.toast->show("Fill in the playlist URL", Toast::Kind::Warning);
      return;
    }
    if (profile_.name.empty()) {
      profile_.name = host_of(profile_.type == store::Profile::Type::Xtream ? profile_.server : profile_.m3u_url);
    }
    load_field();
    // Check it works before keeping it.
    busy_ = true;
    header_.set_hint(profile_.type == store::Profile::Type::Xtream ? "Checking the account... (Esc)" : "Loading the playlist... (Esc)");
    auto src = std::make_shared<iptv::Source>(*app_.http, profile_);
    const int gen = ++generation_;
    app_.api->run(
        alive_, [src] { return src->login(); },
        [this, src, gen](iptv::Result<iptv::Account> r) {
          if (gen != generation_) return;
          busy_ = false;
          header_.set_hint("Tab next \xC2\xB7 Enter save");
          if (!r.ok() && r.error.kind != iptv::ErrorKind::Expired) {
            app_.error(r.error);
            return;
          }
          bool found = false;
          for (auto& p : app_.config.profiles) {
            if (p.id == profile_.id) {
              p = profile_;
              found = true;
            }
          }
          if (!found) app_.config.profiles.push_back(profile_);
          app_.save();
          if (!r.ok()) {
            app_.toast->show("Saved, but the account is " + iptv::lower(r.value.status), Toast::Kind::Warning, 4000);
            app_.nav->pop();
            return;
          }
          app_.use_profile(profile_, r.value, src);
        });
  }

  Header header_;
  std::unique_ptr<ListView> list_;
  std::unique_ptr<TextField> field_;
  store::Profile profile_;
  bool editing_ = false;
  bool busy_ = false;
  int sel_ = 0;
  int generation_ = 0;
};

// ---------- Account ----------

class AccountScreen : public Screen {
 public:
  explicit AccountScreen(App& app) : Screen(app), header_(root_, app.fonts, "Account") {
    const store::Profile& p = app.source->profile();
    const iptv::Account& a = app.account;
    header_.set_title("Account \xC2\xB7 " + p.name);
    list_ = std::make_unique<ListView>(root_, app.fonts, 2, 20, 316, 150);
    std::vector<ListView::Row> rows;
    rows.push_back({"Type", type_name(p), false});
    if (p.type == store::Profile::Type::Xtream) {
      rows.push_back({"Status", a.status.empty() ? "Active" : a.status + (a.trial ? " (trial)" : ""), false});
      std::string exp = "Never";
      if (a.expires > 0) {
        char buf[32];
        std::tm tm{};
        localtime_r(&a.expires, &tm);
        std::strftime(buf, sizeof(buf), "%d %b %Y", &tm);
        const long days = static_cast<long>((a.expires - std::time(nullptr)) / 86400);
        exp = std::string(buf) + (days >= 0 ? " (" + std::to_string(days) + " days)" : "");
      }
      rows.push_back({"Expires", exp, false});
      rows.push_back({"Connections", std::to_string(a.active_connections) + " of " + std::to_string(a.max_connections), false});
      rows.push_back({"User", p.username, false});
      rows.push_back({"Server", host_of(p.server), false});
      if (!a.timezone.empty()) rows.push_back({"Server time zone", a.timezone, false});
      if (!a.message.empty()) rows.push_back({"Message", a.message, true});
    } else {
      rows.push_back({"Channels", std::to_string(a.live_count), false});
      rows.push_back({"Films", std::to_string(a.movie_count), false});
      rows.push_back({"Shows", std::to_string(a.series_count), false});
      rows.push_back({"Playlist", host_of(p.m3u_url), false});
      rows.push_back({"TV guide", app.source->has_guide() ? "Loaded" : (p.epg_url.empty() ? "From the playlist" : "Loading"), false});
    }
    rows.push_back({"Settings folder", app.dir, true});
    list_->set_rows(std::move(rows));
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc || k.key == Key::Enter) {
      app_.nav->pop();
      return true;
    }
    return list_->handle_key(k);
  }

 private:
  Header header_;
  std::unique_ptr<ListView> list_;
};

}  // namespace

std::unique_ptr<Screen> make_profiles_screen(App& app) { return std::make_unique<ProfilesScreen>(app); }
std::unique_ptr<Screen> make_profile_edit_screen(App& app, const store::Profile* existing) {
  return std::make_unique<ProfileEditScreen>(app, existing);
}
std::unique_ptr<Screen> make_account_screen(App& app) { return std::make_unique<AccountScreen>(app); }

}  // namespace smartzeros::ui
