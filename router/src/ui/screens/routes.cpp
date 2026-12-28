// Fixed routes, and the routing protocols of FRRouting.
#include "ui/common.h"

namespace zerorouter::ui {
namespace {
const char* const kProtocols[] = {"off", "ospf", "bgp", "rip"};

EntryKind fixed() {
  return {"Fixed routes", "routes", "None yet. Press N to add one.", "For networks behind another router",
          [](const json& e) { return ListView::Row{e["to"], "via " + e["via"].get<std::string>(), false, 0, 0}; },
          [](const json& e) { return std::vector<Field>{text_field("to", "Network", e.value("to", ""), "Like 10.20.0.0/16"), text_field("via", "Next router", e.value("via", ""), "In a network the Zero is connected to")}; },
          [](FormScreen& fs) { return json{{"to", fs.value("to")}, {"via", fs.value("via")}}; }};
}

Field number(const char* id, const char* label, const json& d, const char* hint) {
  Field f = text_field(id, label, std::to_string(d[id].get<int64_t>()), hint);
  f.digits_only = true;
  return f;
}
// Saves the numbers and texts of a form, and what `also` holds.
void save_dyn(App& app, FormScreen& fs, const std::vector<const char*>& numbers, const std::vector<const char*>& texts, json also = json::object()) {
  for (const char* k : texts) also[k] = fs.value(k);
  for (const char* k : numbers) also[k] = fs.value(k).empty() ? int64_t{0} : static_cast<int64_t>(std::stoll(fs.value(k).substr(0, 11)));
  save_form(app, fs, [also](json& c) { c["dyn"].update(also); });
}

std::unique_ptr<Screen> make_bgp_form(App& app) {
  const json d = app.config["dyn"];
  return std::make_unique<FormScreen>(app, "BGP neighbour", std::vector<Field>{number("own_as", "Own AS", d, ""), text_field("peer", "Neighbour", d["peer"], "Its address"), number("peer_as", "Neighbour's AS", d, ""), button_field("save", "Save")},
                                      [&app](FormScreen& fs, const std::string&) { save_dyn(app, fs, {"own_as", "peer_as"}, {"peer"}, {{"protocol", "bgp"}}); });
}
std::unique_ptr<Screen> make_ospf_form(App& app) {
  const json d = app.config["dyn"];
  return std::make_unique<FormScreen>(app, "Area and timers", std::vector<Field>{text_field("area", "Area", d["area"], "The same as the neighbour's"), number("hello", "Hello, s", d, "The same as the neighbour's"), number("dead", "Dead, s", d, "The same as the neighbour's"), button_field("save", "Save")},
                                      [&app](FormScreen& fs, const std::string&) { save_dyn(app, fs, {"hello", "dead"}, {"area"}); });
}
std::unique_ptr<Screen> make_key_form(App& app) {
  return std::make_unique<FormScreen>(app, "Key", std::vector<Field>{text_field("key", "Key", app.config["dyn"]["key"], "The same on both sides. Empty: none"), button_field("save", "Save")},
                                      [&app](FormScreen& fs, const std::string&) { save_dyn(app, fs, {}, {"key"}); });
}
std::unique_ptr<Screen> make_announce_form(App& app) {
  const json d = app.config["dyn"];
  std::vector<Field> f{toggle_field("announce", "Tell mine", d["announce"], "Announces the networks behind the Zero")};
  const bool inside = d["protocol"] != "bgp";
  if (inside) f.push_back(toggle_field("inside", "Behind too", d["inside"], "Neighbours may also be behind the Zero"));
  f.push_back(button_field("save", "Save"));
  return std::make_unique<FormScreen>(app, "What is told to whom", std::move(f), [&app, inside](FormScreen& fs, const std::string&) {
    json also = {{"announce", fs.on("announce")}};
    if (inside) also["inside"] = fs.on("inside");
    save_dyn(app, fs, {}, {}, also);
  });
}

std::string protocol_text(const App& app) {
  const std::string p = app.config["dyn"]["protocol"];
  return p == "ospf" ? "OSPF" : p == "bgp" ? "BGP" : p == "rip" ? "RIP" : "off";
}

std::unique_ptr<Screen> make_protocol_menu(App& app) {
  return make_menu_screen(app, [&app](const Worker::Alive& alive) {
    const json d = app.config["dyn"];
    const std::string p = d["protocol"];
    Menu m{"Routing protocol", "Routers tell each other their networks", {}};
    m.lines.push_back({"Protocol", protocol_text(app), Icon::Routes, [&app, alive, p] {
      int now = 0;
      for (int i = 0; i < 4; ++i) if (p == kProtocols[i]) now = i;
      app.nav->push(make_picker_screen(app, "Protocol", {"off", "OSPF", "BGP", "RIP"}, [&app, alive, now](int to) {
        if (to == now) return;
        if (to == 2) return app.nav->push(make_bgp_form(app));  // needs a neighbour first
        save_now(app, alive, [to](json& c) { c["dyn"]["protocol"] = kProtocols[to]; });
      }, now));
    }});
    if (p == "ospf") m.lines.push_back({"Area and timers", d["area"], Icon::Networks, [&app] { app.nav->push(make_ospf_form(app)); }});
    if (p == "bgp") m.lines.push_back({"Neighbour", d["peer"], Icon::Router, [&app] { app.nav->push(make_bgp_form(app)); }});
    if (p != "off") {
      m.lines.push_back({"Key", d["key"] == "" ? "none" : "set", Icon::Rules, [&app] { app.nav->push(make_key_form(app)); }});
      m.lines.push_back({"What is told to whom", d["announce"].get<bool>() ? "my networks" : "nothing", Icon::Settings, [&app] { app.nav->push(make_announce_form(app)); }});
    }
    m.lines.push_back({"What it needs", "", Icon::Bolt, [&app] {
      app.show_text("What it needs", "OSPF, BGP and RIP work with FRRouting. Install it once, in a terminal on the Zero:\n sudo /usr/share/zerorouter/setup-frr\n\nIt needs about 50 MB of memory while it runs.");
    }});
    return m;
  });
}

// The neighbours, or the routes in use.
class FoundScreen : public LiveList {
 public:
  FoundScreen(App& app, bool routes) : LiveList(app, routes ? "Routes in use" : "Neighbours", ""), routes_(routes) { list_.set_empty_text(routes ? "None. Is the router on?" : "Nobody yet."); }

