// Looking around: PROFINET stations, Modbus unit IDs, and the device a controller talks to.
#include <algorithm>
#include <atomic>
#include <filesystem>

#include "modbus/engines.h"
#include "platform/platform.h"
#include "profinet/engines.h"
#include "profinet/gsdml.h"
#include "ui/form.h"

namespace fieldrack::ui {

using namespace sim;

namespace {

lv_obj_t* status_line(lv_obj_t* root, App& app, const std::string& text) {
  lv_obj_t* l = make_label(root, app.fonts.small, color::kDim, text);
  lv_obj_set_width(l, platform::kScreenW - 16);
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_height(l, lv_font_get_line_height(app.fonts.small));
  lv_obj_set_pos(l, 8, platform::kScreenH - kKeyBarH - 17);
  return l;
}

// ---------- PROFINET stations ----------

class StationsScreen : public Screen {
 public:
  StationsScreen(App& app, std::string iface, std::function<void(const std::string&, uint32_t)> chosen)
      : Screen(app), iface_(std::move(iface)), chosen_(std::move(chosen)), header_(root_, app.fonts, "PROFINET stations"), list_(root_, app.fonts, 0, 23, 320, 110, 22), keys_(root_, app.fonts) {
    status_ = status_line(root_, app, "");
    keys_.set({{"Enter", chosen_ ? "use this one" : "name, IP, LED"}, {"R", "search again"}, {"Esc", "back"}});
    search();
  }

  void search() {
    if (busy_) return;
    busy_ = true;
    list_.set_empty_text("Searching...");
    header_.set_hint("Searching...");
    struct Result { std::string error; std::vector<profinet::Station> found; };
    app_.io->run(alive_, [iface = iface_] {
      Result r;
      r.error = profinet::discover(iface, r.found);
      return r;
    }, [this](Result r) {
      busy_ = false;
      found_ = std::move(r.found);
      if (!r.error.empty()) app_.error(r.error);
      list_.set_empty_text(r.error.empty() ? "No station answered" : r.error);
      std::vector<ListView::Row> rows;
      for (const auto& s : found_) {
        ListView::Row row;
        row.text = s.name.empty() ? "(no name)" : s.name;
        row.right = s.ip ? ip_text(s.ip) : "no IP";
        row.dot = s.name.empty() || !s.ip ? color::kWarn : color::kGood;
        rows.push_back(std::move(row));
      }
      list_.set_rows(std::move(rows), true);
      header_.set_hint(std::to_string(found_.size()) + " found");
      describe();
    });
  }

  void describe() {
    std::string t;
    if (!found_.empty()) {
      const auto& s = found_[static_cast<size_t>(list_.selected())];
      char ids[40];
      snprintf(ids, sizeof ids, "%04X/%04X", s.vendor, s.device);
      t = (s.type.empty() ? "" : s.type + "  ") + net::mac_text(s.mac) + "  " + ids + (s.role & 2 ? "  controller" : "");
    }
    lv_label_set_text(status_, t.c_str());
  }

  void send(const profinet::Station& s, const profinet::Dcp& request, const std::string& ok) {
    busy_ = true;
    app_.io->run(alive_, [iface = iface_, mac = s.mac, request] { return profinet::configure(iface, mac, request); }, [this, ok](const std::string& e) {
      busy_ = false;
      if (!e.empty()) return app_.error(e);
      app_.info(ok);
      search();
    });
  }

