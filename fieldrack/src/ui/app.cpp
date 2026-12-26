#include "ui/app.h"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>

#include "core/arabic_keys.h"
#include "core/crash.h"
#include "core/log.h"
#include "platform/platform.h"
#include "ui/form.h"
#include "ui/script.h"

namespace fieldrack::ui {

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

void Navigator::push(std::unique_ptr<Screen> s) { pending_.push_back({Op::Push, std::move(s), nullptr}); }
void Navigator::pop() { pending_.push_back({Op::Pop, nullptr, nullptr}); }
void Navigator::replace(std::unique_ptr<Screen> s) { pending_.push_back({Op::Replace, std::move(s), nullptr}); }
void Navigator::reset(std::unique_ptr<Screen> s) { pending_.push_back({Op::Reset, std::move(s), nullptr}); }

void Navigator::remove(Screen* s) { pending_.push_back({Op::Remove, nullptr, s}); }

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
        case Op::Remove:
          stack_.erase(std::remove_if(stack_.begin(), stack_.end(), [&](const std::unique_ptr<Screen>& x) { return x.get() == p.which; }), stack_.end());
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

bool App::start(const store::Entry& e) {
  stop();
  auto next = sim::make_engine(e.profile);
  if (const std::string err = next->start(); !err.empty()) {
    error(err);
    return false;
  }
  engine = std::move(next);
  running = e;
  return true;
}

void App::stop() {
  if (!engine) return;
  engine->stop();
  pump();
  engine.reset();
}

void App::pump() {
  if (engine && engine->take_profile_change(running.profile)) store::save(running);
}

bool App::save(store::Entry& e) {
  const std::string err = store::save(e);
  if (!err.empty()) error(err);
  return err.empty();
}

void App::change_signals(store::Entry& e, const std::vector<sim::Signal>& signals, const std::vector<int>& from) {
  if (runs(e)) {
    engine->set_signals(signals, from);
    running.profile.signals = signals;
    e = running;
  }
  e.profile.signals = signals;
  save(e);
}

std::string App::set_value(store::Entry& e, size_t signal, double v) {
  const bool live = runs(e);
  auto& s = (live ? running : e).profile.signals.at(signal);
  if (const std::string bad = sim::check_value(s, v); !bad.empty()) return bad;
  if (live)
    if (const std::string bad = engine->set_value(signal, v); !bad.empty()) return bad;
  // What was typed is there again after the next start. A Modbus master keeps no values: the slave does.
  if (simulated((live ? running : e).profile.role, s.area)) s.value = v;
  s.wave = sim::Wave::Manual;
  if (live) e = running;
  save(e);
  return "";
}

void App::info(const std::string& text) { toast->show(text, Toast::Kind::Info, 2200); }
void App::error(const std::string& text) { toast->show(text, Toast::Kind::Error, 5000); }

void App::confirm(const std::string& question, const std::string& detail, std::function<void()> yes, bool danger) {
  nav->push(make_confirm_screen(*this, question, detail, std::move(yes), danger));
}

void App::pick(const std::string& title, std::vector<std::string> options, std::function<void(int)> chosen, int selected) {
  nav->push(make_picker_screen(*this, title, std::move(options), std::move(chosen), selected));
}

void App::show_text(const std::string& title, std::vector<std::string> lines, bool mono) {
  nav->push(make_text_screen(*this, title, std::move(lines), mono));
}

void App::ask(const std::string& title, const std::string& label, const std::string& initial, const std::string& hint,
              std::function<std::string(const std::string&)> done) {
  Field f = text_field("text", label, initial, hint);
  f.submit = "ok";
  nav->push(std::make_unique<FormScreen>(*this, title, std::vector<Field>{f, button_field("ok", "OK")}, [this, done](FormScreen& form, const std::string&) {
    const std::string err = done(form.value("text"));
    if (err.empty()) nav->remove(&form);
    else form.set_status(err, true);
  }));
}

void App::export_file(const std::string& name, const std::string& text) {
  const auto volumes = list_volumes(home_dir());
  const auto write = [this, name, text](Volume v) {
    if (v.mount.empty()) {
      if (const std::string e = mount_volume(v); !e.empty()) return error(e);
      for (const auto& o : list_volumes(home_dir())) if (o.device == v.device) v = o;
      if (v.mount.empty()) return error("The drive can't be opened");
    }
    const std::string path = v.dir() + "/" + name, e = write_file(path, text);
    if (!e.empty()) return error(e);
    toast->show("Saved to " + v.label + ": FieldRack/" + name, Toast::Kind::Info, 4500);
  };
  if (volumes.size() == 1) return write(volumes[0]);
  std::vector<std::string> names;
  for (const auto& v : volumes) names.push_back(v.label);
  pick("Save where?", names, [volumes, write](int i) { write(volumes[static_cast<size_t>(i)]); });
}

std::string role_badge(sim::Role r) {
  if (sim::is_classic(r)) return sim::protocol(r) == sim::Protocol::OpcDa ? "DA" : "AE";
  return sim::is_opc(r) ? "UA" : !sim::is_modbus(r) ? "PN" : sim::uses_network(r) ? "TCP" : "RTU";
}
uint32_t role_color(sim::Role r) { return sim::is_opc(r) ? color::kWarn : !sim::is_modbus(r) ? color::kGood : sim::uses_network(r) ? color::kInfo : color::kData; }

bool simulated(sim::Role r, sim::Area a) {
  if (!sim::is_profinet(r)) return !sim::is_master(r);
  return a == (r == sim::Role::PnDevice ? sim::Area::PnInput : sim::Area::PnOutput);
}

uint32_t level_color(sim::Status::Level l) {
  switch (l) {
    case sim::Status::Level::Ok: return color::kGood;
    case sim::Status::Level::Waiting: return color::kInfo;
    case sim::Status::Level::Warning: return color::kWarn;
    case sim::Status::Level::Error: return color::kBad;
    default: return color::kStopped;
  }
}

// ---------- main loop ----------

namespace {
std::atomic<bool> g_quit{false};
void on_quit_signal(int) { g_quit = true; }
}  // namespace

int run() {
  App app;
  const char* own = std::getenv("FIELDRACK_HOME");
  app.dir = own && *own ? own : home_dir() + "/.config/fieldrack";
  if (!make_dirs(app.dir)) app.dir = "/tmp";
  log::open(app.dir);
  crash::install(app.dir);
  const bool crashed_before = crash::last_run_crashed(app.dir, true);
  log::info("FieldRack %s starting, data in %s", FIELDRACK_VERSION, app.dir.c_str());

  std::signal(SIGINT, on_quit_signal);
  std::signal(SIGTERM, on_quit_signal);
  std::signal(SIGPIPE, SIG_IGN);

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

  {
    Worker io("io");
    Navigator nav(screen);
    Toast toast(lv_layer_top(), app.fonts);
    app.io = &io;
    app.nav = &nav;
    app.toast = &toast;

    nav.reset(make_home_screen(app));
    nav.apply();

    if (crashed_before) toast.show("FieldRack closed unexpectedly last time. A report was saved.", Toast::Kind::Warning, 4000);

    std::unique_ptr<Script> script;
    if (const char* s = std::getenv("FIELDRACK_SCRIPT")) script = std::make_unique<Script>(s);

    std::vector<KeyEvent> keys;
    uint32_t last_frame = platform::tick_ms();
    while (!g_quit) {
      app.now = platform::tick_ms();
      keys.clear();
      if (!plat->poll(keys)) break;
      if (script && !script->tick(app.now, keys, *plat, io.busy())) break;

      for (const auto& raw : keys) {
        Screen* top = nav.top();
        if (!top) continue;
        if (top->wants_raw_keys()) {
          top->on_key(raw);
          nav.apply();
          continue;
        }
        if (raw.key == Key::SwitchLanguage) continue;  // names and numbers here are plain ASCII
        const KeyEvent k = top->wants_text() ? raw : translate_navigation_key(raw);
        top->on_key(k);
        nav.apply();
      }

      app.pump();
      io.pump();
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
    app.stop();
    nav.reset(nullptr);
    nav.apply();
  }
  log::info("bye");
  return 0;
}

}  // namespace fieldrack::ui
