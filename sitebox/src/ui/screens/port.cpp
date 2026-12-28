// The Ethernet port and the Zero's address on it.
#include <algorithm>

#include "net/ip.h"
#include "ui/app.h"
#include "ui/form.h"

namespace sitebox::ui {
using nlohmann::json;

std::unique_ptr<Screen> make_port_form(App& app) {
  const json& c = app.config;
  const auto ports = app.status["port"].value("all", std::vector<std::string>{});
  std::vector<std::string> names{"the first one"};
  int which = 0;
  for (const auto& p : ports) {
    if (p == c.value("port", "")) which = static_cast<int>(names.size());
    names.push_back(p);
  }
  auto form = std::make_unique<FormScreen>(app, "Ethernet port", std::vector<Field>{
      choice_field("port", "Port", names, which), choice_field("how", "The Zero uses", {"a fixed address", "one from the network"}, c.value("fixed", true) ? 0 : 1, "From the network: a router on the cable gives it"),
      text_field("address", "Fixed address", c.value("address", ""), "Devices reach the Zero here. /24 is the mask 255.255.255.0"), button_field("save", "Save"),
      note_field("SiteBox works on this port only, never on Wi-Fi."), note_field("To hand out addresses the Zero needs a fixed one."),
      note_field("It has it while a service is on and a cable is in.")},
      [&app, ports](FormScreen& fs, const std::string&) {
    json n = {{"port", fs.choice("port") ? ports[static_cast<size_t>(fs.choice("port") - 1)] : ""}, {"fixed", fs.choice("how") == 0}};
    std::string address = fs.value("address");
    uint32_t ip = 0;
    int prefix = 24, moved = 0;
    if (fs.choice("how") == 0) n["address"] = address;
    else address = app.config.value("address", "");
    const bool good = net::address_from_text(address, ip, prefix);
    const auto fits = [=](const std::string& a) {
      uint32_t v = 0;
      return !good || a.empty() || !net::ip_from_text(a, v) || (((v ^ ip) & net::mask_of(prefix)) == 0 && v != ip);
    };
    for (const auto& d : app.config.value("devices", json::array())) moved += !fits(d.value("ip", ""));
    const auto save = [&app, &fs, n, fits] {
      fs.set_busy(true, "Saving...");
      app.change(fs.alive(), [n, fits](json& to) {
        to.update(n);
        // What belonged to the old network goes.
        if (!fits(to["first"]) || !fits(to["last"])) to["first"] = to["last"] = "";
        if (!fits(to["router"])) to["router"] = "";
        for (auto& d : to["devices"]) if (!fits(d["ip"])) d["ip"] = "";
      }, [&app, &fs](const std::string& e) {
        fs.set_busy(false);
        if (!e.empty()) return fs.set_status(e, true);
        app.info("Saved");
        app.nav->pop();
      });
    };
    if (!moved) return save();
    app.confirm("Change the network?", std::to_string(moved) + (moved == 1 ? " device has a chosen address" : " devices have chosen addresses") + " that don't fit the new network. They will get any free one.", save, true);
  });
  FormScreen* raw = form.get();
  raw->field("port")->visible = [ports] { return ports.size() > 1; };
  raw->field("address")->visible = [raw] { return raw->choice("how") == 0; };
  if (ports.size() <= 1) raw->focus("how");
  raw->redraw();
  return form;
}

}  // namespace sitebox::ui