  void actions(const profinet::Station& s) {
    const std::string who = (s.name.empty() ? "(no name)" : "\"" + s.name + "\"") + ", " + net::mac_text(s.mac);
    app_.pick(s.name.empty() ? net::mac_text(s.mac) : s.name, {"Flash its LED", "Set the station name", "Set the IP address"}, [this, s, who](int i) {
      if (i == 0) return send(s, profinet::flash_led(0), "Its LED flashes for 3 seconds");
      if (i == 1) {
        app_.ask("Station name", "New name", s.name, "Small letters, digits, - and .", [this, s, who](const std::string& t) -> std::string {
          if (const std::string e = check_station_name(t); !e.empty()) return e;
          app_.nav->push(make_confirm_screen(app_, "Rename this station to \"" + t + "\"?", who + ". The device keeps the name. A PLC that uses the old name loses it.",
                                             [this, s, t] { send(s, profinet::set_name(0, t, true), "The station is now \"" + t + "\""); }, true));
          return "";
        });
        return;
      }
      app_.ask("IP address", "New address", s.ip ? ip_text(s.ip) + "/" + std::to_string(__builtin_popcount(s.mask)) : "192.168.0.20/24", "/24 is the subnet mask 255.255.255.0",
               [this, s, who](const std::string& t) -> std::string {
        uint32_t ip = 0;
        const size_t slash = t.find('/');
        double prefix = 24;
        if (!parse_ip(t.substr(0, slash), ip) || !ip || (slash != std::string::npos && !parse_value(t.substr(slash + 1), prefix)) || prefix < 1 || prefix > 30)
          return "It should look like 192.168.0.20/24";
        const uint32_t mask = ~0u << (32 - static_cast<int>(prefix));
        app_.nav->push(make_confirm_screen(app_, "Give this station " + ip_text(ip) + "?", who + ". The device keeps the address. Programs that use the old one lose it.",
                                           [this, s, ip, mask] { send(s, profinet::set_ip(0, ip, mask, 0, true), "The station has the new address"); }, true));
        return "";
      });
    });
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Char && (k.ch == 'r' || k.ch == 'R')) return search(), true;
    if (k.key == Key::Enter) {
      if (busy_ || found_.empty()) return true;
      const profinet::Station s = found_[static_cast<size_t>(list_.selected())];
      if (!chosen_) return actions(s), true;
      if (s.name.empty()) return app_.error("This station has no name. Give it one on the first page's search."), true;
      app_.nav->pop();
      chosen_(s.name, s.ip);
      return true;
    }
    const bool used = list_.handle_key(k);
    describe();
    return used;
  }

 private:
  std::string iface_;
  std::function<void(const std::string&, uint32_t)> chosen_;
  Header header_;
  ListView list_;
  KeyBar keys_;
  lv_obj_t* status_;
  std::vector<profinet::Station> found_;
  bool busy_ = false;
};

// ---------- Modbus unit IDs ----------

class UnitsScreen : public Screen {
 public:
  UnitsScreen(App& app, const Profile& p, std::function<void(int)> chosen)
      : Screen(app), header_(root_, app.fonts, "Unit IDs"), list_(root_, app.fonts, 0, 23, 320, 110, 22), keys_(root_, app.fonts), chosen_(std::move(chosen)) {
    status_ = status_line(root_, app, "This only reads.");
    keys_.set({{"Enter", "use this ID"}, {"Esc", "back"}});
    list_.set_empty_text("Searching...");
    Profile q = p;
    q.timeout_ms = std::min(q.timeout_ms, 300);
    struct Result { std::string error; std::vector<modbus::Found> found; };
    app.io->run(alive_, [q, progress = progress_] {
      Result r;
      r.error = modbus::scan_units(q, 1, 247, r.found, [progress](int unit) { return progress->exchange(unit) >= 0; });
      return r;
    }, [this](Result r) {
      done_ = true;
      header_.set_hint(std::to_string(r.found.size()) + " found");
      if (!r.error.empty()) app_.error(r.error);
      list_.set_empty_text(r.error.empty() ? "Nobody answered" : r.error);
      std::vector<ListView::Row> rows;
      for (const auto& f : r.found) {
        units_.push_back(f.unit);
        ListView::Row row;
        row.text = "ID " + std::to_string(f.unit);
        row.right = f.answer;
        row.dot = color::kGood;
        rows.push_back(std::move(row));
      }
      list_.set_rows(std::move(rows));
    });
  }
  ~UnitsScreen() override { progress_->store(-1); }

