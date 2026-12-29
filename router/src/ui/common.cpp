#include "ui/common.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <random>

#include "net/ip.h"

namespace zerorouter::ui {

std::string speed_text(double bytes) {
  const double v = bytes * 8;
  char b[32];
  if (v >= 1e6) std::snprintf(b, sizeof(b), v < 1e7 ? "%.1f Mbit/s" : "%.0f Mbit/s", v / 1e6);
  else std::snprintf(b, sizeof(b), "%.0f kbit/s", v / 1e3);
  return b;
}

std::string short_speed(double bytes) {
  const double v = bytes * 8;
  char b[32];
  if (v >= 1e6) std::snprintf(b, sizeof(b), v < 1e7 ? "%.1f M" : "%.0f M", v / 1e6);
  else std::snprintf(b, sizeof(b), "%.0f k", v / 1e3);
  return b;
}

std::string size_text(double v) {
  char b[32];
  if (v >= 1e9) std::snprintf(b, sizeof(b), "%.1f GB", v / 1e9);
  else if (v >= 1e6) std::snprintf(b, sizeof(b), "%.0f MB", v / 1e6);
  else std::snprintf(b, sizeof(b), "%.0f kB", v / 1e3);
  return b;
}

std::string new_password() {
  constexpr char kLetters[] = "abcdefghjkmnpqrstuvwxyz23456789";  // nothing that looks alike
  std::random_device r;
  std::uniform_int_distribution<size_t> pick(0, sizeof(kLetters) - 2);
  std::string s;
  for (int i = 0; i < 8; ++i) s += kLetters[pick(r)], s += i == 3 ? "-" : "";
  return s;
}

Icon port_icon(const json& p) { return p["wifi"].get<bool>() ? Icon::Wifi : p["built_in"].get<bool>() ? Icon::Ports : Icon::Usb; }
void add_asleep(const App& app, std::vector<ListView::Row>& rows) {
  for (const auto& a : app.status.value("asleep", json::array())) {
    rows.push_back({"USB Wi-Fi " + a["name"].get<std::string>(), a["driver"].get<bool>() ? "didn't start" : "no driver", true, 0, color::kWarn});
    rows.back().icon = Icon::Wifi, rows.back().icon_color = color::kWarn;
  }
}
void explain_asleep(App& app, size_t which) {
  const json list = app.status.value("asleep", json::array());
  if (which >= list.size()) return;
  const std::string name = list[which]["name"];
  app.show_text(name, list[which]["driver"].get<bool>()
                          ? "The Zero sees this USB Wi-Fi and has a driver for it, but it didn't start.\n\n1. Unplug it for 10 seconds, then plug it in again.\n2. Use a USB hub with its own power supply. Many dongles need more power than the Zero's port gives.\n3. Try it in another computer. If it fails there too, the dongle is broken."
                          : "The Zero sees this USB Wi-Fi, but its Linux has no driver for it. Dongles with a MediaTek MT7612U or MT7921U chip have one.");
}

void choose_wifi(App& app, const Worker::Alive& alive, const std::string& key, std::function<void(std::string, bool)> chosen) {
  app.info("Looking around...");
  app.ask(alive, {{"do", "scan"}, {"port", key}}, [&app, chosen = std::move(chosen)](json r) {
    if (!r.value("ok", false)) return app.error(r.value("error", ""));
    if (r["networks"].empty()) return app.error("No Wi-Fi found. Try again");
    std::vector<std::string> names;
    for (const auto& n : r["networks"]) names.push_back(n["name"].get<std::string>() + "  " + std::to_string(n["signal"].get<int>()) + "%" + (n["five"].get<bool>() ? ", 5 GHz" : "") + (n["open"].get<bool>() ? ", open" : ""));
    app.nav->push(make_picker_screen(app, "Choose a Wi-Fi", names, [&app, chosen, list = r["networks"]](int i) {
      const json& n = list[static_cast<size_t>(i)];
      if (n["company"].get<bool>()) return app.error("Company Wi-Fi with a user name: join it in the Zero's own settings");
      chosen(n["name"], n["open"]);
    }, 0));
  });
}

std::string job_text(const App& app, const std::string& key) {
  if (app.config["out"].value("port", "") == key) return "Internet side";
  if (app.config["out"].value("backup", "") == key) return "Backup internet";
  for (const auto& n : app.config["networks"]) for (const auto& p : n["ports"]) if (p == key) return n.value("name", "");
  return "not used";
}

void free_port(json& c, const std::string& key) {
  if (c["out"].value("port", "") == key) c["out"]["port"] = "";
  if (c["out"].value("backup", "") == key) c["out"]["backup"] = "";
  for (auto& n : c["networks"]) {
    json keep = json::array();
    for (const auto& p : n["ports"]) if (p != key) keep.push_back(p);
    n["ports"] = keep;
  }
}

int add_network(json& c, const std::string& outside) {
  const auto taken = [&](uint32_t net) {
    uint32_t a = 0;
    int p = 24;
    if (net::address_from_text(outside, a, p) && ((a ^ net) & net::mask_of(std::min(p, 24))) == 0) return true;
    for (const auto& n : c["networks"]) if (net::address_from_text(n.value("address", ""), a, p) && ((a ^ net) & net::mask_of(std::min(p, 24))) == 0) return true;
    return false;
  };
  int id = 1;
  while (std::any_of(c["networks"].begin(), c["networks"].end(), [&](const json& n) { return n["id"] == id; })) ++id;
  uint32_t third = 10;
  while (third < 250 && taken(192u << 24 | 168u << 16 | third << 8)) third += 10;
  c["networks"].push_back({{"id", id}, {"name", "Network " + std::to_string(id)}, {"address", "192.168." + std::to_string(third) + ".1/24"}, {"ports", json::array()}});
  return id;
}

void save_form(App& app, FormScreen& fs, std::function<void(json&)> edit, const std::string& said) {
  fs.set_busy(true, "Saving...");
  app.change(fs.alive(), std::move(edit), [&app, &fs, said](const std::string& e) {
    fs.set_busy(false);
    if (!e.empty()) return fs.set_status(e, true);
    app.info(said);
    app.nav->pop();
  });
}

// ---------- LiveList ----------

LiveList::LiveList(App& app, const std::string& title, const std::string& hint)
    : Screen(app), header_(root_, app.fonts, title), list_(root_, app.fonts, 4, 21, 312, 133, 19), foot_(make_label(root_, app.fonts.small, color::kDim, "")) {
  header_.set_hint(hint);
  lv_obj_set_pos(foot_, 6, 155);
  lv_obj_set_size(foot_, 308, 14);
  lv_label_set_long_mode(foot_, LV_LABEL_LONG_MODE_DOTS);
}
void LiveList::load() {
  last_ = app_.now;
  if (loading_) return;
  loading_ = true;
  refresh();
}
void LiveList::foot(const std::string& text, uint32_t c) {
  lv_label_set_text(foot_, text.c_str());
  lv_obj_set_style_text_color(foot_, lv_color_hex(c), 0);
}
bool LiveList::on_key(const KeyEvent& k) {
  if (k.key == Key::Esc) return app_.nav->pop(), true;
  if (k.key == Key::Enter) {
    if (list_.size()) open(static_cast<size_t>(std::max(list_.selected(), 0)));
    return true;
  }
  if (k.key == Key::Char && letter(static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch))))) return true;
  return list_.handle_key(k);
}

