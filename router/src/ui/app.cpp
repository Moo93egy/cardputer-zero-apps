#include "ui/app.h"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <sstream>

#include "core/arabic_keys.h"
#include "core/crash.h"
#include "core/log.h"
#include "platform/platform.h"
#include "ui/form.h"
#include "ui/script.h"

namespace zerorouter::ui {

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

void App::confirm(const std::string& question, const std::string& detail, std::function<void()> yes, bool danger) {
  nav->push(make_confirm_screen(*this, question, detail, std::move(yes), danger));
}

std::string wrap_text(const std::string& text, size_t width) {
  std::string out;
  std::stringstream lines(text);
  for (std::string l; std::getline(lines, l);) {
    std::stringstream words(l);
    std::string line = l.substr(0, std::min(l.find_first_not_of(' '), l.size()));
    const std::string indent = line;
    bool first = true;
    for (std::string w; words >> w;) {
      if (!first && line.size() + 1 + w.size() > width) out += line + "\n", line = indent, first = true;
      line += (first ? "" : " ") + w;
      first = false;
    }
    out += line + "\n";
  }
  return out;
}

std::string ago(int64_t then, int64_t now) {
  if (then <= 0) return "never";
  const int64_t s = std::max<int64_t>(now - then, 0);
  if (s < 10) return "now";
  if (s < 60) return std::to_string(s) + " s ago";
  if (s < 3600) return std::to_string(s / 60) + " min ago";
  if (s < 86400) return std::to_string(s / 3600) + " h ago";
  return std::to_string(s / 86400) + " days ago";
}

std::string clock_text(int64_t unix_time, const char* format) {
  const auto t = static_cast<std::time_t>(unix_time);
  std::tm tm{};
  localtime_r(&t, &tm);
  char b[64];
  return std::string(b, std::strftime(b, sizeof(b), format, &tm));
}

void App::show_text(const std::string& title, const std::string& text) {
  std::vector<std::string> lines;
  std::stringstream ss(wrap_text(text, 43));
  for (std::string l; std::getline(ss, l);) lines.push_back(l);
  nav->push(make_text_screen(*this, title, std::move(lines), true));
}

void App::ask(const Worker::Alive& alive, json request, std::function<void(json)> done) {
  work->run(alive, [l = link, r = std::move(request)] { return l->call(r); }, std::move(done));
}

void App::change(const Worker::Alive& alive, std::function<void(json&)> edit, std::function<void(std::string)> done) {
  work->run(alive, [l = link, edit = std::move(edit)] {
    json r;
    // Somebody else may have changed the settings meanwhile. Then the edit is made again on the new ones.
    for (int i = 0; i < 4; ++i) {
      r = l->call({{"do", "config"}});
      if (!r.value("ok", false)) return r;
      json c = r["config"];
      edit(c);
      r = l->call({{"do", "set"}, {"config", c}});
      if (!r.value("stale", false)) break;
    }
    return r;
  }, [this, done = std::move(done)](json r) {
    if (r.value("ok", false)) config = r["config"];
    done(r.value("ok", false) ? "" : r.value("error", "The router did not accept this"));
  });
}

void App::refresh(const Worker::Alive& alive, std::function<void(bool)> done) {
  work->run(alive, [l = link] {
    const json s = l->call({{"do", "status"}});
    return json{{"status", s}, {"config", s.value("ok", false) ? l->call({{"do", "config"}}) : json::object()}};
  }, [this, done = std::move(done)](json r) {
    status = r["status"];
    const bool ok = status.value("ok", false) && r["config"].value("ok", false);
    if (ok) config = r["config"]["config"];
    done(ok);
  });
}

void App::start_helper(const Worker::Alive& alive) {
  if (demo) return;
  work->run(alive, [] {
    // It goes on when the app is closed. "zerorouter-agent" is the one that started with the Zero (see agent/main.cpp).
    return std::system("systemctl --user -q is-active zerorouter-agent.service zerorouter-helper.service >/dev/null 2>&1 || "
                       "systemd-run --user --quiet --collect --unit=zerorouter-helper -p Restart=on-failure -p RestartSec=3 /usr/share/zerorouter/zerorouter-agent >/dev/null 2>&1");
  }, [](int code) {
    if (code != 0) log::error("the ports' helper did not start (%d)", code);
  });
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
  const char *own = std::getenv("ZEROROUTER_HOME"), *home = std::getenv("HOME");
  app.dir = own && *own ? own : home && *home ? std::string(home) + "/.config/zerorouter" : "/tmp/zerorouter";
  std::error_code ec;
  std::filesystem::create_directories(app.dir, ec);
  log::open(app.dir);
  crash::install(app.dir);
  const bool crashed_before = crash::last_run_crashed(app.dir, true);
  log::info("ZeroRouter %s starting, data in %s", ZEROROUTER_VERSION, app.dir.c_str());

  std::signal(SIGINT, on_quit_signal);
  std::signal(SIGTERM, on_quit_signal);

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
  app.demo = env_on("ZEROROUTER_DEMO");
  app.link = app.demo ? make_demo_link() : make_socket_link();

  {
    Worker work("service");
    Navigator nav(screen);
    Toast toast(lv_layer_top(), app.fonts);
    app.work = &work;
    app.nav = &nav;
    app.toast = &toast;

    nav.reset(make_home_screen(app));
    nav.apply();

    if (crashed_before) toast.show("ZeroRouter closed unexpectedly last time. A report was saved.", Toast::Kind::Warning, 4000);

    std::unique_ptr<Script> script;
    if (const char* s = std::getenv("ZEROROUTER_SCRIPT")) script = std::make_unique<Script>(s);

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
  log::info("bye");
  return 0;
}

}  // namespace zerorouter::ui
