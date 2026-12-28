// The SSH keys in ~/.ssh. ssh-keygen makes them; it asks for the passphrase itself.
#include <algorithm>
#include <filesystem>
#include <fstream>

#include "core/files.h"
#include "ui/form.h"

namespace fs = std::filesystem;

namespace zutty::ui {

std::vector<std::string> private_keys() {
  std::vector<std::string> v;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(net::ssh_dir(), ec)) {
    std::error_code ec2;
    if (!e.is_regular_file(ec2) || e.file_size(ec2) > 65536) continue;
    std::ifstream f(e.path());
    std::string line;
    std::getline(f, line);
    if (line.rfind("-----BEGIN ", 0) == 0 && line.find("PRIVATE KEY") != std::string::npos) v.push_back(e.path().filename().string());
  }
  std::sort(v.begin(), v.end());
  return v;
}

namespace {

std::string public_key(const std::string& name) {
  std::string t;
  read_file(net::ssh_dir() + "/" + name + ".pub", t, 65536);
  while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
  return t;
}

// "" when it can be the name of a new key file.
std::string check_name(const std::string& n) {
  if (n.empty()) return "Type a name";
  for (unsigned char c : n)
    if (!std::isalnum(c) && c != '_' && c != '-' && c != '.') return "Use letters, digits, - and _";
  if (n[0] == '-' || n[0] == '.' || n == "config" || n == "authorized_keys" || n.rfind("known_hosts", 0) == 0) return "This name can't be used";
  std::error_code ec;
  if (fs::exists(net::ssh_dir() + "/" + n, ec) || fs::exists(net::ssh_dir() + "/" + n + ".pub", ec)) return "There is already a file with this name";
  return "";
}

bool own_dir() {
  std::error_code ec;
  const bool there = fs::is_directory(net::ssh_dir(), ec);
  if (!make_dirs(net::ssh_dir())) return false;
  if (!there) fs::permissions(net::ssh_dir(), fs::perms::owner_all, ec);
  return true;
}

class KeysScreen : public Screen {
 public:
  explicit KeysScreen(App& app) : Screen(app), header_(root_, app.fonts, "SSH keys"), list_(root_, app.fonts, 0, 23, 320, 128, 32), keys_(root_, app.fonts) {
    list_.set_empty_text("No keys yet. N makes one.");
    keys_.set({{"Enter", "public key"}, {"N", "new"}, {"I", "import"}, {"Esc", "back"}});
  }
  void on_show() override {
    names_ = private_keys();
    std::vector<ListView::Row> rows;
    for (const auto& n : names_) {
      const std::string pub = public_key(n);
      ListView::Row r{n, ""};
      const size_t a = pub.find(' '), b = a == std::string::npos ? a : pub.find(' ', a + 1);
      r.sub = pub.empty() ? "no public key file beside it" : pub.substr(0, a) + (b == std::string::npos ? "" : "  " + pub.substr(b + 1));
      r.icon = LV_SYMBOL_FILE;
      r.icon_color = color::kAccent;
      rows.push_back(std::move(r));
    }
    list_.set_rows(std::move(rows), true);
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    const auto i = static_cast<size_t>(list_.selected());
    if (k.key == Key::Enter && i < names_.size()) return open(names_[i]), true;
    if (k.key == Key::Char && (k.ch == 'n' || k.ch == 'N')) return make(), true;
    if (k.key == Key::Char && (k.ch == 'i' || k.ch == 'I')) return import(), true;
    return list_.handle_key(k);
  }

