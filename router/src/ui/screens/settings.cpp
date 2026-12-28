// The web page, and when the router starts.
#include "ui/common.h"

namespace zerorouter::ui {

std::unique_ptr<Screen> make_settings_screen(App& app) {
  const json &c = app.config, &w = c["web"];
  const bool has = app.status["web"]["password"];
  auto port = text_field("port", "Port", std::to_string(w["port"].get<int>()), "80 is the usual one");
  port.digits_only = true;
  std::vector<Field> f{toggle_field("web", "Web page", w["on"], "Manage the router from a browser"), password_field("password", has ? "New password" : "Password", has ? "Empty: stays as it is" : "8 characters or more"),
                       port, toggle_field("outside", "From internet", w["outside"], "Also from the internet side. Not encrypted!"), toggle_field("tailscale", "Tailscale", w["tailscale"], "Also from your Tailscale network"),
                       toggle_field("boot", "At start", c["boot"], "The router starts with the Zero"), toggle_field("tailnet", "Tailscale in", c["tailnet"], "Your Tailscale network may reach machines"), button_field("save", "Save")};
  if (w["on"].get<bool>()) for (const auto& u : app.status["web"]["urls"]) f.push_back(note_field("Open " + u.get<std::string>()));
  f.push_back(note_field("ZeroRouter " ZEROROUTER_VERSION));
  auto form = std::make_unique<FormScreen>(app, "Settings", std::move(f), [&app, has](FormScreen& fs, const std::string&) {
    const std::string password = fs.value("password"), port = fs.value("port");
    if (fs.on("web") && !has && password.empty()) return fs.focus("password"), fs.set_status("Choose a password for the web page", true);
    const json web = {{"on", fs.on("web")}, {"port", port.empty() ? 80 : std::stoi(port.substr(0, 6))}, {"outside", fs.on("outside")}, {"tailscale", fs.on("tailscale")}};
    const bool boot = fs.on("boot"), tailnet = fs.on("tailnet");
    const auto rest = [=, &app, &fs] {
      save_form(app, fs, [=](json& n) { n["web"].update(web), n["boot"] = boot, n["tailnet"] = tailnet; },
                web["on"].get<bool>() && !app.status["on"].get<bool>() ? "Saved. The page works while the router is on." : "Saved");
    };
    if (password.empty()) return rest();
    fs.set_busy(true, "Saving...");
    app.ask(fs.alive(), {{"do", "password"}, {"password", password}}, [&fs, rest](json r) {
      fs.set_busy(false);
      if (!r.value("ok", false)) return fs.set_status(r.value("error", ""), true);
      rest();
    });
  });
  FormScreen* raw = form.get();
  for (const char* k : {"password", "port", "outside", "tailscale"}) raw->field(k)->visible = [raw] { return raw->on("web"); };
  raw->redraw();
  return form;
}

}  // namespace zerorouter::ui