// ---------- menus ----------

void save_now(App& app, const Worker::Alive& alive, std::function<void(json&)> edit, const std::string& said) {
  app.change(alive, std::move(edit), [&app, said](const std::string& e) { e.empty() ? app.info(said) : app.error(e); });
}

namespace {
class MenuScreen : public LiveList {
 public:
  MenuScreen(App& app, std::function<Menu(const Worker::Alive&)> read) : LiveList(app, "", "Enter: open"), read_(std::move(read)) { fill(); }

 protected:
  void refresh() override {
    app_.refresh(alive_, [this](bool ok) {
      loaded();
      if (ok) fill();
    });
  }
  void open(size_t row) override {
    if (row < menu_.lines.size() && menu_.lines[row].open) menu_.lines[row].open();
  }

 private:
  void fill() {
    if (!app_.config.is_object() || !app_.status.contains("ports")) return;
    menu_ = read_(alive_);
    if (menu_.lines.empty()) {
      if (app_.nav->top() == this) app_.nav->pop();
      return;
    }
    header_.set_title(menu_.title);
    foot(menu_.foot);
    std::vector<ListView::Row> rows;
    for (const auto& l : menu_.lines) {
      rows.push_back({l.text, l.now, false, 0, 0});
      rows.back().icon = l.icon, rows.back().icon_color = color::kAccent;
    }
    list_.set_rows(std::move(rows), true);
  }
  std::function<Menu(const Worker::Alive&)> read_;
  Menu menu_;
};
}  // namespace

std::unique_ptr<Screen> make_menu_screen(App& app, std::function<Menu(const Worker::Alive&)> read) { return std::make_unique<MenuScreen>(app, std::move(read)); }

// ---------- entries ----------

namespace {
class EntriesScreen : public LiveList {
 public:
  EntriesScreen(App& app, EntryKind kind) : LiveList(app, kind.title, "N: add  Enter: change"), kind_(std::move(kind)) {
    list_.set_empty_text(kind_.empty);
    foot(kind_.foot);
    fill();
  }

 protected:
  void refresh() override {
    app_.refresh(alive_, [this](bool ok) {
      loaded();
      if (ok) fill();
    });
  }
  void open(size_t row) override { edit(static_cast<int>(row)); }
  bool letter(char c) override {
    if (c != 'n') return false;
    edit(-1);
    return true;
  }

 private:
  void fill() {
    std::vector<ListView::Row> rows;
    if (app_.config.contains(kind_.key)) for (const auto& e : app_.config[kind_.key]) rows.push_back(kind_.row(e));
    list_.set_rows(std::move(rows), true);
  }
  void edit(int index) {
    const json old = index < 0 ? json::object() : app_.config[kind_.key].at(static_cast<size_t>(index));
    std::vector<Field> f = kind_.fields(old);
    f.push_back(button_field("save", index < 0 ? "Add" : "Save"));
    if (index >= 0) f.push_back(button_field("remove", "Remove"));
    app_.nav->push(std::make_unique<FormScreen>(app_, index < 0 ? "Add" : kind_.title, std::move(f), [&app = app_, key = kind_.key, read = kind_.read, old, index](FormScreen& fs, const std::string& button) {
      const bool remove = button == "remove";
      const json now = remove ? json() : read(fs);
      save_form(app, fs, [key, old, now, index, remove](json& c) {
        json& l = c[key];
        if (index < 0) return l.push_back(now);
        // The web page may have changed the list meanwhile.
        const auto it = std::find(l.begin(), l.end(), old);
        if (it == l.end()) return remove ? void() : l.push_back(now);
        if (remove) l.erase(it);
        else *it = now;
      }, remove ? "Removed" : "Saved");
    }));
  }
  EntryKind kind_;
};
}  // namespace

std::unique_ptr<Screen> make_entries_screen(App& app, EntryKind kind) { return std::make_unique<EntriesScreen>(app, std::move(kind)); }

}  // namespace zerorouter::ui
