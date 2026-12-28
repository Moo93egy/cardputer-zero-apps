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

std::unique_ptr<Screen> make_protocol_form(App& app) {
  const json d = app.config["dyn"];
  int which = 0;
  for (int i = 0; i < 4; ++i) if (d["protocol"] == kProtocols[i]) which = i;
  const auto number = [](const char* id, const char* label, const json& v, const char* hint) {
    Field f = text_field(id, label, std::to_string(v.get<int64_t>()), hint);
    f.digits_only = true;
    return f;
  };
  auto form = std::make_unique<FormScreen>(app, "Routing protocol", std::vector<Field>{
      choice_field("protocol", "Protocol", {"off", "OSPF", "BGP", "RIP"}, which, "Routers tell each other their networks"), text_field("area", "Area", d["area"], "The same as the neighbour's"),
      number("own_as", "Own AS", d["own_as"], ""), text_field("peer", "Neighbour", d["peer"], "Its address"), number("peer_as", "Neighbour's AS", d["peer_as"], ""),
      text_field("key", "Key", d["key"], "The same on both sides. Empty: none"), number("hello", "Hello, s", d["hello"], "The same as the neighbour's"), number("dead", "Dead, s", d["dead"], "The same as the neighbour's"),
      toggle_field("announce", "Tell mine", d["announce"], "Announces the networks behind the Zero"), toggle_field("inside", "Behind too", d["inside"], "Neighbours may also be behind the Zero"),
      button_field("save", "Save"), note_field("Works with FRRouting. Install it once in a terminal:"), note_field("sudo /usr/share/zerorouter/setup-frr")},
      [&app](FormScreen& fs, const std::string&) {
    json n = {{"protocol", kProtocols[fs.choice("protocol")]}, {"announce", fs.on("announce")}, {"inside", fs.on("inside")}};
    for (const char* k : {"area", "peer", "key"}) n[k] = fs.value(k);
    for (const char* k : {"own_as", "peer_as", "hello", "dead"}) {
      const std::string v = fs.value(k);
      n[k] = v.empty() ? int64_t{0} : static_cast<int64_t>(std::stoll(v.substr(0, 11)));
    }
    save_form(app, fs, [n](json& c) { c["dyn"].update(n); });
  });
  FormScreen* raw = form.get();
  const auto only = [raw](std::vector<const char*> ids, std::vector<int> when) {
    for (const char* k : ids) raw->field(k)->visible = [raw, when] { return std::find(when.begin(), when.end(), raw->choice("protocol")) != when.end(); };
  };
  only({"area", "hello", "dead"}, {1}), only({"own_as", "peer", "peer_as"}, {2}), only({"key", "announce"}, {1, 2, 3}), only({"inside"}, {1, 3});
  raw->redraw();
  return form;
}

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
    else if (i == 1) app_.nav->push(make_protocol_form(app_));
    else if (!note_.empty()) app_.show_text("Routing protocol", note_);
  }

 private:
  void fill(const json& r) {
    const std::string p = app_.config["dyn"]["protocol"];
    std::vector<ListView::Row> rows{{"Fixed routes", std::to_string(app_.config["routes"].size()), false, 0, 0},
                                    {"Routing protocol", p == "off" ? "off" : p == "ospf" ? "OSPF" : p == "bgp" ? "BGP" : "RIP", false, 0, p == "off" ? 0 : color::kAccent}};
    for (const auto& n : r.value("neighbours", json::array())) {
      const bool good = n["good"];
      rows.push_back({"Neighbour " + n["who"].get<std::string>(), n["state"], false, good ? color::kGood : color::kWarn, 0});
    }
    for (const auto& x : r.value("routes", json::array())) {
      const std::string via = x["via"], how = x["how"];
      rows.push_back({x["to"] == "default" ? "Everything else" : x["to"].get<std::string>(), (via.empty() ? "" : via + ", ") + how, how == "connected", 0, 0});
    }
    note_ = r.value("note", "");
    foot(note_.empty() ? "Below: the routes in use" : note_, note_.empty() ? color::kDim : color::kBad);
    list_.set_rows(std::move(rows), true);
  }
  std::string note_;
};
}  // namespace

std::unique_ptr<Screen> make_routes_screen(App& app) { return std::make_unique<RoutesScreen>(app); }

}  // namespace zerorouter::ui
