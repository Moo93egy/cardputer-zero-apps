#include "ui/app.h"

#include "core/arabic_keys.h"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>

#include "core/crash.h"
#include "core/log.h"
#include "net/http.h"
#include "platform/platform.h"
#include "player/fake.h"
#include "ui/demo_server.h"
#include "ui/images.h"
#include "ui/script.h"

namespace smartzeros::ui {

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
  while (!stack_.empty()) stack_.pop_back();  // top first
}

void Navigator::push(std::unique_ptr<Screen> s) { pending_.push_back({Op::Push, std::move(s)}); }
void Navigator::pop() { pending_.push_back({Op::Pop, nullptr}); }
void Navigator::replace(std::unique_ptr<Screen> s) { pending_.push_back({Op::Replace, std::move(s)}); }
void Navigator::reset(std::unique_ptr<Screen> s) { pending_.push_back({Op::Reset, std::move(s)}); }

void Navigator::apply() {
  if (pending_.empty()) return;
  // Screens may queue more changes from on_show(); handle them in the same pass.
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

void App::use_profile(const store::Profile& p, const iptv::Account& acc, std::shared_ptr<iptv::Source> src) {
  if (playback) playback->stop();
  config.active_profile = p.id;
  save();
  source = std::move(src);
  source->set_epg_offset(config.epg_offset_min);
  account = acc;
  library = std::make_unique<store::Library>(dir, p.id);
  if (images) images->clear();
  log::info("profile %s ready", p.name.c_str());
  nav->reset(make_dashboard_screen(*this));
  if (!source->is_xtream()) {
    // The M3U guide is big: read it in the background while the person browses.
    auto s = source;
    bulk->run(
        std::make_shared<bool>(true), [s] { return s->load_xmltv(); },
        [this](iptv::Result<int> r) {
          if (r.ok() && r.value > 0) toast->show("TV guide loaded", Toast::Kind::Info, 1800);
        });
  }
}

void App::leave_profile() {
  if (playback) playback->stop();
  config.active_profile.clear();
  save();
  source.reset();
  library.reset();
  if (images) images->clear();
  nav->reset(make_profiles_screen(*this));
}

void App::error(const iptv::Error& e) {
  std::string msg = e.message;
  if (e.kind == iptv::ErrorKind::Network) msg = "Cannot reach the provider (" + e.message + ")";
  toast->show(msg, Toast::Kind::Error, 3500);
}

player::Tuning App::tuning(bool live) const {
  player::Tuning t;
  t.live = live;
  t.processor = config.processor_only;
  t.buffer = static_cast<int>(config.buffer);
  if (source) t.user_agent = source->profile().user_agent;
  // Channels can carry subtitles that are pictures, which cost the smooth way to show the video.
  if (live) t.properties.emplace_back("sid", "no");
  return t;
}

bool App::monitor_connected() const {
  const char* forced = std::getenv("SMARTZEROS_OUTPUT");
  if (forced && std::string(forced) == "hdmi") return true;
  player::HdmiConnector c;
  return player::find_connected_hdmi(c);
}

player::VideoOut App::video_out(bool any) const {
  player::VideoOut out;
  const char* forced = std::getenv("SMARTZEROS_OUTPUT");
  const std::string f = forced ? forced : "";
  if (f == "lcd") return out;
  player::HdmiConnector c;
  const bool found = player::find_connected_hdmi(c);
  const bool want = any || f == "hdmi" || config.output == store::Output::Hdmi || (config.output == store::Output::Auto && found);
  if (!want) return out;
  if (!found && f != "hdmi") return out;  // asked for HDMI but no monitor: the caller says so
  out.hdmi = true;
  // The Pi desktop on the monitor owns the screen: play in a window there. SMARTZEROS_HDMI_MODE=drm skips it.
  const char* mode = std::getenv("SMARTZEROS_HDMI_MODE");
  if (!(mode && std::string(mode) == "drm")) player::find_desktop_session(out.desktop);
  out.drm_device = found ? c.device : "/dev/dri/card0";
  out.drm_connector = found ? c.connector : "HDMI-A-1";
  out.monitor_sound = config.hdmi_sound_on_monitor;
  return out;
}

ImageRef image_of(const iptv::Entry& e) {
  ImageRef r;
  r.url = e.image;
  if (r.url.rfind("http", 0) != 0) r.url.clear();  // relative paths and data: URLs are not fetched
  r.contain = e.kind == iptv::Kind::Live;
  r.bg = e.kind == iptv::Kind::Live ? 0x1F2630 : 0x1F2630;
  return r;
}

// ---------- Playback ----------

Playback::Playback(App& app, std::unique_ptr<player::Player> engine)
    : app_(app), engine_(std::move(engine)), alive_(Worker::make_alive()) {}

Playback::~Playback() {
  *alive_ = false;
  stop();
}

const iptv::Entry& Playback::current() const {
  static const iptv::Entry kNone;
  if (index_ < 0 || index_ >= static_cast<int>(queue_.size())) return kNone;
  return queue_[static_cast<size_t>(index_)];
}

void Playback::play(std::vector<iptv::Entry> queue, int index, double start_s) {
  if (queue.empty() || index < 0 || index >= static_cast<int>(queue.size()) || !app_.source) return;
  stop();
  queue_ = std::move(queue);
  index_ = index;
  previous_index_ = -1;
  catchup_ = false;
  tune(start_s);
}

void Playback::play_catchup(const iptv::Entry& channel, const iptv::Programme& programme) {
  if (!app_.source) return;
  stop();
  queue_ = {channel};
  index_ = 0;
  previous_index_ = -1;
  catchup_ = true;
  programme_ = programme;
  tune(0);
}

void Playback::tune(double start_s) {
  retries_ = monitor_retries_ = 0;
  processor_ = decoder_again_ = heavy_told_ = false;
  guide_.clear();
  guide_at_ = 0;
  start_current(start_s);
  if (!active_) return;
  const iptv::Entry& item = current();
  if (app_.library && !catchup_) app_.library->record(item, start_s, item.duration_s);
  if (item.kind == iptv::Kind::Live) refresh_guide();
}

void Playback::start_current(double start_s) {
  active_ = true;
  dead_.clear();
  retry_at_ = 0;
  state_ = player::State{};
  state_.position_s = start_s;
  started_ms_ = last_save_ = now_;
  const iptv::Entry& item = current();
  out_ = app_.video_out();
  if (!out_.hdmi && app_.config.output == store::Output::Hdmi && !app_.monitor_connected()) {
    app_.toast->show("No monitor on the HDMI port. Playing here.", Toast::Kind::Warning, 3000);
  }
  const std::string url = catchup_ ? app_.source->catchup_url(item, programme_) : app_.source->stream_url(item, app_.config.live_format);
  player::Tuning tune = app_.tuning(is_live());
  tune.processor = tune.processor || processor_;
  if (!engine_->start(url, start_s, true, app_.config.volume, app_.source->http_headers(), out_, tune)) give_up(engine_->poll(now_).error);
}

void Playback::restart_at(double at) {
  save_progress();
  engine_->stop();
  start_current(is_live() ? 0 : at);
}

void Playback::give_up(const std::string& why) {
  log::error("playback failed: %s", why.c_str());
  save_progress();
  engine_->stop();
  if (is_live()) {
    dead_ = why.empty() ? "This channel cannot be played" : why;
    return;
  }
  app_.toast->show(why.empty() ? "Cannot play this" : why, Toast::Kind::Error, 4500);
  active_ = false;
}

void Playback::refresh_guide() {
  if (!app_.source || current().kind != iptv::Kind::Live || catchup_) return;
  guide_at_ = now_;
  auto src = app_.source;
  const iptv::Entry ch = current();
  const std::string key = ch.key();
  app_.guide->run(
      alive_, [src, ch] { return src->epg(ch, 4); },
      [this, key](iptv::Result<std::vector<iptv::Programme>> r) {
        if (!active_ || current().key() != key || !r.ok()) return;
        guide_ = std::move(r.value);
      });
}

void Playback::save_progress() {
  if (!active_ || !app_.library || catchup_ || !state_.started) return;  // not before it runs: a failure would lose the spot
  const iptv::Entry& e = current();
  if (!e.is_video_on_demand()) return;
  const double dur = state_.duration_s > 0 ? state_.duration_s : e.duration_s;
  app_.library->record(e, state_.position_s, dur);
}

void Playback::stop() {
  if (!active_) return;
  save_progress();
  engine_->stop();
  active_ = false;
  dead_.clear();
}

void Playback::next() {
  if (!active_) return;
  if (is_live()) {
    zap(1);
    return;
  }
  if (catchup_ || index_ + 1 >= static_cast<int>(queue_.size())) {
    stop();
    return;
  }
  save_progress();
  engine_->stop();
  ++index_;
  tune(0);
}

void Playback::prev() {
  if (!active_) return;
  if (is_live()) {
    zap(-1);
    return;
  }
  if (state_.position_s > 5 || index_ == 0 || catchup_) {
    seek(-state_.position_s);
    return;
  }
  save_progress();
  engine_->stop();
  --index_;
  tune(0);
}

void Playback::zap(int delta) {
  if (!is_live() || queue_.size() < 2) return;
  const int n = static_cast<int>(queue_.size());
  engine_->stop();
  previous_index_ = index_;
  index_ = ((index_ + delta) % n + n) % n;
  tune(0);
}

void Playback::zap_back() {
  if (!is_live() || previous_index_ < 0 || previous_index_ >= static_cast<int>(queue_.size())) return;
  engine_->stop();
  std::swap(index_, previous_index_);
  tune(0);
}

void Playback::toggle_pause() {
  if (!active_ || !dead_.empty()) return;
  engine_->set_paused(!state_.paused);
  state_.paused = !state_.paused;
}

void Playback::seek(double seconds) {
  if (!active_ || is_live()) return;
  engine_->command({"seek", std::to_string(seconds), "relative"});
}

void Playback::change_volume(int delta) {
  app_.config.volume = std::clamp(app_.config.volume + delta, 0, 100);
  engine_->set_volume(app_.config.volume);
  app_.toast->show("Volume " + std::to_string(app_.config.volume) + "%", Toast::Kind::Info, 900);
}

void Playback::switch_output() {
  if (!active_) return;
  const bool to_hdmi = !out_.hdmi;
  if (to_hdmi && !app_.monitor_connected()) {
    app_.toast->show("No monitor on the HDMI port", Toast::Kind::Warning, 2500);
    return;
  }
  app_.config.output = to_hdmi ? store::Output::Hdmi : store::Output::Lcd;
  app_.save();
  app_.toast->show(to_hdmi ? "Playing on the HDMI monitor" : "Playing on the Cardputer screen", Toast::Kind::Info, 2000);
  restart_at(position());
}

bool Playback::render(uint8_t* buf, int w, int h, size_t stride) {
  if (!active_ || !dead_.empty()) return false;
  return engine_->render(buf, w, h, stride);
}

void Playback::watch_monitor() {
  const bool there = app_.monitor_connected();
  monitor_gone_ = there ? 0 : monitor_gone_ + 1;
  if (there && monitor_seen_ && !monitor_there_) {
    log::info("HDMI monitor plugged in");
    move_to_monitor_ = active_ && !out_.hdmi;
  }
  if (there || monitor_gone_ >= 2) {
    monitor_there_ = there;
    monitor_seen_ = true;
  }
  if (monitor_gone_ >= 2 && active_ && out_.hdmi) {
    log::info("HDMI monitor unplugged, playing on the LCD");
    app_.toast->show("Monitor unplugged. Playing here.", Toast::Kind::Info, 2500);
    restart_at(position());
  }
  if (monitor_gone_ == 1) return;  // decide next time
  // The desktop stays covered as long as the app is open, also while a video plays on the small screen.
  const player::VideoOut held = app_.video_out(true), out = app_.video_out();
  engine_->hold_monitor(held.hdmi ? &held : nullptr, now_);
  if (!active_) engine_->prepare(out);
  if (!active_ || out_.hdmi || !out.hdmi) move_to_monitor_ = false;
  // Plugging it in starts the desktop, which takes a while: move once our window is there.
  if (move_to_monitor_ && engine_->holds_monitor()) {
    move_to_monitor_ = false;
    restart_at(position());
  }
}

void Playback::tick(uint32_t now) {
  now_ = now;
  if (now - monitor_at_ >= 1000) {
    monitor_at_ = now;
    watch_monitor();
  }
  if (!active_ || !dead_.empty()) return;
  if (retry_at_) {
    if (static_cast<int32_t>(now - retry_at_) >= 0) start_current(0);
    return;
  }
  state_ = engine_->poll(now);
  if (state_.needs_processor && !processor_) {
    processor_ = true;
    app_.toast->show("These subtitles are pictures. The video may not be smooth with them.", Toast::Kind::Info, 3500);
    restart_at(position());
    return;
  }
  if (state_.decoder_failed && !processor_) {
    // One that worked and then hung mostly works again. One that never showed anything does not.
    processor_ = decoder_again_ || !state_.started;
    decoder_again_ = true;
    log::warn("the hardware decoder failed, %s", processor_ ? "going on with the processor" : "trying it once more");
    restart_at(position());
    return;
  }
  if (state_.picture_failed) {
    if (monitor_retries_++ == 0) {
      log::warn("no picture on the monitor, trying once more");
      restart_at(position());
      return;
    }
    give_up("The monitor shows no picture. o plays on the Cardputer.");
    return;
  }
  if (!state_.heavy.empty() && !state_.failed && !heavy_told_) {
    heavy_told_ = true;
    app_.toast->show("Much for the Zero (" + state_.heavy + "). It may not be smooth.", Toast::Kind::Warning, 4000);
  }
  const uint32_t took = now - started_ms_;
  if ((state_.failed || state_.ended) && is_live() && state_.heavy.empty() && (state_.started ? retries_ < 3 : retries_ < 1 && took < 8000)) {
    // Channels drop now and then, and a provider that allows one stream may still count the last one: tune in again.
    ++retries_;
    log::warn("live stream ended (%s), reconnecting (%d)", state_.error.c_str(), retries_);
    app_.toast->show("Reconnecting...", Toast::Kind::Warning, 1500);
    engine_->stop();
    retry_at_ = std::max<uint32_t>(1, now + 1000);
    return;
  }
  // Some servers keep the line open and never send anything.
  const bool silent = !state_.started && !state_.paused && took > (state_.loaded ? 40000u : 25000u);
  if (state_.failed || silent || (state_.ended && (is_live() || !state_.started))) {
    if (state_.failed && !state_.heavy.empty()) give_up("Too much for the Zero: " + state_.heavy);
    else if (is_live()) log::warn("channel: %s", state_.error.c_str()), give_up("This channel does not answer. It may be off the air.");
    else give_up(state_.error.empty() ? "The video does not start" : state_.error);
    return;
  }
  if (state_.ended) {
    if (current().kind == iptv::Kind::Episode && app_.config.autoplay_next && !catchup_) {
      if (app_.library) app_.library->record(current(), state_.duration_s, state_.duration_s);
      next();
    } else {
      if (app_.library && current().is_video_on_demand()) app_.library->record(current(), state_.duration_s, state_.duration_s);
      active_ = false;
      engine_->stop();
    }
    return;
  }
  if (state_.started && state_.position_s > 10) retries_ = 0;
  if (current().is_video_on_demand() && now - last_save_ >= 15000) {
    last_save_ = now;
    save_progress();
  }
  if (is_live()) {
    // The programme changes: ask again when the current one ends, and every few minutes.
    const time_t t = std::time(nullptr);
    const bool stale = guide_.empty() ? now - guide_at_ > 60000 : (guide_.front().end <= t || now - guide_at_ > 300000);
    if (stale && now - guide_at_ > 15000) refresh_guide();
  }
}

// ---------- open_entry ----------

void open_entry(App& app, const iptv::Entry& e, const std::vector<iptv::Entry>& siblings, int index) {
  switch (e.kind) {
    case iptv::Kind::Live: {
      std::vector<iptv::Entry> queue;
      int at = 0;
      for (int i = 0; i < static_cast<int>(siblings.size()); ++i) {
        if (siblings[static_cast<size_t>(i)].kind != iptv::Kind::Live) continue;
        if (i == index) at = static_cast<int>(queue.size());
        queue.push_back(siblings[static_cast<size_t>(i)]);
      }
      if (queue.empty()) queue.push_back(e);
      app.playback->play(std::move(queue), at, 0);
      app.nav->push(make_player_screen(app));
      return;
    }
    case iptv::Kind::Movie: app.nav->push(make_movie_screen(app, e)); return;
    case iptv::Kind::Series: app.nav->push(make_series_screen(app, e)); return;
    case iptv::Kind::Episode: {
      std::vector<iptv::Entry> queue;
      int at = 0;
      for (int i = 0; i < static_cast<int>(siblings.size()); ++i) {
        if (siblings[static_cast<size_t>(i)].kind != iptv::Kind::Episode) continue;
        if (i == index) at = static_cast<int>(queue.size());
        queue.push_back(siblings[static_cast<size_t>(i)]);
      }
      if (queue.empty()) queue.push_back(e);
      double start = 0;
      if (app.library) {
        const store::HistoryItem* h = app.library->find(e.key());
        if (h && !h->finished() && h->position_s > 30) start = h->position_s - 5;
      }
      app.playback->play(std::move(queue), at, start);
      app.nav->push(make_player_screen(app));
      return;
    }
  }
}

// ---------- main loop ----------

namespace {
std::atomic<bool> g_quit{false};
constexpr unsigned kQuitSeconds = 1;  // the launcher kills us two seconds later

// A hanging player or download must not keep the program from ending.
void on_quit_signal(int) {
  g_quit = true;
  alarm(kQuitSeconds);
}
void on_quit_late(int) { _exit(0); }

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
  log::info("SmartZeros %s starting, data in %s", SMARTZEROS_VERSION, app.dir.c_str());

  std::signal(SIGINT, on_quit_signal);
  std::signal(SIGTERM, on_quit_signal);
  std::signal(SIGALRM, on_quit_late);
  app.demo = env_on("SMARTZEROS_DEMO");
  // First of all, the desktop on the monitor goes.
  auto engine = app.demo || env_on("SMARTZEROS_FAKE_PLAYER") ? player::make_fake_player() : player::make_player();
  if (const player::VideoOut out = app.video_out(true); out.hdmi) engine->hold_monitor(&out, platform::tick_ms());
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
  std::unique_ptr<net::Http> http;
  if (app.demo) http = make_demo_server();
  else http = std::make_unique<net::CurlHttp>();
  app.http = http.get();

  {
    // Scope: everything that owns LVGL objects or threads goes away before lv_deinit.
    Worker api("api");
    Worker guide("guide");
    Worker bulk("bulk");
    // Before the Navigator: cards on screens hold pictures from it, so it must go last.
    ImageCache images(*app.http, 3 * 1024 * 1024);
    app.images = &images;
    Navigator nav(screen);
    Toast toast(lv_layer_top(), app.fonts);
    if (!player::has_media_engine()) log::error("this build has no media engine (libmpv): playback will fail");
    Playback playback(app, std::move(engine));
    app.api = &api;
    app.guide = &guide;
    app.bulk = &bulk;
    app.nav = &nav;
    app.toast = &toast;
    app.playback = &playback;

    if (app.demo && app.config.profiles.empty()) {
      store::Profile p;
      p.id = "demo";
      p.name = "Demo TV";
      p.type = store::Profile::Type::Xtream;
      p.server = "http://demo.smartzeros.tv";
      p.username = "demo";
      p.password = "demo";
      app.config.profiles.push_back(p);
      app.save();
    }
    // The profile list starts the last profile by itself (with a moment to pick another).
    nav.reset(make_profiles_screen(app));
    nav.apply();

    if (damaged) toast.show("Settings file was damaged. Starting fresh.", Toast::Kind::Warning, 4000);
    else if (crashed_before) toast.show("SmartZeros closed unexpectedly last time. A report was saved.", Toast::Kind::Warning, 4000);

    std::unique_ptr<Script> script;
    if (const char* s = std::getenv("SMARTZEROS_SCRIPT")) script = std::make_unique<Script>(s);

    std::vector<KeyEvent> keys;
    uint32_t last_frame = platform::tick_ms(), esc_since = 0;
    while (!g_quit) {
      app.now = platform::tick_ms();
      keys.clear();
      if (!plat->poll(keys)) break;
      if (script && !script->tick(app.now, keys, *plat, api.busy())) break;

      for (const auto& raw : keys) {
        // Media keys work on every screen.
        if (playback.active()) {
          bool used = true;
          switch (raw.key) {
            case Key::PlayPause: playback.toggle_pause(); break;
            case Key::Next: playback.next(); break;
            case Key::Prev: playback.prev(); break;
            case Key::VolumeUp: playback.change_volume(5); break;
            case Key::VolumeDown: playback.change_volume(-5); break;
            default: used = false;
          }
          if (used) continue;
        }
        if (raw.key == Key::SwitchLanguage) {
          cz::arabic::toggle();
          TextField::redraw_all();
          toast.show(cz::arabic::active() ? "Arabic keyboard  \xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A" : "English keyboard",
                     Toast::Kind::Info, 1200);
          continue;
        }
        if (raw.key == Key::Esc) {
          // Held for three seconds: leaves, as in the launcher's other apps. Until then it counts as one key.
          if (!raw.repeat) esc_since = app.now;
          else if (app.now - esc_since >= 3000) g_quit = true;
          if (raw.repeat) continue;
        }
        Screen* top = nav.top();
        if (!top) continue;
        const KeyEvent k = top->wants_text() ? raw : translate_navigation_key(raw);
        top->on_key(k);
        nav.apply();  // a key may open or close a screen; the next key goes to the new one
      }

      api.pump();
      guide.pump();
      bulk.pump();
      images.pump();
      nav.apply();
      playback.tick(app.now);
      if (Screen* top = nav.top()) top->tick(app.now);
      nav.apply();
      toast.tick(app.now);
      const uint32_t wait = lv_timer_handler();
      // Sleep less while a video plays (frames), more when idle (battery).
      const uint32_t frame = playback.active() ? 8 : std::min<uint32_t>(wait, 20);
      const uint32_t spent = platform::tick_ms() - last_frame;
      if (spent < frame) usleep((frame - spent) * 1000);
      last_frame = platform::tick_ms();
    }
    log::info("quitting");
    alarm(kQuitSeconds);
    app.save();
    playback.stop();
    app.playback = nullptr;
    nav.reset(nullptr);
    nav.apply();  // screens (and their pictures) go before the image cache
    app.images = nullptr;
  }
  net::global_cleanup();
  log::info("bye");
  return 0;
}

}  // namespace smartzeros::ui
