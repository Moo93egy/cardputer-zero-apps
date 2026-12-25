// Repositories and extensions: add a repository (typed here or on a phone), look through its list, install, update, remove.
#include <algorithm>

#include "net/phone_page.h"
#include "ui/tabs.h"

namespace zerostream::ui {
namespace {

const char* const kNotice =
    "Extensions are programs made by other people. What they show, and from where, is up to their authors.\n\n"
    "Only use sources that are allowed to share what they show in your country.\n\n"
    "An extension runs closed off: it cannot see your files or change anything on the Zero. It can use the network.\n\n"
    "Enter  I understand, install          Esc  back";

std::string joined(const std::vector<std::string>& list, size_t max = 4) {
  std::string out;
  for (size_t i = 0; i < list.size() && i < max; ++i) out += (i ? ", " : "") + list[i];
  return out;
}

// Asks once, before the first extension.
class NoticeScreen : public Screen {
 public:
  NoticeScreen(App& app, std::function<void()> yes) : Screen(app), header_(root_, app.fonts, "Before the first extension"), yes_(std::move(yes)) {
    lv_obj_t* l = make_label(root_, app.fonts.small, color::kText, kNotice);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, 306);
    lv_obj_set_pos(l, 7, 22);
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Enter) {
      app_.config.extensions_ok = true;
      app_.save();
      yes_();
      app_.nav->pop();
    } else if (k.key == Key::Esc) {
      app_.nav->pop();
    }
    return true;
  }

 private:
  Header header_;
  std::function<void()> yes_;
};

// ---------- One repository ----------

