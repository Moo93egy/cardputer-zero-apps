// LabDash: a homelab dashboard for the M5Stack Cardputer Zero.
//
//   labdash                  run with the user's config (or the setup screen)
//   labdash --demo           run with built-in sample data
//   labdash --config FILE    use this config file
//   labdash --screenshots DIR  save screenshots of the demo (or of --config FILE) and quit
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
  ui.show(app::Ui::View::Dashboard, 0);
  shot("dashboard");
  ui.show(app::Ui::View::Dashboard, 6);
  shot("dashboard-page2");
  ui.handle({app::Key::Char, 'l', false});
  ui.show(app::Ui::View::Dashboard, 0);
  shot("list");
  ui.handle({app::Key::Char, 'l', false});
  ui.show(app::Ui::View::Detail, 1);
  shot("detail-uptime");
  ui.show(app::Ui::View::Detail, 0);
  shot("detail-pihole");
  ui.show(app::Ui::View::Detail, 3);
  shot("detail-docker");
  ui.show(app::Ui::View::Help, 0);
  shot("help");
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
    else if (a == "--version") {
      std::printf("labdash %s\n", LABDASH_VERSION);
      return 0;
    } else {
      std::fprintf(stderr, "usage: labdash [--demo] [--config FILE] [--screenshots DIR] [--version]\n");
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
    ui->tick();
    const uint32_t wait = lv_timer_handler();
    std::this_thread::sleep_for(std::chrono::milliseconds(wait < 10 ? wait : 10));
  }
  if (poller) poller->stop();
  return 0;
}
