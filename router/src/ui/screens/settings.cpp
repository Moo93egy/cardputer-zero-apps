// What fits nowhere else: how much the app shows, start with the Zero, name servers, and who may open the web page.
#include "ui/common.h"

namespace zerorouter::ui {
namespace {
const char* const kServers[] = {"", "9.9.9.9, 149.112.112.112", "1.1.1.1, 1.0.0.1", "1.1.1.3, 1.0.0.3"};
}

std::unique_ptr<Screen> make_settings_screen(App& app) {
  const json &c = app.config, &w = c["web"];
  const std::string dns = c.value("dns", "");
  int which = 4;
  for (int i = 0; i < 4; ++i) if (dns == kServers[i]) which = i;
  auto port = text_field("port", "Web page port", std::to_string(w["port"].get<int>()), "80 is the usual one");
  port.digits_only = true;
  std::vector<Field> f{choice_field("mode", "Show", {"Simple", "Advanced: everything"}, app.advanced() ? 1 : 0, "Your settings stay as they are"),
                       toggle_field("boot", "At start", c["boot"], "The router starts with the Zero"),
                       choice_field("dns", "Name servers", {"of the internet side", "Quad9, blocks malware", "Cloudflare", "Cloudflare for families", "my own"}, which, "Who answers for names like example.com"),
                       text_field("own", "My own", which == 4 ? dns : "", "One to three addresses, like 9.9.9.9"),
                       toggle_field("probe", "Internet check", c["probe"], "Opens a connection to 1.1.1.1 every 30 s"),
                       toggle_field("tailnet", "Tailscale in", c["tailnet"], "Your Tailscale network may reach machines"),
                       port, toggle_field("outside", "Page: internet", w["outside"], "Also from the internet side. Not encrypted!"),
                       toggle_field("tailscale", "Page: Tailscale", w["tailscale"], "Also from your Tailscale network"),
                       button_field("save", "Save"), note_field("ZeroRouter " ZEROROUTER_VERSION)};
  auto form = std::make_unique<FormScreen>(app, "Settings", std::move(f), [&app](FormScreen& fs, const std::string&) {
    const std::string port = fs.value("port");
    const int d = fs.choice("dns");
    const json top = {{"advanced", fs.choice("mode") == 1}, {"boot", fs.on("boot")}, {"tailnet", fs.on("tailnet")}, {"probe", fs.on("probe")}, {"dns", d == 4 ? fs.value("own") : kServers[d]}};
    const json web = {{"port", port.empty() ? 80 : std::stoi(port.substr(0, 6))}, {"outside", fs.on("outside")}, {"tailscale", fs.on("tailscale")}};
    save_form(app, fs, [top, web](json& n) { n.update(top), n["web"].update(web); });
  });
  FormScreen* raw = form.get();
  for (const char* k : {"probe", "tailnet", "port", "outside", "tailscale"}) raw->field(k)->visible = [raw] { return raw->choice("mode") == 1; };
  raw->field("own")->visible = [raw] { return raw->choice("dns") == 4; };
  raw->redraw();
  return form;
}

}  // namespace zerorouter::ui
