#include "ui/app.h"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>

#include "core/arabic_keys.h"
#include "core/crash.h"
#include "core/log.h"
#include "net/http.h"
#include "platform/platform.h"
#include "player/fake.h"
#include "ui/demo_server.h"
#include "ui/images.h"
#include "ui/script.h"

namespace zerostream::ui {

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

void App::error(const media::Error& e) {
  std::string msg = e.message;
  if (e.kind == media::ErrorKind::Network) msg = "Cannot reach the source (" + e.message + ")";
  toast->show(msg, Toast::Kind::Error, 3500);
}

void App::use_source(const std::string& id) {
  config.source = id;
  save();
  if (home.source != id) load_home();
}

void App::load_home() {
  const int ticket = home.ticket + 1, revision = home.revision + 1;
  home = Home{};
  home.ticket = ticket;
  home.revision = revision;
  home.source = source()->id();
  load_more_home();
}

void App::load_more_home() {
  auto src = source();
  if (home.loading || home.next_section >= static_cast<int>(src->sections().size())) return;
  home.loading = true;
  const int section = home.next_section++, ticket = home.ticket;
  api->run(
      std::make_shared<bool>(true), [src, section] { return src->home(section); },
      [this, ticket](media::Result<std::vector<media::Row>> r) {
        if (ticket != home.ticket) return;
        home.loading = false;
        ++home.revision;
        for (auto& row : r.value) if (!row.items.empty()) home.rows.push_back(std::move(row));
        if (r.ok()) {
          // An empty section is no reason to stop.
          if (home.rows.size() < 2) load_more_home();
          return;
        }
        log::warn("home: %s", r.error.message.c_str());
        home.error = r.error.message;
        // One section can fail while the others work; without a network none does.
        if (home.rows.empty() && r.error.kind != media::ErrorKind::Network) load_more_home();
      });
}

void App::reload_extensions(std::function<void(const std::string&)> done) {
  catalog->refresh();
  if (home.source != source()->id()) load_home();  // its extension was removed
  if (catalog->installed().plugins().empty()) {
    auto host = catalog->host();
    bulk->post_job([host] { host->set_jars({}); });
    if (done) done("");
    return;
  }
  reloading_extensions = true;
  auto host = catalog->host();
  auto jars = catalog->installed().jar_paths();
  bulk->run(
      std::make_shared<bool>(true), [host, jars] { return source::Catalog::probe(*host, jars); },
      [this, done](media::Result<json> r) {
        reloading_extensions = false;
        const std::string wrong = r.ok() ? catalog->apply(r.value) : r.error.message;
        if (done) done(wrong);
      });
}

bool App::toggle_favorite(const media::Entry& e) {
  const bool on = library->toggle_favorite(e);
  toast->show(on ? "Added to your library" : "Removed from your library", Toast::Kind::Info, 1500);
  return on;
}

int App::progress(const media::Entry& e) const {
  const store::HistoryItem* h = e.kind == media::Kind::Series ? library->last_episode(e.source, e.id) : library->find(e.key());
  return h && !h->finished() ? h->percent() : 0;
}

bool App::monitor_connected() const {
  const char* forced = std::getenv("ZEROSTREAM_OUTPUT");
  if (forced && std::string(forced) == "hdmi") return true;
  player::HdmiConnector c;
  return player::find_connected_hdmi(c);
}

player::VideoOut App::video_out(bool any) const {
  player::VideoOut out;
  const char* forced = std::getenv("ZEROSTREAM_OUTPUT");
  const std::string f = forced ? forced : "";
  if (f == "lcd") return out;
  player::HdmiConnector c;
  const bool found = player::find_connected_hdmi(c);
  const bool want = any || f == "hdmi" || config.output == store::Output::Hdmi || (config.output == store::Output::Auto && found);
  if (!want) return out;
  if (!found && f != "hdmi") return out;  // asked for HDMI but no monitor: the caller says so
  out.hdmi = true;
  // The Pi desktop on the monitor owns the screen: play in a window there. ZEROSTREAM_HDMI_MODE=drm skips it.
  const char* mode = std::getenv("ZEROSTREAM_HDMI_MODE");
  if (!(mode && std::string(mode) == "drm")) player::find_desktop_session(out.desktop);
  out.drm_device = found ? c.device : "/dev/dri/card0";
  out.drm_connector = found ? c.connector : "HDMI-A-1";
  out.monitor_sound = config.hdmi_sound_on_monitor;
  return out;
}

ImageRef image_of(const media::Entry& e) {
  ImageRef r;
  if (e.image.rfind("http", 0) == 0) r.url = e.image;  // relative paths and data: URLs are not fetched
  r.headers = e.image_headers;
  r.contain = e.kind == media::Kind::Live;
  r.bg = color::kCard;
  return r;
}

// ---------- Playback ----------

Playback::Playback(App& app, std::unique_ptr<player::Player> engine)
    : app_(app), engine_(std::move(engine)), alive_(Worker::make_alive()) {}

Playback::~Playback() {
  *alive_ = false;
  stop();
}

const media::Entry& Playback::current() const {
  static const media::Entry kNone;
  if (index_ < 0 || index_ >= static_cast<int>(queue_.size())) return kNone;
  return queue_[static_cast<size_t>(index_)];
}

void Playback::play(std::vector<media::Entry> queue, int index, double start_s) {
  if (queue.empty() || index < 0 || index >= static_cast<int>(queue.size())) return;
  stop();
  queue_ = std::move(queue);
  index_ = index;
    resolve(start_s);
}

void Playback::resolve(double start_s) {
  active_ = true;
  loading_ = true;
  state_ = player::State{};
  links_ = {};
  link_ = 0;
  subtitle_ = -1;
  retries_ = monitor_retries_ = 0;
  processor_ = decoder_again_ = false;
  start_s_ = start_s;
  // Known before the links are, so the right page opens at once.
  out_ = app_.video_out();
  const media::Entry item = current();
  if (!app_.catalog->has(item.source)) {
    give_up("The extension of this title is not installed");
    return;
  }
  auto src = app_.catalog->find(item.source);
  auto host = app_.catalog->host();
  ++*app_.search_ticket;
  const int ticket = ++ticket_;
  app_.api->run(
      alive_,
      [src, item, host] {
        auto r = src->links(item);
        // Its memory goes to the video now.
        if (r.ok() && !r.value.links.empty()) {
          host->interrupt();  // a search may still use it
          host->stop();
        }
        return r;
      },
      [this, ticket](media::Result<media::Links> r) {
        if (ticket != ticket_ || !active_) return;
        loading_ = false;
        if (!r.ok() || r.value.links.empty()) {
          give_up(r.ok() ? "The source has no video for this title" : r.error.message);
          return;
        }
        links_ = std::move(r.value);
        const int fits = out_.hdmi ? 720 : 480;
        media::sort_links(links_.links, app_.config.quality > 0 ? app_.config.quality : fits);
        const std::string want = app_.config.subtitles;
        for (size_t i = 0; i < links_.subtitles.size() && !want.empty() && subtitle_ < 0; ++i)
          if (media::same_language(links_.subtitles[i].lang, want)) subtitle_ = static_cast<int>(i);
        start_link(start_s_);
      });
}

void Playback::start_link(double start_s) {
  state_ = player::State{};
  start_s_ = start_s;
  started_ms_ = now_;
  subtitle_shown_ = false;
  const media::Entry& item = current();
  const media::Link& link = links_.links[static_cast<size_t>(link_)];
  heavy_told_ = false;
  out_ = app_.video_out();
  if (!out_.hdmi && app_.config.output == store::Output::Hdmi && !app_.monitor_connected()) {
    app_.toast->show("No monitor on the HDMI port. Playing here.", Toast::Kind::Warning, 3000);
  }
  const store::Config& c = app_.config;
  player::Tuning tune;
  tune.live = item.kind == media::Kind::Live;
  tune.processor = processor_ || c.processor_only;
  tune.buffer = static_cast<int>(c.buffer);
  tune.audio = link.audio;
  // Of the variants of a stream, the one of about this many lines.
  const int lines = c.quality > 0 ? c.quality : out_.hdmi ? 720 : 360;
  tune.properties.emplace_back("hls-bitrate", lines <= 360 ? "900000" : lines <= 480 ? "1600000" : lines <= 720 ? "2500000" : "7000000");
  if (c.subtitles.empty()) tune.properties.emplace_back("sid", "no");
  else tune.properties.emplace_back("slang", c.subtitles);
  // The small screen needs bigger letters than a television.
  if (!out_.hdmi) tune.properties.emplace_back("sub-scale", "1.7");
  log::info("playing link %d of %zu: %s, %d lines", link_ + 1, links_.links.size(), link.name.c_str(), link.height);
  if (!engine_->start(link.url, start_s, true, c.volume, link.headers, out_, tune)) {
    give_up(engine_->poll(now_).error);
    return;
  }
  last_save_ = now_;
}

void Playback::give_up(const std::string& why) {
  log::error("playback failed: %s", why.c_str());
  app_.toast->show(why.empty() ? "Cannot play this" : why, Toast::Kind::Error, 4500);
  engine_->stop();
  active_ = false;
  loading_ = false;
}

void Playback::link_failed(const std::string& why) {
  log::warn("link %d failed: %s", link_ + 1, why.c_str());
  const double at = position();
  save_progress();
  engine_->stop();
  if (link_ + 1 >= static_cast<int>(links_.links.size())) {
    give_up(links_.links.size() > 1 ? "None of the links work right now" : why);
    return;
  }
  ++link_;
  app_.toast->show("Trying another link", Toast::Kind::Warning, 1500);
  start_link(at);
}

void Playback::next_link() {
  if (!active_ || loading_) return;
  if (links_.links.size() < 2) {
    app_.toast->show("There is only one link", Toast::Kind::Info, 1500);
    return;
  }
  const double at = is_live() ? 0 : std::max(state_.position_s, state_.started ? 0 : start_s_);
  save_progress();
  engine_->stop();
  link_ = (link_ + 1) % static_cast<int>(links_.links.size());
  retries_ = 0;
  app_.toast->show(link_text(), Toast::Kind::Info, 2500);
  start_link(at);
}

std::string Playback::link_text() const {
  if (links_.links.empty()) return {};
  const media::Link& l = links_.links[static_cast<size_t>(link_)];
  std::string t = l.name;
  const std::string p = std::to_string(l.height) + "p";
  if (l.height > 0 && t.find(p) == std::string::npos) t += " " + p;
  if (links_.links.size() > 1) t += " (" + std::to_string(link_ + 1) + " of " + std::to_string(links_.links.size()) + ")";
  return t;
}

void Playback::show_subtitle() {
  if (subtitle_ < 0) engine_->set("sid", "no");
  else engine_->command({"sub-add", links_.subtitles[static_cast<size_t>(subtitle_)].url, "select"});
}

void Playback::cycle_subtitles() {
  if (!active_ || loading_) return;
  if (links_.subtitles.empty()) {
    app_.toast->show("The source has no subtitles for this", Toast::Kind::Info, 1800);
    return;
  }
  if (++subtitle_ >= static_cast<int>(links_.subtitles.size())) subtitle_ = -1;
  app_.toast->show(subtitle_ < 0 ? "Subtitles off" : "Subtitles: " + media::language_name(links_.subtitles[static_cast<size_t>(subtitle_)].lang), Toast::Kind::Info, 1800);
  show_subtitle();
}

void Playback::save_progress() {
  // Not before it runs: a link that fails would lose the spot.
  if (!active_ || loading_ || !state_.started) return;
  const media::Entry& e = current();
  const double dur = state_.duration_s > 0 ? state_.duration_s : e.duration_s;
  app_.library->record(e, is_live() ? 0 : state_.position_s, is_live() ? 0 : dur);
}

void Playback::stop() {
  if (!active_) return;
  save_progress();
  engine_->stop();
  active_ = false;
  loading_ = false;
}

void Playback::restart_at(double at) {
  save_progress();
  engine_->stop();
  start_link(is_live() ? 0 : at);
}

void Playback::next() {
  if (!active_) return;
  if (index_ + 1 >= static_cast<int>(queue_.size())) {
    app_.toast->show("This is the last one", Toast::Kind::Info, 1500);
    return;
  }
  save_progress();
  engine_->stop();
  ++index_;
  resolve(0);
}

void Playback::prev() {
  if (!active_) return;
  if (state_.position_s > 5 || index_ == 0) {
    seek(-state_.position_s);
    return;
  }
  save_progress();
  engine_->stop();
  --index_;
  resolve(0);
}

void Playback::toggle_pause() {
  if (!active_ || loading_) return;
  engine_->set_paused(!state_.paused);
  state_.paused = !state_.paused;
}

void Playback::seek(double seconds) {
  if (!active_ || loading_ || is_live()) return;
  engine_->command({"seek", std::to_string(seconds), "relative"});
}

void Playback::change_volume(int delta) {
  app_.config.volume = std::clamp(app_.config.volume + delta, 0, 100);
  engine_->set_volume(app_.config.volume);
  app_.toast->show("Volume " + std::to_string(app_.config.volume) + "%", Toast::Kind::Info, 900);
}

void Playback::switch_output() {
  if (!active_ || loading_) return;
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
  if (!active_ || loading_) return false;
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
  if (monitor_gone_ >= 2 && active_ && !loading_ && out_.hdmi) {
    log::info("HDMI monitor unplugged, playing on the LCD");
    app_.toast->show("Monitor unplugged. Playing here.", Toast::Kind::Info, 2500);
    restart_at(position());
  }
  if (monitor_gone_ == 1) return;  // decide next time
  // The desktop stays covered as long as the app is open, also while a video plays on the small screen.
  const player::VideoOut held = app_.video_out(true), out = app_.video_out();
  engine_->hold_monitor(held.hdmi ? &held : nullptr, now_);
  if (!active_ || loading_) engine_->prepare(out);
  if (!active_ || out_.hdmi || !out.hdmi) move_to_monitor_ = false;
  // Plugging it in starts the desktop, which takes a while: move once our window is there.
  if (move_to_monitor_ && !loading_ && engine_->holds_monitor()) {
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
  if (!active_ || loading_) return;
  const bool ran = state_.started;
  state_ = engine_->poll(now);
  if (state_.started && !ran) {
    save_progress();
    if (subtitle_ >= 0 && !subtitle_shown_) show_subtitle();
    subtitle_shown_ = true;
  }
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
    save_progress();
    give_up("The monitor shows no picture. Choose the Cardputer in Settings");
    return;
  }
  if (!state_.heavy.empty() && !state_.failed && !heavy_told_) {
    heavy_told_ = true;
    app_.toast->show("Much for the Zero (" + state_.heavy + "). It may not be smooth.", Toast::Kind::Warning, 4000);
  }
  if ((state_.failed || state_.ended) && is_live() && state_.started && retries_ < 3) {
    // Live streams drop now and then: tune in again.
    ++retries_;
    log::warn("live stream ended (%s), reconnecting (%d)", state_.error.c_str(), retries_);
    app_.toast->show("Reconnecting...", Toast::Kind::Warning, 1500);
    engine_->stop();
    start_link(0);
    return;
  }
  if (state_.failed || (!state_.started && (state_.ended || now - started_ms_ > (state_.loaded ? 40000u : 25000u)))) {
    link_failed(!state_.heavy.empty() && state_.failed ? "Too much for the Zero: " + state_.heavy : state_.error.empty() ? "The video does not start" : state_.error);
    return;
  }
  if (state_.ended) {
    if (!is_live()) app_.library->record(current(), state_.duration_s, state_.duration_s);
    engine_->stop();
    if (current().kind == media::Kind::Episode && app_.config.autoplay_next && index_ + 1 < count()) {
      ++index_;
      resolve(0);
    } else {
      active_ = false;
    }
    return;
  }
  if (state_.started && state_.position_s > 10) retries_ = 0;
  if (!is_live() && now - last_save_ >= 15000) {
    last_save_ = now;
    save_progress();
  }
}

// ---------- Opening ----------

void play_entry(App& app, std::vector<media::Entry> queue, int index, double start_s) {
  app.playback->play(std::move(queue), index, start_s);
  app.nav->push(make_player_screen(app));
}

void open_entry(App& app, const media::Entry& e) {
  if (e.kind != media::Kind::Episode) {
    app.nav->push(make_details_screen(app, e));
    return;
  }
  // From the history: the page of its show, which knows the episodes around it.
  media::Entry show;
  show.kind = media::Kind::Series;
  show.source = e.source;
  show.id = e.series_id;
  show.name = e.series_name;
  show.image = e.image;
  show.image_headers = e.image_headers;
  app.nav->push(make_details_screen(app, show));
}

std::unique_ptr<Screen> make_tab_screen(App& app, Tab tab) {
  switch (tab) {
    case Tab::Search: return make_search_screen(app);
    case Tab::Library: return make_library_screen(app);
    case Tab::Extensions: return make_extensions_screen(app);
    case Tab::Settings: return make_settings_screen(app);
    default: return make_home_screen(app);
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
  log::info("ZeroStream %s starting, data in %s", ZEROSTREAM_VERSION, app.dir.c_str());

  std::signal(SIGINT, on_quit_signal);
  std::signal(SIGTERM, on_quit_signal);
  std::signal(SIGALRM, on_quit_late);
  app.demo = env_on("ZEROSTREAM_DEMO");
  // First of all, the desktop on the monitor goes.
  auto engine = app.demo || env_on("ZEROSTREAM_FAKE_PLAYER") ? player::make_fake_player() : player::make_player();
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
    Worker bulk("bulk");
    // Before the Navigator: cards on screens hold pictures from it, so it must go last.
    ImageCache images(*app.http, 3 * 1024 * 1024);
    app.images = &images;
    Navigator nav(screen);
    Toast toast(lv_layer_top(), app.fonts);
    if (!player::has_media_engine()) log::error("this build has no media engine (libmpv): playback will fail");
    Playback playback(app, std::move(engine));
    app.api = &api;
    app.bulk = &bulk;
    app.nav = &nav;
    app.toast = &toast;
    app.playback = &playback;

    app.library = std::make_unique<store::Library>(app.dir);
    app.catalog = std::make_unique<source::Catalog>(*app.http, app.dir + "/sources", app.demo ? make_demo_host() : nullptr);
    if (app.demo) start_demo(app);
    nav.reset(make_home_screen(app));
    nav.apply();

    if (damaged) toast.show("Settings file was damaged. Starting fresh.", Toast::Kind::Warning, 4000);
    else if (crashed_before) toast.show("ZeroStream closed unexpectedly last time. A report was saved.", Toast::Kind::Warning, 4000);

    std::unique_ptr<Script> script;
    if (const char* s = std::getenv("ZEROSTREAM_SCRIPT")) script = std::make_unique<Script>(s);

    std::vector<KeyEvent> keys;
    uint32_t esc_since = 0;
    uint32_t last_frame = platform::tick_ms(), idle_at = 0;
    while (!g_quit) {
      app.now = platform::tick_ms();
      keys.clear();
      if (!plat->poll(keys)) break;
      if (script && !script->tick(app.now, keys, *plat, api.busy() || bulk.busy())) break;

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
      bulk.pump();
      images.pump();
      nav.apply();
      playback.tick(app.now);
      if (Screen* top = nav.top()) top->tick(app.now);
      nav.apply();
      toast.tick(app.now);
      if (app.now - idle_at > 10000) {
        idle_at = app.now;
        app.catalog->host()->stop_if_idle(180);
      }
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
    app.catalog->host()->interrupt();  // the workers may wait for it
  }
  app.catalog.reset();
  net::global_cleanup();
  log::info("bye");
  return 0;
}

}  // namespace zerostream::ui
