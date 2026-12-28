// The networks behind the Zero.
#include <algorithm>

#include "ui/common.h"

namespace zerorouter::ui {
namespace {
constexpr int kLeases[] = {600, 3600, 28800, 86400};

std::unique_ptr<Screen> make_network_form(App& app, const json& n) {
  const int id = n["id"], lease = n["lease"];
  int which = 0;
  for (int i = 0; i < 4; ++i) if (lease >= kLeases[i]) which = i;
  auto limit = text_field("limit", "Limit, Mbit/s", n["limit"] == 0 ? "" : std::to_string(n["limit"].get<int>()), "For downloads of all machines. Empty: none");
  auto limit_up = text_field("limit_up", "Uploads, Mbit/s", n["limit_up"] == 0 ? "" : std::to_string(n["limit_up"].get<int>()), "For uploads of all machines. Empty: none");
  limit.digits_only = limit_up.digits_only = true;
  auto form = std::make_unique<FormScreen>(app, n["name"], std::vector<Field>{
      text_field("name", "Name", n["name"]), text_field("address", "Zero's address", n["address"], "Machines use it as their router"),
      toggle_field("dhcp", "Give addresses", n["dhcp"], "DHCP. Silent while another server is there"),
      text_field("first", "First address", n["first"], "Empty: chosen for you"), text_field("last", "Last address", n["last"], "Empty: chosen for you"),
      choice_field("lease", "Valid for", {"10 minutes", "1 hour", "8 hours", "1 day"}, which),
      toggle_field("internet", "To internet", n["internet"], "Machines may use the internet side"),
      toggle_field("guest", "For guests", n["guest"], "Only the internet: not the Zero, not others"),
      toggle_field("reach", "To networks", n["reach"], "Machines may reach your other networks"),
      toggle_field("open", "From internet", n["open"], "The internet side may reach all machines"),
      toggle_field("no_gateway", "No router set", n["no_gateway"], "For machines that can't be given a router"), limit, limit_up, button_field("save", "Save"), button_field("remove", "Remove this network")},
      [&app, id](FormScreen& fs, const std::string& button) {
    if (button == "remove") {
      return app.confirm("Remove " + fs.value("name") + "?", "Its ports are free again.", [&app, &fs, id] {
        save_form(app, fs, [id](json& c) {
          auto& l = c["networks"];
          for (size_t i = l.size(); i-- > 0;) if (l[i]["id"] == id) l.erase(i);
        }, "Removed");
      }, true);
    }
    const std::string limit = fs.value("limit"), limit_up = fs.value("limit_up");
    json v = {{"dhcp", fs.on("dhcp")}, {"internet", fs.on("internet")}, {"reach", fs.on("reach")}, {"open", fs.on("open")}, {"no_gateway", fs.on("no_gateway")}, {"lease", kLeases[fs.choice("lease")]},
              {"limit", limit.empty() ? 0 : std::stoi(limit.substr(0, 6))}, {"limit_up", limit_up.empty() ? 0 : std::stoi(limit_up.substr(0, 6))}, {"guest", fs.on("guest")}};
    for (const char* k : {"name", "address", "first", "last"}) v[k] = fs.value(k);
    save_form(app, fs, [id, v](json& c) {
      for (auto& x : c["networks"]) if (x["id"] == id) x.update(v);
    });
  });
  FormScreen* raw = form.get();
  for (const char* k : {"first", "last", "lease"}) raw->field(k)->visible = [raw] { return raw->on("dhcp"); };
  raw->redraw();
  return form;
}

class NetworksScreen : public LiveList {
 public:
  explicit NetworksScreen(App& app) : LiveList(app, "Networks", "N: add  Enter: change") {
    list_.set_empty_text("No network yet. Press N, or give a port a job.");
    fill();
  }

 protected:
  void refresh() override {
    app_.refresh(alive_, [this](bool ok) {
      loaded();
      if (ok) fill();
    });
  }
  void open(size_t i) override {
    if (i < app_.config["networks"].size()) app_.nav->push(make_network_form(app_, app_.config["networks"][i]));
  }
  bool letter(char c) override {
    if (c != 'n') return false;
    const std::string outside = app_.status["outside"]["address"];
    app_.change(alive_, [outside](json& n) { add_network(n, outside); }, [this](const std::string& e) {
      if (!e.empty()) return app_.error(e);
      app_.info("Added. Give it a port on the Ports screen.");
      fill();
      list_.select(list_.size() - 1);
    });
    return true;
  }

 private:
  void fill() {
    if (!app_.config.is_object() || !app_.status.contains("networks")) return;
    std::vector<ListView::Row> rows;
    std::string note = "Every network is kept apart from the others";
    uint32_t c = color::kDim;
    for (const auto& n : app_.status["networks"]) {
      const bool up = n["up"], cables = n["cables"] != 0;
      rows.push_back({n["name"], n["address"], false, up && cables ? color::kGood : app_.status["on"].get<bool>() ? color::kWarn : color::kStopped, 0});
      if (n["dhcp"] == "other") note = n["name"].get<std::string>() + ": another DHCP server is there", c = color::kWarn;
    }
    foot(note, c);
    list_.set_rows(std::move(rows), true);
  }
};
}  // namespace

std::unique_ptr<Screen> make_networks_screen(App& app) { return std::make_unique<NetworksScreen>(app); }

}  // namespace zerorouter::ui
