#include "ui/app.h"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <ctime>

#include "core/arabic_keys.h"
#include "core/crash.h"
#include "core/log.h"
#include "demo/demo.h"
#include "net/fetch.h"
#include "platform/platform.h"
#include "ui/form.h"
#include "ui/script.h"

namespace portalpass::ui {

// ---------- Screen ----------

Screen::Screen(App& app) : app_(app), root_(make_screen_root(app.nav->parent())), alive_(Worker::make_alive()) {
  lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);
}

Screen::~Screen() {
  *alive_ = false;
  if (root_) lv_obj_delete(root_);
}

// ---------- Navigator ----------

Navigator::~Navigator() {
  pending_.clear();
  while (!stack_.empty()) stack_.pop_back();
}

void Navigator::push(std::unique_ptr<Screen> s) { pending_.push_back({Op::Push, std::move(s)}); }
void Navigator::pop() { pending_.push_back({Op::Pop, nullptr}); }
void Navigator::replace(std::unique_ptr<Screen> s) { pending_.push_back({Op::Replace, std::move(s)}); }
void Navigator::reset(std::unique_ptr<Screen> s) { pending_.push_back({Op::Reset, std::move(s)}); }

void Navigator::apply() {
  if (pending_.empty()) return;
  for (int guard = 0; guard < 8 && !pending_.empty(); ++guard) {
    auto ops = std::move(pending_);
    pending_.clear();
    for (auto& p : ops) {
      switch (p.op) {
        case Op::Push:
          if (p.screen) stack_.push_back(std::move(p.screen));
          break;
        case Op::Pop:
          if (stack_.size() > 1) stack_.pop_back();
          break;
        case Op::Replace:
          if (!stack_.empty()) stack_.pop_back();
          if (p.screen) stack_.push_back(std::move(p.screen));
          break;
        case Op::Reset:
          while (!stack_.empty()) stack_.pop_back();
          if (p.screen) stack_.push_back(std::move(p.screen));
          break;
      }
    }
    show_top();
  }
}

