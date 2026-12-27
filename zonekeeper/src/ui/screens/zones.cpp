// Zones and their records.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "ui/app.h"
#include "ui/form.h"

namespace zonekeeper::ui {
namespace {
using nlohmann::json;

const std::vector<std::string> kTypes = {"A", "AAAA", "CNAME", "MX", "TXT", "SRV", "PTR", "NS", "CAA"};
const std::vector<std::string> kTypeText = {"A: address", "AAAA: IPv6 address", "CNAME: other name for", "MX: mail server", "TXT: text",
                                            "SRV: service", "PTR: name of address", "NS: name server", "CAA: certificates"};
const std::vector<std::string> kHints = {"192.168.1.20", "fd00::20", "nas  or  www.example.com", "10 mail", "Any text",
                                         "priority weight port name: 0 5 443 nas", "nas.home.arpa", "ns2  (only for @)", "0 issue letsencrypt.org"};
const std::vector<uint32_t> kTtl = {0, 60, 300, 3600, 86400};

const json* find_zone(const App& app, const std::string& name) {
  if (!app.config.contains("zones")) return nullptr;
  for (const auto& z : app.config["zones"]) if (z.value("name", "") == name) return &z;
  return nullptr;
}

bool same_entry(const json& a, const json& b) {
  return a.value("name", "") == b.value("name", "") && a.value("type", "") == b.value("type", "") && a.value("value", "") == b.value("value", "");
}

// Finishes a form whose change was sent: back, or what is wrong.
std::function<void(std::string)> close_form(App& app, FormScreen& fs, const std::string& text) {
  return [&app, &fs, text](const std::string& e) {
    fs.set_busy(false);
    if (!e.empty()) return fs.set_status(e, true);
    app.info(text);
    app.nav->pop();
  };
}

std::unique_ptr<Screen> make_record_form(App& app, const std::string& zone, const json& entry) {
  const bool fresh = entry.empty();
  const auto t = std::find(kTypes.begin(), kTypes.end(), entry.value("type", "A"));
  const auto ttl = std::find(kTtl.begin(), kTtl.end(), entry.value("ttl", 0u));
  const json* z = find_zone(app, zone);
  std::vector<Field> f = {
      text_field("name", "Name", entry.value("name", ""), "nas = nas." + zone + ",  @ = the zone, * = all others"),
      choice_field("type", "Type", kTypeText, t == kTypes.end() ? 0 : static_cast<int>(t - kTypes.begin())),
      text_field("value", "Value", entry.value("value", ""), "By type: an address, a name or a text"),
      choice_field("ttl", "Keep for", {"as the zone", "1 minute", "5 minutes", "1 hour", "1 day"}, ttl == kTtl.end() ? 0 : static_cast<int>(ttl - kTtl.begin()),
                   "How long machines remember it" + std::string(z ? ". The zone says " + std::to_string(z->value("ttl", 300u)) + " s" : "")),
      button_field("save", "Save")};
  if (!fresh) f.push_back(button_field("delete", "Delete this record"));
  for (size_t i = 0; i < kTypes.size(); ++i) f.push_back(note_field("Value: " + kHints[i]));
  auto form = std::make_unique<FormScreen>(app, fresh ? "New record in " + zone : zone, std::move(f), [&app, zone, entry, fresh](FormScreen& fs, const std::string& b) {
    json n = {{"name", fs.value("name").empty() ? "@" : fs.value("name")}, {"type", kTypes[static_cast<size_t>(fs.choice("type"))]}, {"value", fs.value("value")},
              {"ttl", kTtl[static_cast<size_t>(fs.choice("ttl"))]}};
    const bool remove = b == "delete";
    if (!remove && fs.value("value").empty()) return fs.set_status("Type a value: " + kHints[static_cast<size_t>(fs.choice("type"))], true);
    fs.set_busy(true, "Saving...");
    app.change(fs.alive(), [zone, entry, fresh, n, remove](json& c) {
      for (auto& k : c["zones"]) {
        if (k["name"] != zone) continue;
        auto& l = k["entries"];
        if (!fresh) for (size_t i = l.size(); i-- > 0;) if (same_entry(l[i], entry)) l.erase(i);
        if (!remove) l.push_back(n);
      }
    }, close_form(app, fs, remove ? "Deleted" : "Saved"));
  });
  // Only the example that fits the chosen type.
  FormScreen* raw = form.get();
  for (size_t i = 0; i < kTypes.size(); ++i) raw->note_visible("Value: " + kHints[i], [raw, i] { return raw->choice("type") == static_cast<int>(i); });
  return form;
}

std::unique_ptr<Screen> make_zone_form(App& app, const std::string& zone) {
  const json* z = zone.empty() ? nullptr : find_zone(app, zone);
  const bool fresh = !z;
  std::string second;
  if (z) for (const auto& s : z->value("secondaries", std::vector<std::string>{})) second += (second.empty() ? "" : " ") + s;
  std::vector<uint32_t> ttls = {60, 300, 3600, 86400};
  std::vector<std::string> names = {"1 minute", "5 minutes", "1 hour", "1 day"};
  const uint32_t own = z ? z->value("ttl", 300u) : 300u;
  if (std::find(ttls.begin(), ttls.end(), own) == ttls.end()) ttls.push_back(own), names.push_back(std::to_string(own) + " s");
  std::vector<Field> f;
  if (fresh) f.push_back(text_field("name", "Zone", app.config.value("zones", json::array()).empty() ? "home.arpa" : "", "home.arpa is reserved for home networks"));
  f.push_back(choice_field("ttl", "Keep for", names, static_cast<int>(std::find(ttls.begin(), ttls.end(), own) - ttls.begin()), "How long machines remember an answer"));
  f.push_back(text_field("second", "Secondaries", second, "Addresses of servers that copy this zone"));
  f.push_back(button_field("save", fresh ? "Make the zone" : "Save"));
  if (!fresh) f.push_back(button_field("export", "Write a zone file"));
  if (!fresh) f.push_back(button_field("delete", "Delete the zone"));
  return std::make_unique<FormScreen>(app, fresh ? "New zone" : zone, std::move(f), [&app, zone, fresh, ttls](FormScreen& fs, const std::string& b) {
    if (b == "export") {
      app.ask(fs.alive(), {{"do", "export"}, {"zone", zone}}, [&app, zone](json r) {
        if (!r.value("ok", false)) return app.error(r.value("error", ""));
        const char* home = std::getenv("HOME");
        const std::string dir = std::string(home && *home ? home : "/tmp") + "/ZoneKeeper";
        std::string file = zone;
        std::replace(file.begin(), file.end(), '/', '-');
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        std::ofstream out(dir + "/" + file + ".zone");
        out << r.value("text", "");
        out.close();
        if (out) app.info("Written to ~/ZoneKeeper/" + file + ".zone");
        else app.error("The file could not be written");
      });
      return;
    }
    if (b == "delete") {
      app.confirm("Delete " + zone + "?", "All its records go too. Machines in it stay known, but lose their name.", [&app, &fs, zone] {
        app.change(fs.alive(), [zone](json& c) {
          auto& l = c["zones"];
          for (size_t i = l.size(); i-- > 0;) if (l[i]["name"] == zone) l.erase(i);
          for (auto& m : c["machines"]) if (m["zone"] == zone) m["zone"] = "", m["name"] = "";
        }, [&app](const std::string& e) {
          if (!e.empty()) return app.error(e);
          app.info("Deleted");
          app.nav->pop();  // the form
          app.nav->pop();  // the zone
        });
      }, true);
      return;
    }
    std::vector<std::string> second_list;
    std::stringstream ss(fs.value("second"));
    for (std::string s; ss >> s;) {
      while (!s.empty() && s.back() == ',') s.pop_back();
      if (!s.empty()) second_list.push_back(s);
    }
    const std::string name = fresh ? fs.value("name") : zone;
    const uint32_t ttl = ttls[static_cast<size_t>(fs.choice("ttl"))];
    fs.set_busy(true, "Saving...");
    app.change(fs.alive(), [name, fresh, ttl, second_list](json& c) {
      if (fresh) c["zones"].push_back({{"name", name}, {"ttl", ttl}, {"secondaries", second_list}, {"entries", json::array()}});
      else for (auto& k : c["zones"]) if (k["name"] == name) k["ttl"] = ttl, k["secondaries"] = second_list;
    }, close_form(app, fs, "Saved"));
  });
}

// The records of one zone, with the names of machines in it.
class ZoneScreen : public Screen {
 public:
  ZoneScreen(App& app, std::string zone) : Screen(app), zone_(std::move(zone)), header_(root_, app.fonts, zone_), list_(root_, app.fonts, 4, 21, 312, 133, 19) {
    lv_obj_t* foot = make_label(root_, app.fonts.small, color::kDim, "Enter: change   N: new record   P: zone settings");
    lv_obj_set_pos(foot, 6, 155);
    list_.set_empty_text("No records yet.\nPress N for a new one.");
  }
  void on_show() override { fill(); }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      if (i >= rows_.size()) return true;
      if (rows_[i].machine) app_.nav->push(make_machine_form(app_, rows_[i].data));
      else app_.nav->push(make_record_form(app_, zone_, rows_[i].data));
      return true;
    }
    if (k.key == Key::Char) {
      const int c = std::tolower(static_cast<unsigned char>(k.ch));
      if (c == 'n') return app_.nav->push(make_record_form(app_, zone_, json::object())), true;
      if (c == 'p') return app_.nav->push(make_zone_form(app_, zone_)), true;
    }
    return list_.handle_key(k);
  }

