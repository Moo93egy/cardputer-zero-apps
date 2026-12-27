// The machines on the network: names, addresses, what each may ask.
#include <algorithm>
#include <cctype>

#include "ui/app.h"
#include "ui/form.h"

namespace zonekeeper::ui {
namespace {
using nlohmann::json;

std::vector<std::string> zone_names(const App& app) {
  std::vector<std::string> v;
  for (const auto& z : app.config.value("zones", json::array())) {
    const std::string n = z.value("name", "");
    if (n.size() < 13 || n.compare(n.size() - 13, 13, ".in-addr.arpa") != 0) v.push_back(n);
  }
  return v;
}

class MachinesScreen : public Screen {
 public:
  explicit MachinesScreen(App& app) : Screen(app), header_(root_, app.fonts, "Machines"), list_(root_, app.fonts, 4, 21, 312, 133, 19) {
    foot_ = make_label(root_, app.fonts.small, color::kDim, "Enter: name and rules   S: search   A: add");
    lv_obj_set_pos(foot_, 6, 155);
    list_.set_empty_text("Loading...");
  }
  void on_show() override { refresh(); }
  void tick(uint32_t now) override {
    if (now - last_ >= (searching_ ? 700u : 3000u)) refresh();
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      if (i < machines_.size()) app_.nav->push(make_machine_form(app_, machines_[i]));
      return true;
    }
    if (k.key == Key::Char) {
      const int c = std::tolower(static_cast<unsigned char>(k.ch));
      if (c == 's') {
        searching_ = true;
        header_.set_hint("searching...");
        app_.ask(alive_, {{"do", "search"}}, [this](json r) {
          if (!r.value("ok", false)) app_.error(r.value("error", ""));
          else if (r.value("addresses", 0) == 0) app_.info("No network here that can be searched");
          refresh();
        });
        return true;
      }
      if (c == 'a') {
        app_.nav->push(make_machine_form(app_, json::object()));
        return true;
      }
    }
    return list_.handle_key(k);
  }

 private:
  void refresh() {
    last_ = app_.now;
    if (loading_) return;
    loading_ = true;
    app_.ask(alive_, {{"do", "machines"}}, [this](json r) {
      loading_ = false;
      if (!r.value("ok", false)) {
        list_.set_empty_text(r.value("error", ""));
        return;
      }
      searching_ = r.value("searching", false);
      const std::string selected = current();
      const int64_t now = r.value("now", int64_t{0});
      machines_ = r["machines"].get<std::vector<json>>();
      // Named ones first, by name; then by address.
      const auto order = [](const json& m) {
        std::string ip;
        std::string part;
        for (const char ch : m.value("ip", "") + ".") {
          if (ch != '.') part += ch;
          else ip += std::string(3 - std::min<size_t>(part.size(), 3), '0') + part, part.clear();
        }
        const std::string n = m.value("name", "");
        return n.empty() ? "2" + ip : "1" + n;
      };
      std::sort(machines_.begin(), machines_.end(), [&](const json& a, const json& b) { return order(a) < order(b); });
      std::vector<ListView::Row> rows;
      int select = 0;
      for (size_t i = 0; i < machines_.size(); ++i) {
        const json& m = machines_[i];
        const std::string name = m.value("name", ""), hint = m.value("hint", ""), answers = m.value("answers", "all");
        const bool asked = now - m.value("last_question", int64_t{0}) < 600, seen = now - m.value("last_seen", int64_t{0}) < 600;
        ListView::Row row;
        row.text = !name.empty() ? name : !hint.empty() ? hint : m.value("mac", "").empty() ? m.value("ip", "") : m.value("mac", "");
        row.dim = name.empty();
        row.right = (answers == "local" ? "own zones only  " : answers == "none" ? "no answers  " : "") + m.value("ip", "");
        row.dot = answers == "none" ? color::kBad : asked ? color::kGood : seen ? color::kInfo : color::kStopped;
        rows.push_back(row);
        if (id(m) == selected) select = static_cast<int>(i);
      }
      list_.set_empty_text("No machine seen yet.\nPress S to search the network.");
      list_.set_rows(std::move(rows), true);
      if (!machines_.empty()) list_.select(select);
      header_.set_hint(searching_ ? "searching..." : std::to_string(machines_.size()));
    });
  }
  static std::string id(const json& m) { return m.value("mac", "").empty() ? m.value("ip", "") : m.value("mac", ""); }
  std::string current() const {
    const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
    return i < machines_.size() ? id(machines_[i]) : "";
  }