void Navigator::show_top() {
  for (size_t i = 0; i < stack_.size(); ++i) {
    if (i + 1 == stack_.size()) lv_obj_remove_flag(stack_[i]->root(), LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(stack_[i]->root(), LV_OBJ_FLAG_HIDDEN);
  }
  if (!stack_.empty()) stack_.back()->on_show();
}

// ---------- App ----------

namespace {

// Chromium's own name for this kind of device. Some portals turn unknown browsers away.
const char* kDesktopAgent = "Mozilla/5.0 (X11; Linux aarch64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/142.0.0.0 Safari/537.36";
const char* kPhoneAgent = "Mozilla/5.0 (Linux; Android 10; K) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/142.0.0.0 Mobile Safari/537.36";

std::unique_ptr<net::Fetcher> g_fetcher;
net::Dns g_system_dns;

}  // namespace

void App::use_demo(bool on) {
  demo = on;
  checked = false;
  typed.clear();
  browser_log.clear();
  portal::Engine::Env env;
  if (on) {
    auto portal = std::make_unique<demo::DemoPortal>();
    env = demo::demo_env(*portal);
    g_fetcher = std::move(portal);
  } else {
    g_fetcher = net::make_fetcher(dns);
    env.fetcher = g_fetcher.get();
    env.netinfo = net::read_netinfo;
    env.use_network = [this](const net::NetInfo& n) {
      dns.configure(n.dns, n.interface);
      g_system_dns.configure(n.system_dns, "");
    };
    env.network_lookup = [this](const std::string& h) { return dns.lookup(h); };
    env.system_lookup = [](const std::string& h) { return g_system_dns.lookup(h); };
    env.sleep_ms = [](int ms) { usleep(static_cast<useconds_t>(ms) * 1000); };
  }
  engine = std::make_shared<portal::Engine>(std::move(env));
  engine->set_user_agent(config.phone_page ? kPhoneAgent : kDesktopAgent);
  for (const auto& [host, pin] : config.pins) engine->trust(host, pin);
}

void App::confirm(const std::string& question, const std::string& detail, std::function<void()> yes, bool danger) {
  nav->push(make_confirm_screen(*this, question, detail, std::move(yes), danger));
}

void App::show_text(const std::string& title, std::vector<std::string> lines) {
  nav->push(make_text_screen(*this, title, std::move(lines), true));
}

void App::write_report() {
  if (demo) return;
  if (report_path.empty()) {
    char name[64];
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::strftime(name, sizeof(name), "/report-%Y%m%d-%H%M%S.txt", &tm);
    report_path = reports + name;
    store::prune_reports(reports, 9);
  }
  store::write_private(report_path, engine->report(state, browser_log));
}

store::Login* App::saved_login() {
  const portal::Form* f = state.sign_in_form();
  return f ? config.find(state.net.ssid, net::parse_url(f->action).origin()) : nullptr;
}

// ---------- main loop ----------

namespace {
std::atomic<bool> g_quit{false};
void on_quit_signal(int) { g_quit = true; }
bool env_on(const char* n) {
  const char* v = std::getenv(n);
  return v && *v && std::string(v) != "0";
}
}  // namespace

int run() {
  App app;
  app.dir = store::config_dir();
  log::open(app.dir);
  crash::install(app.dir);
  const bool crashed_before = crash::last_run_crashed(app.dir, true);
  log::info("PortalPass %s starting, data in %s", PORTALPASS_VERSION, app.dir.c_str());

  std::signal(SIGINT, on_quit_signal);
  std::signal(SIGTERM, on_quit_signal);
  net::global_init();

  lv_init();
  lv_tick_set_cb(platform::tick_ms);
  auto plat = platform::create_platform();
  if (!plat || !plat->display()) {
    log::error("no display, quitting");
    return 1;
  }
  lv_obj_t* screen = lv_screen_active();
  lv_obj_set_style_bg_color(screen, lv_color_hex(color::kBg), 0);
  lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

  app.fonts = load_fonts();
  bool damaged = false;
  app.config = store::load(app.dir, &damaged);
  app.reports = store::reports_dir();

  {
    Worker work("portal");
    Navigator nav(screen);
    Toast toast(lv_layer_top(), app.fonts);
    app.work = &work;
    app.nav = &nav;
    app.toast = &toast;
    app.use_demo(env_on("PORTALPASS_DEMO"));

    nav.reset(make_main_screen(app));
    nav.apply();

    if (damaged) toast.show("Settings file was damaged. Starting fresh.", Toast::Kind::Warning, 4000);
    else if (crashed_before) toast.show("PortalPass closed unexpectedly last time. A report was saved.", Toast::Kind::Warning, 4000);

    std::unique_ptr<Script> script;
    if (const char* s = std::getenv("PORTALPASS_SCRIPT")) script = std::make_unique<Script>(s);

    std::vector<KeyEvent> keys;
    uint32_t last_frame = platform::tick_ms();
    while (!g_quit) {
      app.now = platform::tick_ms();
      keys.clear();
      if (!plat->poll(keys)) break;
      if (script && !script->tick(app.now, keys, *plat, work.busy())) break;

      for (const auto& raw : keys) {
        Screen* top = nav.top();
        if (!top) continue;
        if (raw.key == Key::SwitchLanguage) {
          cz::arabic::toggle();
          toast.show(cz::arabic::active() ? "Arabic keyboard  \xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A" : "English keyboard",
                     Toast::Kind::Info, 1200);
          top->on_key(raw);
          continue;
        }
        const KeyEvent k = top->wants_text() ? raw : translate_navigation_key(raw);
        top->on_key(k);
        nav.apply();
      }

      work.pump();
      nav.apply();
      if (Screen* top = nav.top()) top->tick(app.now);
      nav.apply();
      toast.tick(app.now);
      const uint32_t wait = lv_timer_handler();
      const uint32_t frame = std::min<uint32_t>(wait, 16);
      const uint32_t spent = platform::tick_ms() - last_frame;
      if (spent < frame) usleep((frame - spent) * 1000);
      last_frame = platform::tick_ms();
    }
    log::info("quitting");
    nav.reset(nullptr);
    nav.apply();
  }
  app.engine.reset();
  g_fetcher.reset();
  net::global_cleanup();
  log::info("bye");
  return 0;
}

}  // namespace portalpass::ui
