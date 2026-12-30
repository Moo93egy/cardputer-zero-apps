// Port forwards, 1:1 addresses and names.
#include "ui/common.h"

namespace zerorouter::ui {
namespace {
int port_of(FormScreen& fs, const char* id) {
  const std::string v = fs.value(id);
  return v.empty() ? 0 : std::stoi(v.substr(0, 6));
}
Field digits(Field f) {
  f.digits_only = true;
  return f;
}
std::string port_text(const json& e, const char* k) { return e.contains(k) ? std::to_string(e[k].get<int>()) : ""; }

EntryKind forwards() {
  return {"Port forwards", "forwards", "None yet. Press N to add one.", "A port on the internet side leads to one machine",
          [](const json& e) {
            const std::string name = e["name"];
            return ListView::Row{(name.empty() ? "" : name + ": ") + (e["udp"].get<bool>() ? "UDP " : "TCP ") + port_text(e, "port"), e["ip"].get<std::string>() + ":" + port_text(e, "to"), false, 0, 0};
          },
          [](const json& e) {
            return std::vector<Field>{text_field("name", "Name", e.value("name", ""), "Only for you"), choice_field("kind", "Kind", {"TCP", "UDP"}, e.value("udp", false) ? 1 : 0),
                                      digits(text_field("port", "Port outside", port_text(e, "port"), "Others use it on the Zero's address")), text_field("ip", "Machine", e.value("ip", ""), "Its address, like 192.168.10.20"),
                                      digits(text_field("to", "Its port", port_text(e, "to"), "Empty: the same"))};
          },
          [](FormScreen& fs) { return json{{"name", fs.value("name")}, {"udp", fs.choice("kind") == 1}, {"port", port_of(fs, "port")}, {"ip", fs.value("ip")}, {"to", port_of(fs, "to")}}; }};
}
EntryKind maps() {
  return {"1:1 addresses", "maps", "None yet. Press N to add one.", "Each address outside stands for one machine inside",
          [](const json& e) { return ListView::Row{e["outside"], e["inside"], false, 0, 0}; },
          [](const json& e) {
            return std::vector<Field>{text_field("outside", "Outside", e.value("outside", ""), "One address, or a network like 10.0.50.0/24"),
                                      text_field("inside", "Inside", e.value("inside", ""), "One machine, or the same size of network")};
          },
          [](FormScreen& fs) { return json{{"outside", fs.value("outside")}, {"inside", fs.value("inside")}}; }};
}
EntryKind names() {
  return {"Names", "names", "None yet. Press N to add one.", "The Zero answers these names for the machines",
          [](const json& e) { return ListView::Row{e["name"], e["ip"], false, 0, 0}; },
          [](const json& e) { return std::vector<Field>{text_field("name", "Name", e.value("name", ""), "Like nas.home"), text_field("ip", "Address", e.value("ip", ""), "0.0.0.0 blocks the name")}; },
          [](FormScreen& fs) { return json{{"name", fs.value("name")}, {"ip", fs.value("ip")}}; }};
}

class RulesScreen : public LiveList {
 public:
  explicit RulesScreen(App& app) : LiveList(app, "Rules", "Enter: open") {
    foot("What may pass is set per network");
    fill();
  }

 protected:
  void refresh() override {
    loaded();
    fill();
  }
  void open(size_t i) override {
    if (i < 3) return app_.nav->push(make_entries_screen(app_, i == 0 ? forwards() : i == 1 ? maps() : names()));
    app_.ask(alive_, {{"do", "rules"}}, [this](json r) { app_.show_text("Firewall rules", r.value("ok", false) ? r["text"].get<std::string>() : r.value("error", "")); });
  }

 private:
  void fill() {
    const auto count = [&](const char* k) { return std::to_string(app_.config[k].size()); };
    std::vector<ListView::Row> rows{{"Port forwards", count("forwards"), false, 0, 0}, {"1:1 addresses", count("maps"), false, 0, 0}, {"Names", count("names"), false, 0, 0}, {"All firewall rules as text", "", false, 0, 0}};
    const Icon icons[] = {Icon::Rules, Icon::Networks, Icon::Globe, Icon::Events};
    for (size_t i = 0; i < rows.size(); ++i) rows[i].icon = icons[i], rows[i].icon_color = color::kAccent;
    list_.set_rows(std::move(rows), true);
  }
};
}  // namespace

std::unique_ptr<Screen> make_rules_screen(App& app) { return std::make_unique<RulesScreen>(app); }

}  // namespace zerorouter::ui