  Header header_;
  ListView list_;
  lv_obj_t* foot_;
  std::vector<json> machines_;
  uint32_t last_ = 0;
  bool loading_ = false, searching_ = false;
};

}  // namespace

std::unique_ptr<Screen> make_machines_screen(App& app) { return std::make_unique<MachinesScreen>(app); }

std::unique_ptr<Screen> make_machine_form(App& app, const json& m) {
  const bool fresh = m.empty(), saved = m.value("saved", false);
  const std::string mac = m.value("mac", ""), ip = m.value("ip", ""), name = m.value("name", ""), zone = m.value("zone", ""), answers = m.value("answers", "all");
  auto zones = zone_names(app);
  const auto at = std::find(zones.begin(), zones.end(), zone);
  const int zi = at == zones.end() ? 0 : static_cast<int>(at - zones.begin());
  if (zones.empty()) zones = {"(make a zone first)"};
  std::vector<Field> f = {
      text_field("name", "Name", name.empty() && !fresh && !saved ? m.value("hint", "") : name, "Other machines find it as name.zone"),
      choice_field("zone", "Zone", zones, zi),
      text_field("ip", "Address", ip, "Like 192.168.1.20")};
  if (!mac.empty()) f.push_back(toggle_field("follow", "Follow", m.value("follow", true), "When its address changes, change the name's too"));
  f.push_back(choice_field("answers", "May ask for", {"every name", "own zones only", "nothing"}, answers == "none" ? 2 : answers == "local" ? 1 : 0,
                           "Not a firewall: it can ask another server"));
  f.push_back(button_field("save", "Save"));
  if (!fresh) f.push_back(button_field("questions", "What it asked"));
  if (saved) f.push_back(button_field("forget", "Forget this machine"));
  if (!mac.empty()) f.push_back(note_field("Hardware address " + mac));
  if (!fresh) f.push_back(note_field(std::to_string(m.value("questions", 0)) + " questions since the server started"));

  return std::make_unique<FormScreen>(app, fresh ? "Add a machine" : name.empty() ? ip : name, std::move(f),
                                      [&app, mac, ip, name](FormScreen& fs, const std::string& b) {
    if (b == "questions") {
      app.nav->push(make_questions_screen(app, ip, name.empty() ? ip : name));
      return;
    }
    const auto same = [mac, ip](const json& k) { return mac.empty() ? k.value("mac", "").empty() && k.value("ip", "") == ip : k.value("mac", "") == mac; };
    const bool forget = b == "forget";
    json n = {{"mac", mac}, {"name", fs.value("name")}, {"zone", fs.value("name").empty() ? "" : fs.choice_text("zone")}, {"ip", fs.value("ip")},
              {"follow", mac.empty() || fs.on("follow")}, {"answers", fs.choice("answers") == 2 ? "none" : fs.choice("answers") == 1 ? "local" : "all"}};
    // Without a name and without a rule there is nothing to remember.
    const bool keep = !forget && !(n["name"] == "" && n["answers"] == "all");
    if (!keep && !forget && ip.empty()) return fs.set_status("Type a name", true);
    fs.set_busy(true, "Saving...");
    app.change(fs.alive(), [same, n, keep](json& c) {
      auto& l = c["machines"];
      for (size_t i = l.size(); i-- > 0;) if (same(l[i])) l.erase(i);
      if (keep) l.push_back(n);
    }, [&app, &fs](const std::string& e) {
      fs.set_busy(false);
      if (!e.empty()) return fs.set_status(e, true);
      app.info("Saved");
      app.nav->pop();
    });
  });
}

}  // namespace zonekeeper::ui