 private:
  struct Item {
    bool machine;
    json data;
  };
  void fill() {
    rows_.clear();
    const json* z = find_zone(app_, zone_);
    if (!z) return;
    for (const auto& e : (*z)["entries"]) rows_.push_back({false, e});
    for (json m : app_.config.value("machines", json::array())) {
      if (m.value("name", "").empty() || m.value("zone", "") != zone_) continue;
      m["saved"] = true;
      rows_.push_back({true, m});
    }
    std::stable_sort(rows_.begin(), rows_.end(), [](const Item& a, const Item& b) { return a.data.value("name", "") < b.data.value("name", ""); });
    std::vector<ListView::Row> rows;
    for (const auto& i : rows_) {
      std::string v = i.machine ? "A  " + i.data.value("ip", "") : i.data.value("type", "") + "  " + i.data.value("value", "");
      if (v.size() > 30) v = v.substr(0, 28) + "...";
      rows.push_back({i.data.value("name", ""), v, false, i.machine ? color::kGood : color::kAccent, 0});
    }
    list_.set_rows(std::move(rows), true);
    header_.set_hint("serial " + std::to_string(z->value("serial", 0u)));
  }

  std::string zone_;
  Header header_;
  ListView list_;
  std::vector<Item> rows_;
};

class ZonesScreen : public Screen {
 public:
  explicit ZonesScreen(App& app) : Screen(app), header_(root_, app.fonts, "Zones"), list_(root_, app.fonts, 4, 21, 312, 133, 19) {
    lv_obj_t* foot = make_label(root_, app.fonts.small, color::kDim, "Enter: records   N: new zone");
    lv_obj_set_pos(foot, 6, 155);
    list_.set_empty_text("No zones yet. A zone is the common end of\nyour names, like home.arpa. Press N.");
  }
  void on_show() override {
    std::vector<ListView::Row> rows;
    names_.clear();
    for (const auto& z : app_.config.value("zones", json::array())) {
      size_t n = z.value("entries", json::array()).size();
      for (const auto& m : app_.config.value("machines", json::array())) n += !m.value("name", "").empty() && m.value("zone", "") == z.value("name", "");
      names_.push_back(z.value("name", ""));
      rows.push_back({names_.back(), std::to_string(n) + (n == 1 ? " name" : " names"), false, 0, 0});
    }
    list_.set_rows(std::move(rows), true);
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      if (i < names_.size()) app_.nav->push(std::make_unique<ZoneScreen>(app_, names_[i]));
      return true;
    }
    if (k.key == Key::Char && std::tolower(static_cast<unsigned char>(k.ch)) == 'n') {
      app_.nav->push(make_zone_form(app_, ""));
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  Header header_;
  ListView list_;
  std::vector<std::string> names_;
};

}  // namespace

std::unique_ptr<Screen> make_zones_screen(App& app) { return std::make_unique<ZonesScreen>(app); }

}  // namespace zonekeeper::ui
