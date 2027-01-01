#include "ui/app.h"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <filesystem>

#include "core/arabic_keys.h"
#include "core/crash.h"
#include "core/log.h"
#include "platform/platform.h"
#include "ui/form.h"
#include "ui/script.h"

namespace zeroshark::ui {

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

void App::save() { store::save(dir, config); }

void App::apply_theme() {
  ui::apply_theme(config.theme_choice == 1 ? Theme::Dark : Theme::Light);
  lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(color::kBg), 0);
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

void App::ask_filter(const std::string& title, const std::string& initial, std::vector<std::string> presets,
                     std::function<std::string(const std::string&)> check, std::function<void(const std::string&)> done) {
  nav->push(make_filter_screen(*this, title, initial, std::move(presets), std::move(check), std::move(done)));
}

std::vector<cap::Volume> App::volumes() const { return cap::list_volumes(home); }

cap::Volume App::save_volume() const {
  const auto list = volumes();
  if (!config.save_device.empty()) {
    for (const auto& v : list)
      if (v.device == config.save_device && !v.mount.empty() && v.writable) return v;
  }
  return list.front();
}

void App::pump() {
  if (now - last_guard_ >= 1000) {
    last_guard_ = now;
    if (const std::string e = tap.guard(); !e.empty()) {
      if (tap_capture && capture.running()) stop_capture();
      toast->show(e, Toast::Kind::Error, 8000);
      ++generation;
    }
  }
  std::vector<cap::Arrival> in;
  if (capture.take(in, 3000) > 0) {
    for (auto& a : in) {
      if (packets.empty() && packets.dropped() == 0 && first_ts_us == 0) first_ts_us = a.packet.ts_us;
      stats.add(a.summary, a.packet.len, a.packet.ts_us);
      if (display.match(a.packet)) shown.push_back(a.packet.number);
      packets.add(std::move(a.packet));
    }
    // Packets that left memory leave the list too.
    if (!packets.empty() && !shown.empty() && shown.front() < packets.at(0).number) {
      const uint64_t first = packets.at(0).number;
      shown.erase(shown.begin(), std::lower_bound(shown.begin(), shown.end(), first));
    }
    ++generation;
  }
  const cap::Capture::Status st = capture.status();
  const std::string report = st.error.empty() ? st.ended : st.error;
  if (!report.empty() && report != last_reported_) {
    last_reported_ = report;
    if (!st.error.empty()) error(st.error);
    else if (!from_file) info(st.ended);
    ++generation;
  }
}

std::string App::start_capture() {
  const std::string iface = config.iface.empty() ? cap::preferred_interface(cap::list_interfaces()) : config.iface;
  config.iface = iface;
  tap_capture = false;
  return start_on(iface, iface, config.promiscuous);
}

std::string App::start_tap_capture() {
  if (!tap.running()) return "The tap is not running";
  const auto st = tap.status();
  tap_capture = true;
  // Promiscuous on the bridge: it then sees the frames it forwards between the ports, not only its own.
  return start_on(cap::kTapBridge, st.a + " \xE2\x86\x94 " + st.b, true);  // ↔
}

void App::stop_tap() {
  if (tap_capture && capture.running()) stop_capture();
  tap.stop();
}

std::string App::start_on(const std::string& iface, const std::string& label, bool promiscuous) {
  cap::Options o;
  o.iface = iface;
  o.filter = config.capture_filter;
  o.promiscuous = promiscuous;
  o.snaplen = config.snaplen();
  o.rotate_bytes = config.rotate_bytes();
  o.stop_after_packets = config.stop_packets();
  o.stop_after_seconds = config.stop_seconds();
  if (config.record) {
    const cap::Volume v = save_volume();
    if (!config.save_device.empty() && v.device != config.save_device)
      toast->show("The chosen drive is not there; saving to the SD card", Toast::Kind::Warning, 3500);
    o.record_dir = v.dir();
  }
  packets.clear();
  packets.set_limit(config.memory_limit());
  stats.clear();
  shown.clear();
  first_ts_us = 0;
  from_file = false;
  source = label;
  last_reported_.clear();
  const std::string e = capture.start(o);
  if (!e.empty()) {
    error(e);
    return e;
  }
  // The display filter is compiled for the link type of this capture.
  if (!display.empty()) {
    std::string ignored;
    display.compile(display.expr(), capture.linktype(), ignored, cap::Filter::Kind::Display);
  }
  save();
  ++generation;
  return {};
}

void App::stop_capture() {
  if (!capture.running()) return;
  capture.stop();
  pump();
  const auto st = capture.status();
  if (!st.file.empty() && st.error.empty()) {
    std::string where = st.file;
    if (where.rfind(home + "/", 0) == 0) where = "~" + where.substr(home.size());
    toast->show("Saved " + cap::human_bytes(st.file_bytes) + (st.files > 1 ? " in " + std::to_string(st.files) + " files" : "") +
                    " to " + where,
                Toast::Kind::Info, 3500);
  }
  ++generation;
}

std::string App::open_file(const std::string& path) {
  packets.clear();
  packets.set_limit(config.memory_limit());
  stats.clear();
  shown.clear();
  first_ts_us = 0;
  from_file = true;
  last_reported_.clear();
  const size_t slash = path.find_last_of('/');
  source = slash == std::string::npos ? path : path.substr(slash + 1);
  const std::string e = capture.open_file(path);
  if (!e.empty()) {
    error(e);
    return e;
  }
  if (!display.empty()) {
    std::string ignored;
    if (!display.compile(display.expr(), capture.linktype(), ignored, cap::Filter::Kind::Display)) display.compile("", 1, ignored);
  }
  ++generation;
  return {};
}

bool App::set_display_filter(const std::string& expr, std::string& err) {
  if (!display.compile(expr, capture.linktype(), err, cap::Filter::Kind::Display)) return false;
  shown.clear();
  for (size_t i = 0; i < packets.size(); ++i)
    if (display.match(packets.at(i))) shown.push_back(packets.at(i).number);
  ++generation;
  return true;
}

const cap::Packet* App::packet(uint64_t number) const {
  const long i = packets.index_of(number);
  return i < 0 ? nullptr : &packets.at(static_cast<size_t>(i));
}

std::string App::time_text(const cap::Packet& p, const cap::Packet* previous) const {
  char buf[32];
  if (config.time_choice == 1) {
    const time_t t = static_cast<time_t>(p.ts_us / 1000000);
    tm lt{};
    localtime_r(&t, &lt);
    snprintf(buf, sizeof buf, "%02d:%02d:%02d.%03d", lt.tm_hour, lt.tm_min, lt.tm_sec, static_cast<int>(p.ts_us % 1000000 / 1000));
    return buf;
  }
  const int64_t base = config.time_choice == 2 ? (previous ? previous->ts_us : p.ts_us) : first_ts_us;
  const double s = static_cast<double>(p.ts_us - base) / 1e6;
  // At most 9 characters, so it fits the Time column.
  snprintf(buf, sizeof buf, s < 10 ? "%.6f" : s < 100 ? "%.5f" : s < 1000 ? "%.4f" : s < 10000 ? "%.3f" : "%.1f", s);
  return buf;
}

void save_packets(App& app, bool displayed_only) {
  if (app.packets.empty()) {
    app.info("No packets to save");
    return;
  }
  const cap::Volume v = app.save_volume();
  std::error_code ec;
  std::filesystem::create_directories(v.dir(), ec);
  const std::string path =
      v.dir() + "/" + cap::capture_base_name(app.from_file ? "saved" : app.source, time(nullptr)) +
      (displayed_only && !app.display.empty() ? "_filtered" : "") + ".pcap";
  app.toast->show("Saving...", Toast::Kind::Info, 1500);
  // The packets stay in memory while this runs: the capture screen only adds to the end.
  auto filter = displayed_only && !app.display.empty() ? &app.display : nullptr;
  uint64_t written = 0;
  const std::string err = cap::save_pcap(path, app.capture.linktype(), app.capture.snaplen(), app.packets, filter, &written);
  if (!err.empty()) app.error("Could not save: " + err);
  else app.toast->show("Saved " + cap::human_count(written) + " packets to " + path, Toast::Kind::Info, 4500);
}

// ---------- main loop ----------

namespace {
std::atomic<bool> g_quit{false};
void on_quit_signal(int) { g_quit = true; }
}  // namespace

int run() {
  App app;
  app.dir = store::config_dir();
  app.home = store::home_dir();
  log::open(app.dir);
  crash::install(app.dir);
  crash::set_fatal_hook(&cap::Tap::emergency_restore);
  app.tap.set_state_dir(app.dir);
  // A tap left over from a crash or a power cut: give the ports back first.
  const std::string recovered = cap::Tap::recover(app.dir);
  if (!recovered.empty()) log::info("tap left over: %s", recovered.c_str());
  const bool crashed_before = crash::last_run_crashed(app.dir, true);
  log::info("ZeroShark %s starting, data in %s", ZEROSHARK_VERSION, app.dir.c_str());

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
  bool damaged = false;
  app.config = store::load(app.dir, &damaged);
  if (const char* i = std::getenv("ZEROSHARK_IFACE"); i && *i) app.config.iface = i;
  if (const char* t = std::getenv("ZEROSHARK_THEME"); t && *t) app.config.theme_choice = std::string(t) == "dark" ? 1 : 0;
  app.apply_theme();

  {
    Worker io("io");
    Navigator nav(screen);
    Toast toast(lv_layer_top(), app.fonts);
    app.io = &io;
    app.nav = &nav;
    app.toast = &toast;

    nav.reset(make_start_screen(app));
    nav.apply();

    if (damaged) toast.show("Settings file was damaged. Starting fresh.", Toast::Kind::Warning, 4000);
    else if (crashed_before) toast.show("ZeroShark closed unexpectedly last time. A report was saved.", Toast::Kind::Warning, 4000);
    else if (!recovered.empty()) toast.show("The network tap was still set up from last time; the ports are back as they were.",
                                            Toast::Kind::Warning, 5000);

    std::unique_ptr<Script> script;
    if (const char* s = std::getenv("ZEROSHARK_SCRIPT")) script = std::make_unique<Script>(s);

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
        if (raw.key == Key::SwitchLanguage) continue;  // filters are ASCII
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
    app.capture.stop();
    app.tap.stop();
    app.save();
    nav.reset(nullptr);
    nav.apply();
  }
  log::info("bye");
  return 0;
}

}  // namespace zeroshark::ui
