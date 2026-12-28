// What fits nowhere else. Simple: one short form. Advanced: a menu with the web page, traffic and events too.
#include "ui/common.h"

namespace zerorouter::ui {
namespace {
const char* const kServers[] = {"", "9.9.9.9, 149.112.112.112", "1.1.1.1, 1.0.0.1", "1.1.1.3, 1.0.0.3"};
const std::vector<std::string> kServerNames{"of the internet side", "Quad9, blocks malware", "Cloudflare", "Cloudflare for families", "my own"};
int server_of(const std::string& dns) {
  for (int i = 0; i < 4; ++i) if (dns == kServers[i]) return i;
  return 4;
}

std::unique_ptr<Screen> make_simple_form(App& app) {
  const json& c = app.config;
  const std::string dns = c.value("dns", "");
  const int which = server_of(dns);
  auto form = std::make_unique<FormScreen>(app, "Settings", std::vector<Field>{
      choice_field("mode", "Show", {"Simple", "Advanced: everything"}, 0, "Your settings stay as they are"), toggle_field("boot", "At start", c["boot"], "The router starts with the Zero"),
      choice_field("dns", "Name servers", kServerNames, which, "Who answers for names like example.com"), text_field("own", "My own", which == 4 ? dns : "", "One to three addresses, like 9.9.9.9"),
      button_field("save", "Save"), button_field("home", "Access from home..."), note_field("ZeroRouter " ZEROROUTER_VERSION)},
      [&app](FormScreen& fs, const std::string& button) {
    if (button == "home") return app.nav->push(make_remote_screen(app));
    const int d = fs.choice("dns");
    save_form(app, fs, [top = json{{"advanced", fs.choice("mode") == 1}, {"boot", fs.on("boot")}, {"dns", d == 4 ? fs.value("own") : kServers[d]}}](json& n) { n.update(top); });
  });
  FormScreen* raw = form.get();
  raw->field("own")->visible = [raw] { return raw->choice("dns") == 4; };
  raw->redraw();
  return form;
}

std::unique_ptr<Screen> make_own_dns_form(App& app) {
  const std::string dns = app.config.value("dns", "");
  return std::make_unique<FormScreen>(app, "My own name servers", std::vector<Field>{text_field("own", "Addresses", server_of(dns) == 4 ? dns : "", "One to three, like 9.9.9.9, 1.1.1.1"), button_field("save", "Save")},
                                      [&app](FormScreen& fs, const std::string&) { save_form(app, fs, [v = fs.value("own")](json& c) { c["dns"] = v; }); });
}

std::unique_ptr<Screen> make_start_form(App& app) {
  const json& c = app.config;
  return std::make_unique<FormScreen>(app, "Start and access", std::vector<Field>{toggle_field("boot", "At start", c["boot"], "The router starts with the Zero"), toggle_field("probe", "Internet check", c["probe"], "Opens a connection to 1.1.1.1 every 30 s"),
                                      toggle_field("tailnet", "Tailscale in", c["tailnet"], "Your Tailscale network may reach machines"), button_field("save", "Save")},
                                      [&app](FormScreen& fs, const std::string&) {
    save_form(app, fs, [v = json{{"boot", fs.on("boot")}, {"probe", fs.on("probe")}, {"tailnet", fs.on("tailnet")}}](json& n) { n.update(v); });
  });
}

std::unique_ptr<Screen> make_page_form(App& app) {
  const json& w = app.config["web"];
  auto port = text_field("port", "Port", std::to_string(w["port"].get<int>()), "80 is the usual one");
  port.digits_only = true;
  return std::make_unique<FormScreen>(app, "Who may open the page", std::vector<Field>{toggle_field("outside", "Internet side", w["outside"], "Also from the internet side. Not encrypted!"), toggle_field("tailscale", "Tailscale", w["tailscale"], "Also from your Tailscale network"), port, button_field("save", "Save")},
                                      [&app](FormScreen& fs, const std::string&) {
    const std::string p = fs.value("port");
    save_form(app, fs, [v = json{{"port", p.empty() ? 80 : std::stoi(p.substr(0, 6))}, {"outside", fs.on("outside")}, {"tailscale", fs.on("tailscale")}}](json& n) { n["web"].update(v); });
  });
}

std::unique_ptr<Screen> make_page_menu(App& app) {
  return make_menu_screen(app, [&app](const Worker::Alive&) {
    const json& w = app.config["web"];
    return Menu{"Web page", "The router in a browser", {{"Address and password", w["on"].get<bool>() ? "on" : "off", Icon::Web, [&app] { app.nav->push(make_connect_screen(app)); }},
                {"Who may open it", w["outside"].get<bool>() ? "internet side too" : w["tailscale"].get<bool>() ? "Tailscale too" : "my networks", Icon::Rules, [&app] { app.nav->push(make_page_form(app)); }}}};
  });
}

std::unique_ptr<Screen> make_watch_menu(App& app) {
  return make_menu_screen(app, [&app](const Worker::Alive&) {
    return Menu{"Traffic and events", "", {{"Traffic", app.status["on"].get<bool>() ? short_speed(app.status["outside"]["in"].get<double>() + app.status["outside"]["out"].get<double>()) + "bit/s" : "", Icon::Traffic, [&app] { app.nav->push(make_traffic_screen(app)); }},
                                         {"Events", "", Icon::Events, [&app] { app.nav->push(make_events_screen(app)); }}}};
  });
}

std::unique_ptr<Screen> make_settings_menu(App& app) {
  return make_menu_screen(app, [&app](const Worker::Alive& alive) {
    const json& c = app.config;
    const int which = server_of(c.value("dns", ""));
    const char* const servers[] = {"internet side's", "Quad9", "Cloudflare", "families", "my own"};
    return Menu{"Settings", "ZeroRouter " ZEROROUTER_VERSION, {
        {"Set up again", "", Icon::Setup, [&app] { app.nav->push(make_setup_screen(app)); }},
        {"Access from home", app.status["remote"]["open"].get<bool>() ? "open" : "closed", Icon::Home, [&app] { app.nav->push(make_remote_screen(app)); }},
        {"Web page", c["web"]["on"].get<bool>() ? "on" : "off", Icon::Web, [&app] { app.nav->push(make_page_menu(app)); }},
        {"Traffic and events", "", Icon::Traffic, [&app] { app.nav->push(make_watch_menu(app)); }},
        {"Name servers", servers[which], Icon::Globe, [&app, alive, which] {
          app.nav->push(make_picker_screen(app, "Name servers", kServerNames, [&app, alive](int to) {
            if (to == 4) return app.nav->push(make_own_dns_form(app));
            save_now(app, alive, [to](json& n) { n["dns"] = kServers[to]; });
          }, which));
        }},
        {"Start and access", c["boot"].get<bool>() ? "starts itself" : "", Icon::Bolt, [&app] { app.nav->push(make_start_form(app)); }},
        {"Simple or advanced", "advanced", Icon::Settings, [&app, alive] {
          app.nav->push(make_picker_screen(app, "Show", {"Simple", "Advanced"}, [&app, alive](int to) {
            if (to == 1) return;
            // Back to the main screen: this menu belongs to the advanced mode.
            app.change(alive, [](json& n) { n["advanced"] = false; }, [&app](const std::string& e) { e.empty() ? app.nav->pop() : app.error(e); });
          }, 1));
        }}}};
  });
}
}  // namespace

std::unique_ptr<Screen> make_settings_screen(App& app) { return app.advanced() ? make_settings_menu(app) : make_simple_form(app); }

}  // namespace zerorouter::ui
