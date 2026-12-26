// LabDash: a homelab dashboard for the M5Stack Cardputer Zero.
//
//   labdash                  run with the user's config (or the setup screen)
//   labdash --demo           run with built-in sample data
//   labdash --config FILE    use this config file
//   labdash --screenshots DIR  save screenshots of the demo (or of --config FILE) and quit
//   labdash --add TYPE       add a service (proxmox, homeassistant, truenas, jellyfin, wazuh, hermes) over SSH
#include <termios.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "app/platform.h"
#include "app/ui.h"
#include "core/config.h"
#include "core/poller.h"
#include "core/services.h"

using namespace labdash;

namespace {

std::string find_assets() {
  namespace fs = std::filesystem;
  if (const char* env = std::getenv("LABDASH_ASSETS"); env && fs::exists(env)) return env;
#ifdef LABDASH_SOURCE_ASSETS
  if (fs::exists(LABDASH_SOURCE_ASSETS "/fonts")) return LABDASH_SOURCE_ASSETS;
#endif
  return "/usr/share/labdash";
}

// Shows a config mistake as a red tile instead of hiding the widget.
class BrokenWidget : public Widget {
 public:
  BrokenWidget(WidgetConfig cfg, std::string err) : Widget(std::move(cfg)), err_(std::move(err)) {}
  WidgetState fetch(Http&) override {
    WidgetState s = error_state(err_);
    s.value = "config error";
    s.lines = {{Health::Down, "Problem", err_}};
    return s;
  }