 protected:
  void refresh() override {
    app_.ask(alive_, {{"do", "routes"}}, [this](json r) {
      loaded();
      if (!r.value("ok", false)) return app_.error(r.value("error", ""));
      std::vector<ListView::Row> rows;
      if (!routes_) {
        for (const auto& n : r["neighbours"]) rows.push_back({n["who"], n["state"], false, n["good"].get<bool>() ? color::kGood : color::kWarn, 0});
      } else {
        for (const auto& x : r["routes"]) {
          const std::string via = x["via"], how = x["how"];
          rows.push_back({x["to"] == "default" ? "Everything else" : x["to"].get<std::string>(), (via.empty() ? "" : via + ", ") + how, how == "connected", 0, 0});
        }
      }
      list_.set_rows(std::move(rows), true);
    });
  }
  void open(size_t) override {}

 private:
  bool routes_;
};

class RoutesScreen : public LiveList {
 public:
  explicit RoutesScreen(App& app) : LiveList(app, "Routes", "Enter: open") { fill(json::object()); }

 protected:
  void refresh() override {
    app_.ask(alive_, {{"do", "routes"}}, [this](json r) {
      loaded();
      if (r.value("ok", false)) fill(r);
      else app_.error(r.value("error", ""));
    });
  }
  void open(size_t i) override {
    if (i == 0) app_.nav->push(make_entries_screen(app_, fixed()));
    else if (i == 1) app_.nav->push(make_protocol_menu(app_));
    else if (i == 2) app_.nav->push(std::make_unique<FoundScreen>(app_, true));
    else if (note_.empty()) app_.nav->push(std::make_unique<FoundScreen>(app_, false));
    else app_.show_text("Routing protocol", note_);
  }

 private:
  void fill(const json& r) {
    const bool off = app_.config["dyn"]["protocol"] == "off";
    const auto count = [&](const char* k) { return std::to_string(r.value(k, json::array()).size()); };
    std::vector<ListView::Row> rows{{"Fixed routes", std::to_string(app_.config["routes"].size()), false, 0, 0}, {"Routing protocol", protocol_text(app_), false, 0, off ? 0 : color::kAccent}, {"Routes in use", count("routes"), false, 0, 0}};
    const Icon icons[] = {Icon::Routes, Icon::Router, Icon::Events, Icon::Networks};
    if (!off) rows.push_back({"Neighbours", count("neighbours"), false, 0, 0});
    for (size_t i = 0; i < rows.size(); ++i) rows[i].icon = icons[i], rows[i].icon_color = color::kAccent;
    note_ = off ? "" : r.value("note", "");
    foot(note_, color::kBad);
    list_.set_rows(std::move(rows), true);
  }
  std::string note_;
};
}  // namespace

std::unique_ptr<Screen> make_routes_screen(App& app) { return std::make_unique<RoutesScreen>(app); }

}  // namespace zerorouter::ui