  void tick(uint32_t) override {
    if (!done_) header_.set_hint("Asking ID " + std::to_string(std::max(1, progress_->load())) + " of 247");
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Enter) {
      if (!units_.empty()) {
        const int unit = units_[static_cast<size_t>(list_.selected())];
        app_.nav->pop();
        chosen_(unit);
      }
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  Header header_;
  ListView list_;
  KeyBar keys_;
  lv_obj_t* status_;
  std::function<void(int)> chosen_;
  std::shared_ptr<std::atomic<int>> progress_ = std::make_shared<std::atomic<int>>(0);  // -1: the page is closed
  std::vector<int> units_;
  bool done_ = false;
};

// ---------- the controller's device ----------

using DeviceDone = std::function<void(const PnStation&, const std::vector<Signal>&)>;

std::string gsdml_dir() { return std::filesystem::path(store::config_dir()).parent_path().string() + "/gsdml"; }

// Which module is in which slot.
class ModulesScreen : public Screen {
 public:
  ModulesScreen(App& app, profinet::GsdHead head, PnStation station, DeviceDone done)
      : Screen(app), head_(std::move(head)), station_(std::move(station)), done_(std::move(done)), header_(root_, app.fonts, station_.product), list_(root_, app.fonts, 0, 23, 320, 114, 19), keys_(root_, app.fonts) {
    keys_.set({{"Enter", "change the slot"}, {"A", "make signals"}, {"Esc", "back"}});
    status_ = status_line(root_, app, "Set the modules as they are plugged in the device");
    refresh();
  }

  const PnModule* in_slot(int slot) const {
    for (const auto& m : station_.modules) if (m.slot == slot) return &m;
    return nullptr;
  }

  void refresh() {
    std::vector<ListView::Row> rows;
    for (const int s : head_.slots) {
      const PnModule* m = in_slot(s);
      ListView::Row r;
      r.text = "Slot " + std::to_string(s);
      r.right = m ? m->name : "empty";
      r.right_color = m ? color::kAccent : 0;
      rows.push_back(std::move(r));
    }
    list_.set_rows(std::move(rows), true);
  }

