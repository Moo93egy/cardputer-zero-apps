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
#include "ui/fake_server.h"
#include "ui/images.h"
#include "ui/script.h"

namespace finch::ui {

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

std::shared_ptr<jf::Client> App::make_client(const std::string& url) const {
  jf::ClientInfo info;
  info.device_id = config.device_id;
  info.version = FINCH_VERSION;
  return std::make_shared<jf::Client>(*http, info, url);
}

void App::signed_in(const std::string& url, const std::string& server_name, const jf::Session& s) {
  config.server_url = url;
  if (!server_name.empty()) config.server_name = server_name;
  config.token = s.token;
  config.user_id = s.user_id;
  config.user_name = s.user_name;
  save();
  client = make_client(url);
  client->set_session(s);
  if (images) images->clear();
  log::info("signed in as %s", s.user_name.c_str());
  nav->reset(make_home_screen(*this));
}

void App::sign_out() {
  if (playback) playback->stop();
  if (client) {
    auto c = client;
    reports->post_job([c] { c->logout(); });
  }
  config.token.clear();
  config.user_id.clear();
  config.user_name.clear();
  save();
  if (client) client->set_session({});
  nav->reset(make_login_screen(*this));
}

void App::session_expired() {
  toast->show("Signed out by the server. Please sign in again.", Toast::Kind::Warning, 4000);
  if (playback) playback->stop();
  config.token.clear();
  config.user_id.clear();
  save();
  if (client) client->set_session({});
  nav->reset(make_login_screen(*this));
}

void App::error(const jf::Error& e) {
  if (e.kind == jf::ErrorKind::Unauthorized && !config.token.empty()) {
    session_expired();
    return;
  }
  std::string msg = e.message;
  if (e.kind == jf::ErrorKind::Network) msg = "Cannot reach the server (" + e.message + ")";
  toast->show(msg, Toast::Kind::Error, 3500);
}

jf::StreamOptions App::stream_options(bool hdmi) const {
  jf::StreamOptions o;
  if (hdmi) {
    // The CP0 outputs and decodes at most 1080p at 30 fps. Jellyfin only sends 1080p at about
    // 8 Mbps or more (it shrinks the picture below that), so 1080p asks for 8 Mbps.
    const bool full = config.hdmi_quality == store::HdmiQuality::P1080;
    o.max_width = full ? 1920 : 1280;
    o.max_height = full ? 1080 : 720;
    o.video_bitrate = full ? 8000000 : 3000000;
    o.audio_bitrate = 192000;
    o.max_framerate = 30;
    o.h264_level = full ? 41 : 40;
    return o;
  }
  switch (config.quality) {
    case store::Quality::Low: o.max_width = 320; o.video_bitrate = 350000; o.audio_bitrate = 96000; break;
    case store::Quality::Medium: o.max_width = 320; o.video_bitrate = 700000; o.audio_bitrate = 128000; break;
    case store::Quality::High: o.max_width = 480; o.video_bitrate = 1200000; o.audio_bitrate = 192000; break;
  }
  return o;
}

bool App::monitor_connected() const {
  const char* forced = std::getenv("FINCH_OUTPUT");
  if (forced && std::string(forced) == "hdmi") return true;
  player::HdmiConnector c;
  return player::find_connected_hdmi(c);
}

player::VideoOut App::video_out() const {
  player::VideoOut out;
  const char* forced = std::getenv("FINCH_OUTPUT");
  const std::string f = forced ? forced : "";
  if (f == "lcd") return out;
  player::HdmiConnector c;
  const bool found = player::find_connected_hdmi(c);
  const bool want = f == "hdmi" || config.output == store::Output::Hdmi || (config.output == store::Output::Auto && found);
  if (!want) return out;
  if (!found && f != "hdmi") return out;  // asked for HDMI but no monitor: the caller says so
  out.hdmi = true;
  // The Pi desktop on the monitor owns the screen: play in a window there. FINCH_HDMI_MODE=drm skips it.
  const char* mode = std::getenv("FINCH_HDMI_MODE");
  if (!(mode && std::string(mode) == "drm")) player::find_desktop_session(out.desktop);
  out.drm_device = found ? c.device : "/dev/dri/card0";
  out.drm_connector = found ? c.connector : "HDMI-A-1";
  out.monitor_sound = config.hdmi_sound_on_monitor;
  return out;
}

std::string App::hdmi_description() const {
  return std::string(config.hdmi_quality == store::HdmiQuality::P1080 ? "1080p" : "720p") + " \xC2\xB7 sound on " +
         (config.hdmi_sound_on_monitor ? "the monitor" : "the Cardputer");
}

// ---------- Playback ----------

Playback::Playback(App& app, std::unique_ptr<player::Player> engine)
    : app_(app), engine_(std::move(engine)), alive_(Worker::make_alive()) {}

Playback::~Playback() {
  *alive_ = false;
  stop();
}

const jf::Item& Playback::current() const {
  static const jf::Item kNone;
  if (index_ < 0 || index_ >= static_cast<int>(queue_.size())) return kNone;
  return queue_[static_cast<size_t>(index_)];
}

int64_t Playback::position_ticks() const { return static_cast<int64_t>(state_.position_s * 10000000.0); }

void Playback::play(std::vector<jf::Item> queue, int index, int64_t start_ticks, int audio_index,
                    int subtitle_index) {
  if (queue.empty() || index < 0 || index >= static_cast<int>(queue.size())) return;
  stop();
  queue_ = std::move(queue);
  index_ = index;
  force_lcd_ = false;
  stream_ = app_.stream_options();
  stream_.audio_stream_index = audio_index;
  stream_.subtitle_stream_index = subtitle_index;
  start_current(start_ticks);
}

void Playback::start_current(int64_t start_ticks) {
  active_ = true;
  loading_ = true;
  reported_start_ = false;
  state_ = player::State{};
  const int gen = ++generation_;
  const jf::Item item = current();
  auto client = app_.client;
  if (!client) return;

  out_ = player::VideoOut{};
  if (!item.is_audio() && !force_lcd_) {
    out_ = app_.video_out();
    if (!out_.hdmi && app_.config.output == store::Output::Hdmi && !app_.monitor_connected()) {
      app_.toast->show("No monitor on the HDMI port. Playing here.", Toast::Kind::Warning, 3000);
    }
  }

  auto begin = [this, gen, item, client, start_ticks](jf::PlaybackInfo info) {
    if (gen != generation_ || !active_) return;
    info_ = std::move(info);
    loading_ = false;
    const bool video = !item.is_audio();
    jf::StreamOptions so = app_.stream_options(out_.hdmi);
    so.audio_stream_index = stream_.audio_stream_index;
    so.subtitle_stream_index = stream_.subtitle_stream_index;
    const std::string url = video ? client->video_url(item, info_, so) : client->audio_url(item, info_.play_session_id, so);
    const std::vector<std::string> headers = {"Authorization: " + client->auth_header()};
    bool ok = engine_->start(url, start_ticks / 10000000.0, video, app_.config.volume, headers, out_);
    if (!ok && out_.hdmi) {
      // The monitor could not be opened (busy, unplugged): play on the built-in screen instead.
      log::warn("HDMI output failed (%s), falling back to the LCD", engine_->poll(now_).error.c_str());
      app_.toast->show("Could not use the HDMI monitor. Playing here.", Toast::Kind::Warning, 3000);
      out_ = player::VideoOut{};
      force_lcd_ = true;
      so = app_.stream_options(false);
      so.audio_stream_index = stream_.audio_stream_index;
      so.subtitle_stream_index = stream_.subtitle_stream_index;
      ok = engine_->start(client->video_url(item, info_, so), start_ticks / 10000000.0, video, app_.config.volume, headers, out_);
    }
    if (!ok) {
      const std::string why = engine_->poll(now_).error;
      app_.toast->show(why.empty() ? "Cannot play this item" : why, Toast::Kind::Error, 4000);
      active_ = false;
      return;
    }
    last_report_ = now_;
    const std::string id = item.id, ms = info_.media_source_id, ps = info_.play_session_id;
    app_.reports->post_job([client, id, ms, ps, start_ticks, video] { client->report_start(id, ms, ps, start_ticks, !video); });
    reported_start_ = true;
  };

  if (item.is_audio()) {
    jf::PlaybackInfo info;
    info.media_source_id = item.id;
    info.play_session_id = jf::random_hex(16);
    begin(info);
    return;
  }
  app_.api->run(
      alive_, [client, id = item.id] { return client->playback_info(id); },
      [begin](jf::Result<jf::PlaybackInfo> r) { begin(r.value); });  // playback_info never fails (falls back)
}

void Playback::report_stop() {
  if (!reported_start_ || !app_.client) return;
  reported_start_ = false;
  auto client = app_.client;
  const std::string id = current().id, ms = info_.media_source_id, ps = info_.play_session_id;
  const int64_t ticks = position_ticks();
  app_.reports->post_job([client, id, ms, ps, ticks] { client->report_stopped(id, ms, ps, ticks); });
}

void Playback::stop() {
  if (!active_) return;
  report_stop();
  engine_->stop();
  active_ = false;
  loading_ = false;
  ++generation_;
}

void Playback::next() {
  if (!active_) return;
  if (index_ + 1 >= static_cast<int>(queue_.size())) {
    stop();
    return;
  }
  report_stop();
  engine_->stop();
  ++index_;
  start_current(0);
}

void Playback::prev() {
  if (!active_) return;
  // Like most players: back to the start of the track first, then the previous one.
  if (state_.position_s > 5 || index_ == 0) {
    seek(-state_.position_s);
    return;
  }
  report_stop();
  engine_->stop();
  --index_;
  start_current(0);
}

void Playback::toggle_pause() {
  if (!active_ || loading_) return;
  engine_->set_paused(!state_.paused);
  state_.paused = !state_.paused;
}

void Playback::seek(double seconds) {
  if (!active_ || loading_) return;
  engine_->seek_relative(seconds);
}

void Playback::change_volume(int delta) {
  app_.config.volume = std::clamp(app_.config.volume + delta, 0, 100);
  engine_->set_volume(app_.config.volume);
  app_.toast->show("Volume " + std::to_string(app_.config.volume) + "%", Toast::Kind::Info, 900);
}

void Playback::switch_output() {
  if (!is_video() || loading_) return;
  const bool to_hdmi = !out_.hdmi;
  if (to_hdmi && !app_.monitor_connected()) {
    app_.toast->show("No monitor on the HDMI port", Toast::Kind::Warning, 2500);
    return;
  }
  app_.config.output = to_hdmi ? store::Output::Hdmi : store::Output::Lcd;
  app_.save();
  force_lcd_ = false;
  const int64_t at = position_ticks();
  report_stop();
  engine_->stop();
  app_.toast->show(to_hdmi ? "Playing on the HDMI monitor" : "Playing on the Cardputer screen", Toast::Kind::Info, 2000);
  start_current(at);
}

void Playback::set_tracks(int audio_index, int subtitle_index) {
  if (!active_ || current().is_audio()) return;
  stream_.audio_stream_index = audio_index;
  stream_.subtitle_stream_index = subtitle_index;
  const int64_t at = position_ticks();
  report_stop();
  engine_->stop();
  start_current(at);
}

bool Playback::render(uint8_t* buf, int w, int h, size_t stride) {
  if (!active_ || loading_) return false;
  return engine_->render(buf, w, h, stride);
}

void Playback::tick(uint32_t now) {
  now_ = now;
  if (!active_ || loading_) return;
  state_ = engine_->poll(now);
  if (out_.hdmi && (state_.failed || engine_->video_output_failed())) {
    // The monitor did not work out: same video, same spot, on the built-in screen.
    log::warn("HDMI playback failed (%s), moving to the LCD", state_.error.c_str());
    app_.toast->show("The HDMI monitor did not work. Playing here.", Toast::Kind::Warning, 3000);
    const int64_t at = position_ticks();
    report_stop();
    engine_->stop();
    force_lcd_ = true;
    start_current(at);
    return;
  }
  if (state_.failed) {
    app_.toast->show(state_.error.empty() ? "Playback failed" : state_.error, Toast::Kind::Error, 4000);
    log::error("playback failed: %s", state_.error.c_str());
    stop();
    return;
  }
  if (state_.ended) {
    next();
    return;
  }
  if (reported_start_ && now - last_report_ >= 10000) {
    last_report_ = now;
    auto client = app_.client;
    const std::string id = current().id, ms = info_.media_source_id, ps = info_.play_session_id;
    const int64_t ticks = position_ticks();
    const bool paused = state_.paused, audio = current().is_audio();
    app_.reports->post_job([client, id, ms, ps, ticks, paused, audio] {
      client->report_progress(id, ms, ps, ticks, paused, audio);
    });
  }
}

// ---------- open_item ----------

namespace {

Loader query_loader(jf::ItemQuery q) {
  return [q](jf::Client& c, int start, int limit) {
    jf::ItemQuery x = q;
    x.start = start;
    x.limit = limit;
    return c.items(x);
  };
}

}  // namespace

void open_item(App& app, const jf::Item& item, const std::vector<jf::Item>& siblings, int index) {
  const std::string& t = item.type;
  const std::string& ct = item.collection_type;
  if (item.playable()) {
    if (item.is_audio()) {
      std::vector<jf::Item> queue;
      int at = 0;
      for (int i = 0; i < static_cast<int>(siblings.size()); ++i) {
        if (!siblings[static_cast<size_t>(i)].is_audio()) continue;
        if (i == index) at = static_cast<int>(queue.size());
        queue.push_back(siblings[static_cast<size_t>(i)]);
      }
      if (queue.empty()) queue.push_back(item);
      app.playback->play(std::move(queue), at, item.user.position_ticks);
      app.nav->push(make_player_screen(app));
    } else {
      app.nav->push(make_detail_screen(app, item));
    }
    return;
  }
  if (t == "Series") {
    app.nav->push(make_detail_screen(app, item));
    return;
  }
  if (t == "Season") {
    app.nav->push(make_episodes_screen(app, item));
    return;
  }
  if (t == "MusicAlbum") {
    app.nav->push(make_album_screen(app, item));
    return;
  }

  jf::ItemQuery q;
  q.parent_id = item.id;
  Shape grid = Shape::Portrait;
  bool use_grid = false;
  if (t == "CollectionFolder" || t == "UserView") {
    use_grid = true;
    q.recursive = true;
    if (ct == "movies") {
      q.include_types = "Movie";
    } else if (ct == "tvshows") {
      q.include_types = "Series";
    } else if (ct == "music") {
      q.include_types = "MusicAlbum";
      grid = Shape::Square;
    } else if (ct == "boxsets") {
      q.include_types = "BoxSet";
    } else if (ct == "musicvideos") {
      q.include_types = "MusicVideo";
    } else {
      // Playlists, home videos, mixed folders: a plain list of what is inside.
      use_grid = false;
      q.recursive = false;
      if (ct == "playlists") q.sort_by.clear();
    }
  } else if (t == "BoxSet") {
    use_grid = true;
    q.sort_by = "ProductionYear,SortName";
  } else if (t == "Playlist") {
    q.sort_by.clear();  // keep the playlist order
  } else if (t == "MusicArtist") {
    use_grid = true;
    grid = Shape::Square;
    q.parent_id.clear();
    q.recursive = true;
    q.include_types = "MusicAlbum";
    q.artist_id = item.id;
    q.sort_by = "ProductionYear,SortName";
  }
  if (use_grid) app.nav->push(make_grid_screen(app, item.name, query_loader(q), grid));
  else app.nav->push(make_browse_screen(app, item.name, query_loader(q)));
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
  log::info("Finch %s starting, data in %s", FINCH_VERSION, app.dir.c_str());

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
  if (app.config.device_id.empty()) {
    app.config.device_id = jf::random_hex(16);
    app.save();
  }

  app.demo = env_on("FINCH_DEMO");
  std::unique_ptr<net::Http> http;
  if (app.demo) http = make_fake_server();
  else http = std::make_unique<net::CurlHttp>();
  app.http = http.get();

  {
    // Scope: everything that owns LVGL objects or threads goes away before lv_deinit.
    Worker api("api");
    Worker reports("reports");
    // Before the Navigator: cards on screens hold pictures from it, so it must go last.
    ImageCache images([&app] { return app.client; }, 3 * 1024 * 1024);
    app.images = &images;
    Navigator nav(screen);
    Toast toast(lv_layer_top(), app.fonts);
    if (!player::has_media_engine()) log::error("this build has no media engine (libmpv): playback will fail");
    Playback playback(app, player::make_player(app.demo || env_on("FINCH_FAKE_PLAYER")));
    app.api = &api;
    app.reports = &reports;
    app.nav = &nav;
    app.toast = &toast;
    app.playback = &playback;

    if (app.demo && app.config.server_url.empty()) {
      app.config.server_url = "http://demo.local:8096";
      app.config.server_name = "Demo server";
    }
    if (!app.config.server_url.empty()) {
      app.client = app.make_client(app.config.server_url);
      if (app.config.signed_in()) app.client->set_session({app.config.token, app.config.user_id, app.config.user_name});
    }
    if (app.config.signed_in()) nav.reset(make_home_screen(app));
    else if (!app.config.server_url.empty()) nav.reset(make_login_screen(app));
    else nav.reset(make_server_screen(app));
    nav.apply();

    if (damaged) toast.show("Settings file was damaged. Starting fresh.", Toast::Kind::Warning, 4000);
    else if (crashed_before) toast.show("Finch closed unexpectedly last time. A report was saved.", Toast::Kind::Warning, 4000);

    std::unique_ptr<Script> script;
    if (const char* s = std::getenv("FINCH_SCRIPT")) script = std::make_unique<Script>(s);

    std::vector<KeyEvent> keys;
    uint32_t last_frame = platform::tick_ms();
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
        Screen* top = nav.top();
        if (!top) continue;
        const KeyEvent k = top->wants_text() ? raw : translate_navigation_key(raw);
        top->on_key(k);
        nav.apply();  // a key may open or close a screen; the next key goes to the new one
      }

      api.pump();
      reports.pump();
      images.pump();
      nav.apply();
      playback.tick(app.now);
      if (Screen* top = nav.top()) top->tick(app.now);
      nav.apply();
      toast.tick(app.now);
      const uint32_t wait = lv_timer_handler();
      // Sleep less while a video plays (frames), more when idle (battery).
      const uint32_t frame = playback.is_video() ? 8 : std::min<uint32_t>(wait, 20);
      const uint32_t spent = platform::tick_ms() - last_frame;
      if (spent < frame) usleep((frame - spent) * 1000);
      last_frame = platform::tick_ms();
    }
    log::info("quitting");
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

}  // namespace finch::ui
