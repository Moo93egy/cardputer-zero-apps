// The first page: running sessions, plugged-in console cables and saved sessions.
#include <csignal>
#include <cstdlib>

#include "core/files.h"
#include "ui/form.h"

namespace zutty::ui {
namespace {

const char* kind_icon(Kind k) { return k == Kind::Serial ? LV_SYMBOL_USB : k == Kind::Ssh ? LV_SYMBOL_KEYBOARD : LV_SYMBOL_SHUFFLE; }

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app) : Screen(app), header_(root_, app.fonts, "Zutty"), list_(root_, app.fonts, 0, 23, 320, 128, 32), keys_(root_, app.fonts) {
    header_.set_hint("v" ZUTTY_VERSION);
    keys_.set({{"Enter", "open"}, {"N", "new"}, {"E", "edit"}, {"M", "more"}, {"H", "help"}});
    list_.set_empty_text("Plug in a console cable, or press N for a new session");
  }

  void on_show() override {
    shown_.clear();
    refresh();
  }

  void tick(uint32_t now) override {
    if (now - last_ < 1000) return;
    last_ = now;
    refresh();
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      // A scripted stress run (random keys) must not quit here.
      if (esc_ && app_.now - esc_ < 2200 && !std::getenv("ZUTTY_SCRIPT")) std::raise(SIGTERM);
      else app_.info(app_.sessions.empty() ? "Press Esc again to quit" : "Press Esc again to quit. The open sessions end.");
      esc_ = std::max(1u, app_.now);
      return true;
    }
    if (esc_) app_.toast->hide(), esc_ = 0;
    const Item it = current();
    if (k.key == Key::Enter) return open(it), true;
    if (k.key == Key::Tab) return more(), true;
    if (k.key == Key::Delete || k.key == Key::Backspace) return remove(it), true;
    if (k.key == Key::Char) {
      switch (std::tolower(static_cast<unsigned char>(k.ch))) {
        case 'n': new_session(app_, app_.store.fresh); return true;
        case 'e': edit(it); return true;
        case 'd': remove(it); return true;
        case 'm': more(); return true;
        case 'h': case '?': help(); return true;
        default: break;
      }
    }
    return list_.handle_key(k);
  }

 private:
  struct Item {
    enum class What { None, Running, Adapter, Saved } what = What::None;
    std::shared_ptr<net::Session> session;
    std::string name;  // of the port or the saved session
  };

  Item current() const {
    const auto i = static_cast<size_t>(list_.selected());
    return i < items_.size() ? items_[i] : Item{};
  }

  void refresh() {
    std::vector<ListView::Row> rows;
    std::vector<Item> items;
    std::string id;
    const auto add = [&](Item it, const std::string& text, const std::string& sub, const char* icon, uint32_t c, const std::string& right, uint32_t rc) {
      ListView::Row r{text, right};
      r.sub = sub;
      r.icon = icon;
      r.icon_color = c;
      r.right_color = rc;
      rows.push_back(std::move(r));
      items.push_back(std::move(it));
      id += text + "\t" + sub + "\t" + right + "\n";
    };
    for (const auto& s : app_.sessions) {
      const bool ended = s->closed();
      add({Item::What::Running, s, ""}, s->title(), s->is_helper() ? "" : std::string(kind_name(s->profile.kind)) + "  " + s->profile.target(), kind_icon(s->profile.kind),
          ended ? color::kStopped : color::kGood, ended ? "ended" : "open", ended ? color::kStopped : color::kGood);
    }
    for (const auto& p : net::list_serial()) {
      if (p.usb.empty()) continue;  // the built-in pins are always there: only on the page of a session
      bool used = false;
      for (const auto& s : app_.sessions)
        if (auto* l = s->serial(); l && l->path() == p.path && !s->closed()) used = true;
      if (!used) add({Item::What::Adapter, nullptr, p.path}, p.label, p.path.substr(p.path.rfind('/') + 1) + ", " + app_.store.usb.line_settings(), LV_SYMBOL_USB, color::kAccent, "plugged in", color::kAccent);
    }
    for (const auto& s : app_.store.sessions) add({Item::What::Saved, nullptr, s.name}, s.name, std::string(kind_name(s.kind)) + "  " + s.target(), kind_icon(s.kind), color::kInfo, "", 0);
    if (id == shown_) return;
    shown_ = id;
    items_ = std::move(items);
    list_.set_rows(std::move(rows), true);
  }

  void open(const Item& it) {
    if (it.what == Item::What::Running) app_.nav->push(make_terminal_screen(app_, it.session));
    if (it.what == Item::What::Adapter) {
      Profile p = app_.store.usb;
      p.device = it.name;
      for (const auto& x : net::list_serial())
        if (x.path == it.name) p.name = x.label;
      app_.start(p, "", true);
    }
    if (it.what == Item::What::Saved)
      if (const Profile* p = app_.store.find(it.name)) app_.start(Profile(*p), it.name);
    if (it.what == Item::What::None) new_session(app_, app_.store.fresh);
  }

  void edit(const Item& it) {
    if (it.what == Item::What::Adapter) edit_usb(app_);
    else if (it.what == Item::What::Saved) edit_session(app_, it.name);
    else if (it.what == Item::What::Running && !it.session->saved_as.empty()) edit_session(app_, it.session->saved_as);
    else if (it.what == Item::What::Running && !it.session->is_helper()) save_as(app_, it.session);
  }

  void remove(const Item& it) {
    if (it.what == Item::What::Running) {
      const auto s = it.session;
      const auto close = [this, s] { app_.drop(s.get()), refresh(); };
      if (s->closed()) close();
      else app_.confirm("Close this session?", s->title() + "\n\nThe connection ends, and what runs in it may stop.", close);
    } else if (it.what == Item::What::Saved) {
      const std::string name = it.name;
      app_.confirm("Delete this saved session?", name + "\n\nOnly the entry in this list goes away.", [this, name] {
        auto& v = app_.store.sessions;
        for (size_t i = 0; i < v.size(); ++i)
          if (v[i].name == name) {
            v.erase(v.begin() + static_cast<long>(i));
            break;
          }
        app_.save_store();
      }, true);
    }
  }

  void more() {
    const Item it = current();
    std::vector<std::string> names;
    std::vector<std::function<void()>> acts;
    const auto add = [&](const std::string& n, std::function<void()> f) { names.push_back(n), acts.push_back(std::move(f)); };
    if (it.what == Item::What::Saved) {
      add("Copy to a new session", [this, it] {
        if (const Profile* p = app_.store.find(it.name)) {
          Profile c = *p;
          c.name += " copy";
          new_session(app_, c);
        }
      });
      add("Delete this session", [this, it] { remove(it); });
    }
    if (it.what == Item::What::Running) add("Close this session", [this, it] { remove(it); });
    add("SSH keys", [this] { app_.nav->push(make_keys_screen(app_)); });
    add("Import sessions from PuTTY", [this] { import(); });
    app_.pick("More", names, [acts](int i) { acts[static_cast<size_t>(i)](); });
  }

  void import() {
    app_.confirm("Import sessions from PuTTY", "On the Windows PC run this, then copy putty.reg to a USB drive:\n\nreg export HKCU\\Software\\SimonTatham\\PuTTY\\Sessions putty.reg", [this] {
      app_.nav->push(make_files_screen(app_, "Choose the .reg file", [](const std::string& n) { return n.size() > 4 && (n.substr(n.size() - 4) == ".reg" || n.substr(n.size() - 4) == ".REG"); },
                                       [this](const std::string& path) { take(path); }));
    });
  }

  void take(const std::string& path) {
    std::string text;
    if (!read_file(path, text, 16 << 20)) return app_.error("This file can't be read");
    std::vector<std::string> notes;
    const auto found = import_putty(text, notes);
    if (found.empty() && notes.empty()) return app_.error("There are no PuTTY sessions in this file");
    int added = 0;
    for (Profile p : found) {
      if (app_.store.find(p.name)) {
        notes.push_back(p.name + ": there is already a session with this name, left out");
        continue;
      }
      p.font = app_.store.fresh.font;
      p.scheme = app_.store.fresh.scheme;
      app_.store.sessions.push_back(std::move(p));
      ++added;
    }
    app_.store.sort();
    if (added) app_.save_store();
    app_.nav->pop();  // the file page
    notes.insert(notes.begin(), std::to_string(added) + (added == 1 ? " session added" : " sessions added"));
    app_.show_text("Import from PuTTY", notes, false);
  }

  void help() {
    app_.show_text("Help", {
        "Serial: side switch on Host, then the console",
        "cable in the USB-A or USB-C port. It shows up",
        "here: press Enter. E changes its settings.",
        "",
        "In a session every key goes to the other side,",
        "except these:",
        "fn+Q  menu: F keys, break, copy, speed, close",
        "fn+W, fn+E  scroll back and forward",
        "fn+S, fn+D  smaller and larger letters",
        "",
        "Ctrl+1 to Ctrl+0 send F1 to F10.",
        "",
        "Readable text doesn't come? fn+Q, \"Find the",
        "speed\" tries the common ones.",
        "",
        "Leaving a session with the menu keeps it open.",
        "",
        "Passwords are never saved. ssh asks for them.",
        "For no password at all: M, SSH keys.",
        "",
        "SSH uses the system's OpenSSH and its list of",
        "known hosts.",
        "",
        "Files: ~/Zutty on the SD card, or a Zutty",
        "folder on a USB drive.",
        "",
        "Unofficial app, not from the makers of PuTTY",
        "or of the Zutty terminal for X11.",
    }, false);
  }

  Header header_;
  ListView list_;
  KeyBar keys_;
  std::vector<Item> items_;
  std::string shown_;
  uint32_t last_ = 0;
  uint32_t esc_ = 0;  // when Esc was pressed
};

}  // namespace

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }

}  // namespace zutty::ui