class RepositoryScreen : public Screen {
 public:
  RepositoryScreen(App& app, const store::RepositoryLink& link, std::vector<ext::Plugin> known)
      : Screen(app), header_(root_, app.fonts, link.name.empty() ? link.url : link.name), list_(root_, app.fonts, 2, 20, 316, 118), link_(link) {
    line1_ = make_line(root_, app.fonts.small, color::kText, 6, 140, 308);
    line2_ = make_line(root_, app.fonts.small, color::kDim, 6, 154, 308);
    list_.on_change = [this](int) { describe(); };
    list_.set_empty_text("Loading...");
    if (known.empty()) load();
    else take(std::move(known));
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    const int i = list_.selected();
    const bool there = i >= 0 && i < static_cast<int>(plugins_.size());
    if (k.key == Key::Enter && there) {
      const ext::Plugin& p = plugins_[static_cast<size_t>(i)];
      const ext::Plugin* have = app_.catalog->installed().find(p.id());
      if (!p.runs_here()) app_.toast->show("Its author only made it for Android, so it cannot run here.", Toast::Kind::Warning, 3500);
      else if (have && have->version >= p.version) remove(p);
      else install(p);
      return true;
    }
    if (k.key == Key::Char && k.ch == 'r') {
      load();
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  void load() {
    header_.set_hint("Loading...");
    auto* http = app_.http;
    const std::string url = link_.url;
    app_.bulk->run(
        alive_, [http, url] { return ext::fetch_repository(*http, url); },
        [this](media::Result<ext::RepositoryContents> r) {
          header_.set_hint("");
          if (!r.ok()) {
            list_.set_empty_text(r.error.message);
            app_.error(r.error);
            return;
          }
          take(std::move(r.value.plugins));
        });
  }

  void take(std::vector<ext::Plugin> plugins) {
    plugins_ = std::move(plugins);
    list_.set_empty_text("This repository is empty");
    fill();
  }

  void fill() {
    std::vector<ListView::Row> rows;
    int here = 0;
    for (const auto& p : plugins_) {
      const ext::Plugin* have = app_.catalog->installed().find(p.id());
      std::string right = !p.runs_here() ? "Android only" : p.status == 0 ? "Down" : p.status == 3 ? "Beta" : "Install";
      if (have) right = have->version < p.version ? "Update" : "\xE2\x9C\x93 Installed";
      if (p.id() == busy_) right = "Working...";
      here += p.runs_here() ? 1 : 0;
      rows.push_back({p.name, right, !p.runs_here()});
    }
    list_.set_rows(std::move(rows), true);
    if (busy_.empty()) header_.set_hint(std::to_string(here) + " of " + std::to_string(plugins_.size()) + " run here");
    describe();
  }

  void describe() {
    const int i = list_.selected();
    if (i < 0 || i >= static_cast<int>(plugins_.size())) return;
    const ext::Plugin& p = plugins_[static_cast<size_t>(i)];
    std::string line;
    auto add = [&line](const std::string& s) {
      if (!s.empty()) line += (line.empty() ? "" : " \xC2\xB7 ") + s;
    };
    add("v" + std::to_string(p.version));
    add(p.language);
    add(joined(p.types));
    add(p.authors.empty() ? "" : "by " + joined(p.authors, 2));
    lv_label_set_text(line1_, (p.description.empty() ? p.name : p.description).c_str());
    lv_label_set_text(line2_, line.c_str());
  }

  void install(const ext::Plugin& p) {
    if (!busy_.empty() || app_.reloading_extensions) return;
    if (const std::string why = app_.demo ? "" : ext::Host::missing(); !why.empty()) {
      app_.toast->show(why, Toast::Kind::Error, 6000);
      return;
    }
    if (!app_.config.extensions_ok) {
      app_.nav->push(std::make_unique<NoticeScreen>(app_, [this, p] { install(p); }));
      return;
    }
    busy_ = p.id();
    header_.set_hint("Downloading...");
    fill();
    auto* http = app_.http;
    const ext::Installed files = app_.catalog->installed();  // a copy: only its folder is used
    app_.bulk->run(
        alive_, [http, files, p] { return files.download(*http, p); },
        [this](media::Result<ext::Plugin> r) {
          if (!r.ok()) {
            busy_.clear();
            app_.error(r.error);
            fill();
            return;
          }
          app_.catalog->installed().add(r.value);
          header_.set_hint("Starting it...");
          auto alive = alive_;
          App* app = &app_;
          const std::string name = r.value.name, stem = r.value.file.substr(0, r.value.file.rfind('.'));
          const size_t before = app->catalog->sources().size();
          app->reload_extensions([this, alive, app, name, stem, before](const std::string& wrong) {
            const bool mine = wrong.find(stem) != std::string::npos || app->catalog->sources().size() == before;
            if (!wrong.empty() && mine) app->toast->show(name + " does not work here: " + wrong.substr(0, 160), Toast::Kind::Error, 6000);
            else app->toast->show(name + " is ready. Press s on the home page to pick it.", Toast::Kind::Info, 3000);
            if (!*alive) return;
            busy_.clear();
            fill();
          });
        });
  }

  void remove(const ext::Plugin& p) {
    if (!busy_.empty() || app_.reloading_extensions) return;
    if (asked_ != p.id() || app_.now - asked_at_ > 3000) {
      asked_ = p.id();
      asked_at_ = app_.now;
      app_.toast->show("It is installed. Press Enter again to remove it.", Toast::Kind::Warning, 2500);
      return;
    }
    asked_.clear();
    app_.catalog->installed().remove(p.id());
    app_.reload_extensions(nullptr);
    app_.toast->show(p.name + " was removed", Toast::Kind::Info, 1800);
    fill();
  }

  Header header_;
  ListView list_;
  store::RepositoryLink link_;
  lv_obj_t *line1_, *line2_;
  std::vector<ext::Plugin> plugins_;
  std::string busy_, asked_;
  uint32_t asked_at_ = 0;
};

// ---------- Add a repository ----------

store::RepositoryLink remember(App& app, const ext::RepositoryContents& r) {
  const store::RepositoryLink link{r.repository.url, r.repository.name};
  auto& list = app.config.repositories;
  const auto it = std::find_if(list.begin(), list.end(), [&](const auto& x) { return x.url == link.url; });
  if (it == list.end()) list.push_back(link);
  else *it = link;
  app.save();
  return link;
}

class AddScreen : public Screen {
 public:
  explicit AddScreen(App& app) : Screen(app), header_(root_, app.fonts, "Add a repository"), field_(root_, app.fonts, 7, 28, 306, "Address or short code") {
    field_.set_focused(true);
    note_ = make_label(root_, app.fonts.small, color::kDim,
                       "The same addresses the CloudStream app takes: a web address ending in .json, a cloudstreamrepo:// link or a short code. "
                       "ZeroStream comes without any and cannot recommend one.\n\nOnly extensions whose authors also made them for other "
                       "systems than Android run on the Zero.");
    lv_label_set_long_mode(note_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(note_, 306);
    lv_obj_set_pos(note_, 7, 74);
  }
  bool wants_text() const override { return true; }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) app_.nav->pop();
    else if (k.key == Key::Enter) add();
    else field_.handle_key(k);
    return true;
  }

 private:
  void add() {
    std::string typed = field_.text();
    while (!typed.empty() && typed.back() == ' ') typed.pop_back();
    if (busy_ || typed.empty()) return;
    busy_ = true;
    header_.set_hint("Loading...");
    auto* http = app_.http;
    app_.bulk->run(
        alive_, [http, typed] { return ext::fetch_repository(*http, typed); },
        [this](media::Result<ext::RepositoryContents> r) {
          busy_ = false;
          header_.set_hint("");
          if (!r.ok()) {
            app_.toast->show(r.error.message, Toast::Kind::Error, 4000);
            return;
          }
          const store::RepositoryLink link = remember(app_, r.value);
          app_.nav->replace(std::make_unique<RepositoryScreen>(app_, link, std::move(r.value.plugins)));
        });
  }

  Header header_;
  TextField field_;
  lv_obj_t* note_;
  bool busy_ = false;
};

// ---------- Add a repository from a phone ----------

// Shows a QR code. The phone opens a page on the Zero with it and sends the address from there.
class PhoneScreen : public Screen {
 public:
  explicit PhoneScreen(App& app) : Screen(app), header_(root_, app.fonts, "Add from a phone") {
    result_ = make_line(root_, app.fonts.small, color::kAccent, 6, 155, 308);
    ip_ = app.demo ? "192.168.1.20" : net::local_address();
    std::string error;
    if (ip_.empty()) error = "The Zero is not in a network. Connect it to the same Wi-Fi as your phone first.";
    else page_.start(error);
    if (!error.empty()) {
      text(7, 306, color::kText, error);
      return;
    }
    // The demo's address must not change between screenshots.
    const std::string address = app.demo ? ip_ + ":8639/demo42" : ip_ + ":" + std::to_string(page_.port()) + page_.path();
    lv_obj_t* qr = lv_qrcode_create(root_);
    lv_qrcode_set_size(qr, 116);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    const std::string link = "http://" + address;
    lv_qrcode_update(qr, link.data(), static_cast<uint32_t>(link.size()));
    lv_obj_set_style_border_color(qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(qr, 6, 0);
    lv_obj_set_pos(qr, 7, 23);
    text(146, 168, color::kText, "Scan this with your phone. It must be in the same Wi-Fi as the Zero.\n\nOr open in its browser:");
    lv_obj_update_layout(text_);
    lv_obj_t* a = make_label(root_, app.fonts.small, color::kAccent, address);
    lv_label_set_long_mode(a, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(a, 168);
    lv_obj_set_pos(a, 146, 24 + lv_obj_get_height(text_) + 2);
    lv_label_set_text(result_, "Waiting for the phone");
    tell({});
    used_at_ = app.now;
  }

  void tick(uint32_t now) override {
    std::string typed;
    if (page_.take(typed)) {
      used_at_ = now;
      add(typed);
    }
    // Not open for longer than needed.
    if (page_.port() != 0 && !busy_ && now - used_at_ > 15 * 60 * 1000) {
      page_.stop();
      lv_label_set_text(result_, "Closed after 15 minutes. Go back and open it again.");
    }
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) app_.nav->pop();
    else if (k.key == Key::Enter && !last_.url.empty()) app_.nav->replace(std::make_unique<RepositoryScreen>(app_, last_, std::move(plugins_)));
    return true;
  }

 private:
  void text(int x, int w, uint32_t color, const std::string& t) {
    text_ = make_label(root_, app_.fonts.small, color, t);
    lv_label_set_long_mode(text_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(text_, w);
    lv_obj_set_pos(text_, x, 24);
  }

  void tell(net::PhonePage::State s) {
    for (const auto& r : app_.config.repositories) s.added.push_back(r.name.empty() ? r.url : r.name);
    page_.set_state(std::move(s));
  }

  void add(const std::string& typed) {
    busy_ = true;
    lv_label_set_text(result_, "Looking at the repository...");
    auto* http = app_.http;
    app_.bulk->run(
        alive_, [http, typed] { return ext::fetch_repository(*http, typed); },
        [this](media::Result<ext::RepositoryContents> r) {
          busy_ = false;
          net::PhonePage::State s;
          if (!r.ok()) {
            s.failed = true;
            s.message = r.error.message;
            lv_label_set_text(result_, s.message.c_str());
          } else {
            last_ = remember(app_, r.value);
            plugins_ = std::move(r.value.plugins);
            const auto here = std::count_if(plugins_.begin(), plugins_.end(), [](const auto& p) { return p.runs_here(); });
            const std::string count = std::to_string(here) + " of " + std::to_string(plugins_.size()) + " extensions run on the Zero.";
            s.message = "Added " + last_.name + ". " + count + " Press Enter on the Zero to pick some.";
            lv_label_set_text(result_, ("Added. Enter opens " + last_.name).c_str());
          }
          tell(std::move(s));
        });
  }

  Header header_;
  net::PhonePage page_;
  lv_obj_t *text_ = nullptr, *result_;
  std::string ip_;
  store::RepositoryLink last_;
  std::vector<ext::Plugin> plugins_;
  bool busy_ = false;
  uint32_t used_at_ = 0;
};

// ---------- The page ----------

class ExtensionsScreen : public TabScreen {
 public:
  explicit ExtensionsScreen(App& app) : TabScreen(app, Tab::Extensions), list_(root_, app.fonts, 2, 21, 316, 132) {
    hint_ = make_line(root_, app.fonts.small, color::kDim, 6, 155, 308);
    list_.on_change = [this](int) { describe(); };
    fill();
  }
  void on_show() override { fill(); }

 protected:
  void on_focus(bool page) override { list_.set_focused(page); }

  bool page_key(const KeyEvent& k) override {
    if (k.key == Key::Up && list_.selected() == 0) return false;
    const Item* it = list_.selected() < static_cast<int>(items_.size()) ? &items_[static_cast<size_t>(list_.selected())] : nullptr;
    if (it && k.key == Key::Enter) {
      if (it->what == What::Add) app_.nav->push(std::make_unique<AddScreen>(app_));
      if (it->what == What::Phone) app_.nav->push(std::make_unique<PhoneScreen>(app_));
      if (it->what == What::Repository) app_.nav->push(std::make_unique<RepositoryScreen>(app_, app_.config.repositories[it->index], std::vector<ext::Plugin>{}));
      return true;
    }
    if (it && (k.key == Key::Delete || k.key == Key::Backspace || (k.key == Key::Char && k.ch == 'd'))) {
      remove(*it);
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  enum class What { Add, Phone, Repository, Title, Extension };
  struct Item {
    What what;
    size_t index = 0;
    std::string id;
  };

  void remove(const Item& it) {
    if (it.what != What::Repository && it.what != What::Extension) return;
    if (app_.reloading_extensions) return;
    if (asked_ != it.id || app_.now - asked_at_ > 3000) {
      asked_ = it.id;
      asked_at_ = app_.now;
      app_.toast->show(it.what == What::Repository ? "Press d again to remove it with its extensions" : "Press d again to remove it", Toast::Kind::Warning, 2500);
      return;
    }
    asked_.clear();
    if (it.what == What::Repository) {
      app_.catalog->installed().remove_repository(it.id);
      auto& list = app_.config.repositories;
      list.erase(std::remove_if(list.begin(), list.end(), [&](const auto& r) { return r.url == it.id; }), list.end());
      app_.save();
    } else {
      app_.catalog->installed().remove(it.id);
    }
    app_.reload_extensions(nullptr);
    fill();
  }

  void fill() {
    items_ = {{What::Add, 0, ""}, {What::Phone, 0, ""}};
    std::vector<ListView::Row> rows = {{"+ Add a repository", "", false}, {"+ Add from a phone", "", false}};
    const auto& installed = app_.catalog->installed().plugins();
    for (size_t i = 0; i < app_.config.repositories.size(); ++i) {
      const auto& r = app_.config.repositories[i];
      const auto n = std::count_if(installed.begin(), installed.end(), [&](const auto& p) { return p.repository == r.url; });
      items_.push_back({What::Repository, i, r.url});
      rows.push_back({r.name.empty() ? r.url : r.name, n > 0 ? std::to_string(n) + " installed  \xE2\x96\xB6" : "open  \xE2\x96\xB6", false});
    }
    if (!installed.empty()) {
      items_.push_back({What::Title, 0, ""});
      rows.push_back({"Installed extensions", "", true});
    }
    for (const auto& p : installed) {
      items_.push_back({What::Extension, 0, p.id()});
      rows.push_back({"   " + p.name, "v" + std::to_string(p.version), false});
    }
    list_.set_rows(std::move(rows), true);
    describe();
  }

  void describe() {
    const size_t i = static_cast<size_t>(list_.selected());
    const What what = i < items_.size() ? items_[i].what : What::Add;
    lv_label_set_text(hint_, what == What::Repository  ? "Enter  open     d  remove"
                             : what == What::Extension ? "d  remove     s on the home page picks a source"
                             : app_.config.repositories.empty() ? "Takes the repositories of the CloudStream app"
                                                                : "");
  }

  ListView list_;
  lv_obj_t* hint_;
  std::vector<Item> items_;
  std::string asked_;
  uint32_t asked_at_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_extensions_screen(App& app) { return std::make_unique<ExtensionsScreen>(app); }

}  // namespace zerostream::ui
