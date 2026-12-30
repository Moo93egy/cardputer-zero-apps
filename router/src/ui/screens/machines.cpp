// The machines behind the Zero.
#include <algorithm>

#include "ui/common.h"

namespace zerorouter::ui {
namespace {
std::string title_of(const json& m) {
  for (const char* k : {"name", "own_name"}) if (const std::string n = m.value(k, ""); !n.empty()) return n;
  const std::string mac = m["mac"], maker = m["maker"];
  return maker.empty() ? mac : maker + " " + mac.substr(std::min<size_t>(9, mac.size()));
}

std::unique_ptr<Screen> make_machine_form(App& app, const json& m) {
  const bool add = m.empty();
  const std::string mac = m.value("mac", "");
  std::vector<Field> f;
  if (add) f.push_back(text_field("mac", "Hardware addr.", "", "Printed on the machine, like 00:1b:1b:12:34:56"));
  f.push_back(text_field("name", "Name", m.value("name", ""), "Others can use it too: line-1.lan"));
  f.push_back(text_field("ip", "Fixed address", m.value("fixed", ""), add || m.value("ip", "").empty() ? "Empty: any free one" : "Empty: any free one. Now " + m.value("ip", "")));
  f.push_back(toggle_field("blocked", "Blocked", m.value("blocked", false), "It gets nothing through the Zero"));
  f.push_back(button_field("save", add ? "Add" : "Save"));
  if (!add && !m.value("here", false)) f.push_back(button_field("wake", "Wake it up"));
  if (m.value("known", false)) f.push_back(button_field("forget", "Forget what I set"));
  if (!add) {
    f.push_back(note_field(mac + (m.value("maker", "").empty() ? "" : "  " + m.value("maker", ""))));
    if (m.value("down", 0.0) + m.value("up", 0.0) > 0) f.push_back(note_field("Since the start: " + size_text(m.value("down", 0.0)) + " down, " + size_text(m.value("up", 0.0)) + " up"));
    if (!m.value("own_name", "").empty()) f.push_back(note_field("Calls itself " + m.value("own_name", "")));
    f.push_back(note_field("A fixed address counts from its next DHCP request on."));
  }
  return std::make_unique<FormScreen>(app, add ? "Add a machine" : title_of(m), std::move(f), [&app, add, mac](FormScreen& fs, const std::string& button) {
    if (button == "wake") {
      return app.ask(fs.alive(), {{"do", "wake"}, {"mac", mac}}, [&fs](json r) { fs.set_status(r.value("ok", false) ? "Called. It needs Wake on LAN switched on." : r.value("error", ""), !r.value("ok", false)); });
    }
    const json n = {{"mac", add ? fs.value("mac") : mac}, {"name", fs.value("name")}, {"ip", fs.value("ip")}, {"blocked", fs.on("blocked")}};
    const bool keep = button != "forget" && (add || n["name"] != "" || n["ip"] != "" || n["blocked"] == true);
    save_form(app, fs, [=](json& c) {
      auto& l = c["machines"];
      if (!add) for (size_t i = l.size(); i-- > 0;) if (l[i]["mac"] == mac) l.erase(i);
      if (keep) l.push_back(n);
    });
  });
}

class MachinesScreen : public LiveList {
 public:
  explicit MachinesScreen(App& app) : LiveList(app, "Machines", "N: add  Enter: change") { list_.set_empty_text("Nobody was seen yet."); }

 protected:
  void refresh() override {
    app_.ask(alive_, {{"do", "machines"}}, [this](json r) {
      loaded();
      if (!r.value("ok", false)) return app_.error(r.value("error", ""));
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      const std::string chosen = i < items_.size() ? items_[i]["mac"].get<std::string>() : "";
      items_ = r["machines"].get<std::vector<json>>();
      std::stable_sort(items_.begin(), items_.end(), [](const json& a, const json& b) { return a["here"].get<bool>() > b["here"].get<bool>(); });
      std::vector<ListView::Row> rows;
      int here = 0;
      for (const auto& m : items_) {
        const bool blocked = m["blocked"], now = m["here"];
        const double rate = m.value("down_rate", 0.0);
        here += now;
        rows.push_back({title_of(m), blocked ? "blocked" : (rate > 5000 ? "\xE2\x96\xBC " + short_speed(rate) + "   " : "") + m["ip"].get<std::string>(), !now, 0, blocked ? color::kBad : 0});
        rows.back().icon = Icon::Machines, rows.back().icon_color = blocked ? color::kBad : now ? color::kGood : color::kStopped;
      }
      list_.set_rows(std::move(rows), true);
      for (size_t n = 0; n < items_.size(); ++n) if (!chosen.empty() && items_[n]["mac"] == chosen) list_.select(static_cast<int>(n));
      foot(std::to_string(here) + " here now, " + std::to_string(items_.size()) + " known");
    });
  }
  void open(size_t i) override {
    if (i < items_.size()) app_.nav->push(make_machine_form(app_, items_[i]));
  }
  bool letter(char c) override {
    if (c != 'n') return false;
    app_.nav->push(make_machine_form(app_, json::object()));
    return true;
  }

 private:
  std::vector<json> items_;
};
}  // namespace

std::unique_ptr<Screen> make_machines_screen(App& app) { return std::make_unique<MachinesScreen>(app); }

}  // namespace zerorouter::ui