 private:
  std::string err_;
};

std::unique_ptr<Poller> make_poller(const AppConfig& cfg, bool demo, const std::string& assets, AppConfig& out_cfg) {
  out_cfg = cfg;
  std::vector<std::unique_ptr<Widget>> widgets;
  for (const WidgetConfig& wc : cfg.widgets) {
    std::string err;
    auto w = make_widget(wc, err);
    if (w) {
      widgets.push_back(std::move(w));
    } else {
      out_cfg.problems.push_back(wc.name + ": " + err);
      WidgetConfig broken = wc;
      broken.interval_s = 3600;
      widgets.push_back(std::make_unique<BrokenWidget>(broken, err));
    }
  }
  HttpFactory factory;
  if (demo) {
    const std::string root = assets + "/demo";
    factory = [root] { return make_fixture_http(root); };
  } else {
    factory = [] { return make_curl_http(); };
  }
  return std::make_unique<Poller>(std::move(widgets), factory);
}

bool read_demo_config(const std::string& assets, AppConfig& cfg, std::string& err) {
  std::ifstream in(assets + "/demo/config.json");
  if (!in) {
    err = "demo data missing in " + assets;
    return false;
  }
  std::stringstream ss;
  ss << in.rdbuf();
  return parse_config(ss.str(), cfg, err);
}

// Lets LVGL draw for a moment (and the poller threads answer).
void pump(app::Platform& platform, app::Ui& ui, int ms) {
  const uint32_t end = app::tick_ms() + static_cast<uint32_t>(ms);
  std::vector<app::KeyEvent> keys;
  while (app::tick_ms() < end) {
    platform.poll(keys);
    keys.clear();
    ui.tick();
    lv_timer_handler();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}

int take_screenshots(app::Platform& platform, app::Ui& ui, const std::string& dir) {
  std::filesystem::create_directories(dir);
  auto shot = [&](const char* name) {
    pump(platform, ui, 300);
    const std::string path = dir + "/" + name + ".ppm";
    if (!app::save_screenshot(path)) std::fprintf(stderr, "screenshot %s failed\n", path.c_str());
    else std::printf("%s\n", path.c_str());
  };
  // Let every widget poll a few times so the sparklines have data.
  pump(platform, ui, 1500);
  using V = app::Ui::View;
  ui.show(V::Overview);
  shot("overview");
  ui.show(V::Dashboard, 0);
  shot("dashboard");
  ui.show(V::Dashboard, 6);
  shot("dashboard-page2");
  ui.handle({app::Key::Char, 'l', false});
  ui.show(V::Dashboard, 0);
  shot("list");
  ui.handle({app::Key::Char, 'l', false});
  // The order of the widgets in assets/demo/config.json.
  const char* details[] = {"proxmox", "truenas", "home", "jellyfin", "wazuh", "hermes", "pihole", "uptime", "docker"};
  for (size_t i = 0; i < sizeof(details) / sizeof(details[0]); ++i) {
    ui.show(V::Detail, i);
    shot((std::string("detail-") + details[i]).c_str());
    if (i > 4) continue;
    ui.show(V::Graphs, i);
    shot((std::string("graphs-") + details[i]).c_str());
  }
  ui.show(app::Ui::View::Help, 0);
  shot("help");
  using W = app::Wizard::View;
  ui.show_services(W::List, "");
  shot("services");
  ui.show_services(W::Pick, "");
  shot("services-add");
  ui.show_services(W::Form, "proxmox");
  shot("setup-proxmox");
  ui.show_services(W::Form, "homeassistant");
  shot("setup-homeassistant");
  ui.show_services(W::Form, "truenas");
  shot("setup-truenas");
  ui.show_services(W::Form, "wazuh");
  shot("setup-wazuh");
  ui.show_services(W::Code, "truenas");
  shot("setup-code");
  ui.show_services(W::Result, "homeassistant");
  shot("setup-connected");
  ui.show_services(W::Entities, "homeassistant");
  shot("setup-entities");
  return 0;
}

std::string ask(const std::string& prompt, bool secret) {
  std::printf("%s", prompt.c_str());
  std::fflush(stdout);
  termios old{};
  const bool tty = secret && isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &old) == 0;
  if (tty) {
    termios quiet = old;
    quiet.c_lflag &= ~static_cast<tcflag_t>(ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &quiet);
  }
  std::string line;
  int c;
  while ((c = std::getchar()) != EOF && c != '\n') line += static_cast<char>(c);
  if (tty) {
    tcsetattr(STDIN_FILENO, TCSANOW, &old);
    std::printf("\n");
  }
  if (c == EOF && line.empty() && !isatty(STDIN_FILENO)) std::exit(1);
  return line;
}

// The same sign-in as the Services screen, as questions in a terminal.
int add_from_terminal(const std::string& type) {
  auto http = make_curl_http();
  auto flow = make_setup_flow(type, *http);
  if (!flow) {
    std::fprintf(stderr, "Unknown service \"%s\". Choose one of:", type.c_str());
    for (const ServiceKind& k : service_kinds()) std::fprintf(stderr, " %s", k.type.c_str());
    std::fprintf(stderr, "\n");
    return 2;
  }
  std::vector<FormField> form = flow->fields(json::object());
  for (FormField& f : form) {
    if (!field_visible(form, f)) continue;
    std::string prompt = f.label;
    if (f.kind == FormField::Kind::Choice) {
      prompt += " (";
      for (size_t i = 0; i < f.options.size(); ++i) prompt += (i ? ", " : "") + std::to_string(i + 1) + "=" + f.options[i];
      prompt += ")";
    }
    if (!f.value.empty() && f.kind != FormField::Kind::Secret) prompt += " [" + f.value + "]";
    else if (!f.hint.empty()) prompt += " (" + f.hint + ")";
    const std::string a = ask(prompt + ": ", f.kind == FormField::Kind::Secret);
    if (a.empty()) continue;
    if (f.kind == FormField::Kind::Choice) {
      const int n = std::atoi(a.c_str());
      if (n >= 1 && static_cast<size_t>(n) <= f.options.size()) f.value = f.options[static_cast<size_t>(n - 1)];
    } else {
      f.value = a;
    }
  }
  std::printf("Signing in...\n");
  SetupResult r = flow->start(form);
  while (r.status == SetupResult::Status::NeedCode) {
    r = flow->submit_code(ask(r.message + ": ", false));
  }
  if (r.status != SetupResult::Status::Done) {
    std::fprintf(stderr, "Could not connect: %s\n", r.message.c_str());
    return 1;
  }
  std::printf("Connected: %s\n", r.message.c_str());
  if (!r.entities.empty()) {
    const std::string e = ask("Entities to show, comma separated (empty: whole-home overview): ", false);
    json ids = json::array();
    std::stringstream ss(e);
    std::string id;
    while (std::getline(ss, id, ',')) {
      id.erase(0, id.find_first_not_of(' '));
      id.erase(id.find_last_not_of(' ') + 1);
      if (!id.empty()) ids.push_back(id);
    }
    if (!ids.empty()) r.widget["entities"] = ids;
  }
  std::vector<json> services;
  std::string err;
  const std::string path = services_path();
  if (!load_services(path, services, err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  services.push_back(r.widget);
  if (!save_services(path, services, err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  std::printf("Saved \"%s\" to %s\n", r.widget.value("name", std::string()).c_str(), path.c_str());
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  bool demo = false;
  std::string config_path, screenshot_dir;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--demo") demo = true;
    else if (a == "--config" && i + 1 < argc) config_path = argv[++i];
    else if (a == "--screenshots" && i + 1 < argc) screenshot_dir = argv[++i];
    else if (a == "--add" && i + 1 < argc) return add_from_terminal(argv[++i]);
    else if (a == "--version") {
      std::printf("labdash %s\n", LABDASH_VERSION);
      return 0;
    } else {
      std::fprintf(stderr, "usage: labdash [--demo] [--config FILE] [--screenshots DIR] [--add SERVICE] [--version]\n");
      return 2;
    }
  }
  if (!config_path.empty()) setenv("LABDASH_CONFIG", config_path.c_str(), 1);
  if (!screenshot_dir.empty() && config_path.empty()) demo = true;  // store screenshots use the demo data

  lv_init();
  lv_tick_set_cb(app::tick_ms);
  auto platform = app::create_platform();
  if (!platform->display()) return 1;
  const std::string assets = find_assets();
  const app::Fonts fonts = app::load_fonts(assets);

  std::unique_ptr<Poller> poller;
  std::unique_ptr<app::Ui> ui;
  AppConfig cfg;

  auto start_dashboard = [&](bool use_demo) -> bool {
    AppConfig loaded;
    std::string err;
    const bool ok = use_demo ? read_demo_config(assets, loaded, err) : load_config(loaded, err);
    if (!ok) {
      app::SetupInfo info;
      info.problem = err;
      info.paths = config_search_paths();
      info.example_path = assets + "/config.example.json";
      ui = std::make_unique<app::Ui>(fonts, info);
      return false;
    }
    poller = make_poller(loaded, use_demo, assets, cfg);
    for (const std::string& p : cfg.problems) std::fprintf(stderr, "config: %s\n", p.c_str());
    ui = std::make_unique<app::Ui>(fonts, cfg, poller.get(), use_demo);
    poller->start();
    return true;
  };
  start_dashboard(demo);

  if (!screenshot_dir.empty()) {
    const int rc = take_screenshots(*platform, *ui, screenshot_dir);
    if (poller) poller->stop();
    return rc;
  }

  std::vector<app::KeyEvent> keys;
  bool running = true;
  while (running) {
    if (!platform->poll(keys)) break;
    for (const app::KeyEvent& k : keys) {
      if (!ui->handle(k)) {
        running = false;
        break;
      }
    }
    keys.clear();
    if (ui->wants_demo() && !poller) start_dashboard(true);
    if (ui->wants_reload()) {
      if (poller) poller->stop();
      ui.reset();
      poller.reset();
      start_dashboard(false);
    }
    ui->tick();
    const uint32_t wait = lv_timer_handler();
    std::this_thread::sleep_for(std::chrono::milliseconds(wait < 10 ? wait : 10));
  }
  if (poller) poller->stop();
  return 0;
}