  void change(int slot) {
    std::vector<std::string> names{"empty"};
    std::vector<int> index{-1};
    int now = 0;
    const PnModule* current = in_slot(slot);
    for (size_t i = 0; i < head_.modules.size(); ++i) {
      const auto& m = head_.modules[i];
      if (std::find(m.allowed.begin(), m.allowed.end(), slot) == m.allowed.end()) continue;
      if (current && current->ident == m.module.ident) now = static_cast<int>(names.size());
      names.push_back(m.module.name + (m.unsupported.empty() ? m.order.empty() ? "" : "  " + m.order : "  (" + m.unsupported + ")"));
      index.push_back(static_cast<int>(i));
    }
    app_.pick("Slot " + std::to_string(slot), names, [this, slot, index](int choice) {
      const int i = index[static_cast<size_t>(choice)];
      if (i >= 0 && !head_.modules[static_cast<size_t>(i)].unsupported.empty()) return app_.error("This module can't be used: " + head_.modules[static_cast<size_t>(i)].unsupported);
      auto& v = station_.modules;
      v.erase(std::remove_if(v.begin(), v.end(), [&](const PnModule& m) { return m.slot == slot; }), v.end());
      if (i >= 0) {
        PnModule m = head_.modules[static_cast<size_t>(i)].module;
        m.slot = static_cast<uint16_t>(slot);
        v.push_back(std::move(m));
        std::sort(v.begin(), v.end(), [](const PnModule& a, const PnModule& b) { return a.slot < b.slot; });
      }
      done_(station_, {});
      refresh();
    }, now);
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Enter && list_.size()) return change(head_.slots[static_cast<size_t>(list_.selected())]), true;
    if (k.key == Key::Char && (k.ch == 'a' || k.ch == 'A')) {
      const auto s = profinet::signals_for(head_, station_.modules);
      if (s.empty()) return app_.error("These modules have no data"), true;
      app_.confirm("Make a list of " + std::to_string(s.size()) + " signals?", "One for each data item of the modules. It replaces the present signal list.", [this, s] {
        done_(station_, s);
        app_.info("The signal list is ready");
      });
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  profinet::GsdHead head_;
  PnStation station_;
  DeviceDone done_;
  Header header_;
  ListView list_;
  KeyBar keys_;
  lv_obj_t* status_;
};

bool load(App& app, const std::string& file, profinet::Gsdml& g) {
  std::string text = file.empty() ? profinet::own_gsdml() : "", e;
  if (!file.empty() && !read_file(gsdml_dir() + "/" + file, text)) return app.error("The file " + file + " isn't in ~/FieldRack/gsdml any more"), false;
  if (!profinet::parse_gsdml(text, g, e)) return app.error(e), false;
  return true;
}

void choose_head(App& app, const std::string& file, const DeviceDone& done) {
  auto g = std::make_shared<profinet::Gsdml>();
  if (!load(app, file, *g)) return;
  const auto use = [&app, g, file, done](int i) {
    const auto& h = g->heads[static_cast<size_t>(i)];
    PnStation s = h.station;
    s.file = file;
    done(s, {});
    app.nav->push(std::make_unique<ModulesScreen>(app, h, s, done));
  };
  if (g->heads.size() == 1) return use(0);
  std::vector<std::string> names;
  for (const auto& h : g->heads) names.push_back(h.name + (h.order.empty() ? "" : "  " + h.order));
  app.pick("Which version?", names, use);
}

}  // namespace

std::unique_ptr<Screen> make_stations_screen(App& app, const std::string& iface, std::function<void(const std::string&, uint32_t)> chosen) {
  return std::make_unique<StationsScreen>(app, iface, std::move(chosen));
}

void scan_modbus_units(App& app, const Profile& p, std::function<void(int unit)> chosen) { app.nav->push(std::make_unique<UnitsScreen>(app, p, std::move(chosen))); }

void choose_device(App& app, const Profile&, DeviceDone done) {
  auto files = find_files(".xml");
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator(gsdml_dir(), ec)) {
    const std::string n = e.path().filename().string();
    files.erase(std::remove_if(files.begin(), files.end(), [&](const FoundFile& f) { return f.name == n; }), files.end());
    files.push_back({e.path().string(), n, "in use", 0});
  }
  std::vector<std::string> names{"FieldRack's own device"};
  for (const auto& f : files) names.push_back(f.name + "  (" + f.where + ")");
  if (files.empty()) app.toast->show("For another device, put its GSDML file (.xml) on a USB drive or in ~/FieldRack", Toast::Kind::Info, 6000);
  app.pick("GSDML file", names, [&app, files, done](int i) {
    if (i == 0) return choose_head(app, "", done);
    const auto& f = files[static_cast<size_t>(i - 1)];
    std::string text, e;
    profinet::Gsdml g;
    if (!read_file(f.path, text)) return app.error("The file can't be read");
    if (!profinet::parse_gsdml(text, g, e)) return app.error(e);
    if (e = write_file(gsdml_dir() + "/" + f.name, text); !e.empty()) return app.error(e);  // a copy, so the USB drive can go
    choose_head(app, f.name, done);
  });
}

void edit_modules(App& app, const Profile& p, DeviceDone done) {
  profinet::Gsdml g;
  if (!load(app, p.expected.file, g)) return;
  const auto h = std::find_if(g.heads.begin(), g.heads.end(), [&](const profinet::GsdHead& x) {
    return !p.expected.modules.empty() && x.station.modules[0].ident == p.expected.modules[0].ident;
  });
  if (h == g.heads.end()) return app.error("The GSDML file doesn't describe this device any more");
  app.nav->push(std::make_unique<ModulesScreen>(app, *h, p.expected, std::move(done)));
}

}  // namespace fieldrack::ui