 private:
  void open(const std::string& name) {
    const std::string pub = public_key(name);
    if (pub.empty()) return app_.error("There is no " + name + ".pub beside this key");
    app_.pick(name + ".pub", {"Show it", "Copy it, to paste in a session", "Save it to a file"}, [this, name, pub](int i) {
      if (i == 1) return app_.clipboard = pub, app_.info("Copied. Paste is in the menu of a session, fn+Q.");
      if (i == 2)
        return app_.choose_volume("Where to?", [this, name, pub](const Volume& v) {
          const std::string e = write_file(v.dir() + "/" + name + ".pub", pub + "\n");
          if (e.empty()) app_.info("Saved to " + v.label + ": Zutty/" + name + ".pub");
          else app_.error(e);
        });
      std::vector<std::string> lines;
      for (size_t p = 0; p < pub.size(); p += 44) lines.push_back(pub.substr(p, 44));
      app_.show_text(name + ".pub", lines);
    });
  }

  void make() {
    if (!own_dir()) return app_.error("Can't create ~/.ssh");
    std::string name = "id_ed25519";
    for (int i = 2; !check_name(name).empty() && i < 100; ++i) name = "id_ed25519_" + std::to_string(i);
    app_.nav->push(std::make_unique<FormScreen>(app_, "New key", std::vector<Field>{
        text_field("name", "Name", name),
        choice_field("type", "Type", {"Ed25519", "RSA 3072", "ECDSA 256"}, 0, "Ed25519, or RSA for devices that don't know it"),
        note_field("Next, ssh-keygen asks for a passphrase. It protects the"),
        note_field("key if the Zero gets lost. Empty: no protection."),
        button_field("ok", "Make the key")}, [this](FormScreen& f, const std::string&) {
      const std::string n = f.value("name");
      if (const std::string e = check_name(n); !e.empty()) return f.set_status(e, true);
      static const std::vector<std::string> type[] = {{"-t", "ed25519"}, {"-t", "rsa", "-b", "3072"}, {"-t", "ecdsa", "-b", "256"}};
      std::vector<std::string> a = {"ssh-keygen"};
      const auto& t = type[f.choice("type")];
      a.insert(a.end(), t.begin(), t.end());
      a.insert(a.end(), {"-f", net::ssh_dir() + "/" + n, "-C", "zutty"});
      app_.nav->remove(&f);
      int cols, rows;
      terminal_size(app_.store.fresh, cols, rows);
      auto s = std::make_shared<net::Session>("New key " + n, a, cols, rows);
      s->profile.font = app_.store.fresh.font;
      s->profile.scheme = app_.store.fresh.scheme;
      app_.start(std::move(s));
    }));
  }

  void import() {
    app_.nav->push(make_files_screen(app_, "Choose the private key", [](const std::string& n) { return n.size() < 5 || n.substr(n.size() - 4) != ".pub"; }, [this](const std::string& path) {
      std::string text;
      if (!read_file(path, text, 65536)) return app_.error("This is not a key");
      if (text.rfind("PuTTY-User-Key-File", 0) == 0)
        return app_.show_text("A PuTTY key (.ppk)", {"ssh can't read this format. On the PC:", "", "1. Open the file in PuTTYgen", "2. Conversions > Export OpenSSH key", "3. Import that file here"}, false);
      if (text.rfind("-----BEGIN ", 0) != 0 || text.find("PRIVATE KEY") == std::string::npos) return app_.error("This is not a private key");
      const std::string n = fs::path(path).filename().string();
      if (const std::string e = check_name(n); !e.empty()) return app_.error(n + ": " + e);
      if (!own_dir()) return app_.error("Can't create ~/.ssh");
      if (const std::string e = write_file(net::ssh_dir() + "/" + n, text, true); !e.empty()) return app_.error(e);
      if (std::string pub; read_file(path + ".pub", pub, 65536)) write_file(net::ssh_dir() + "/" + n + ".pub", pub);
      app_.nav->pop();
      app_.info("Imported. The file you copied from is still there.");
    }));
  }

  Header header_;
  ListView list_;
  KeyBar keys_;
  std::vector<std::string> names_;
};

}  // namespace

std::unique_ptr<Screen> make_keys_screen(App& app) { return std::make_unique<KeysScreen>(app); }

}  // namespace zutty::ui
