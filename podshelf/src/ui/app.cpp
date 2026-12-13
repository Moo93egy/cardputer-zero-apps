#include "ui/app.h"

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "core/arabic_keys.h"
#include "core/rss.h"
#include "core/text.h"
#include "ui/screens.h"
#include "ui/theme.h"
#include "ui/widgets.h"

namespace podshelf::app {

namespace {

volatile std::sig_atomic_t g_signal_quit = 0;
void on_signal(int) { g_signal_quit = 1; }

std::string find_asset(const std::string& rel) {
  std::vector<std::filesystem::path> roots;
  if (const char* env = std::getenv("PODSHELF_ASSETS"); env && *env) roots.emplace_back(env);
  roots.emplace_back(PODSHELF_ASSETS_SOURCE_DIR);
  roots.emplace_back("/usr/share/podshelf");
  for (const auto& r : roots) {
    std::error_code ec;
    if (std::filesystem::exists(r / rel, ec)) return (r / rel).string();
  }
  return {};
}

const lv_font_t* load_font(const std::string& file, uint32_t size, const lv_font_t* fallback) {
  const std::string path = find_asset("fonts/" + file);
  if (path.empty()) return fallback;
  lv_font_t* f = lv_freetype_font_create(path.c_str(), LV_FREETYPE_FONT_RENDER_MODE_BITMAP, size,
                                         LV_FREETYPE_FONT_STYLE_NORMAL);
  if (!f) return fallback;
  f->fallback = fallback;  // LVGL symbols (play, pause...) come from the built-in font
  return f;
}

constexpr double kSpeeds[] = {0.8, 1.0, 1.2, 1.5, 1.75, 2.0};
constexpr int kSleepSteps[] = {0, 5, 15, 30, 45, 60, -1};

}  // namespace

// --- Screen ---

Screen::~Screen() {
  *alive_ = false;
  if (root_) lv_obj_delete(root_);
}

void Screen::async(std::function<std::function<void()>()> job) {
  std::weak_ptr<bool> alive = alive_;
  app_.run_async([job = std::move(job), alive]() -> std::function<void()> {
    auto done = job();
    return [done = std::move(done), alive] {
      if (auto a = alive.lock(); a && *a && done) done();
    };
  });
}

void Screen::abs(std::function<std::function<void()>(AbsClient&)> job) { app_.abs_async(std::move(job), alive_); }

// --- App ---

App::App(platform::Platform& platform, State& state, Http& http, Player& player, Downloads& downloads, bool demo)
    : platform_(platform), state_(state), http_(http), player_(player), downloads_(downloads), demo_(demo) {
  worker_ = std::thread([this] { worker_loop(); });
  load_fonts();
  player_.set_speed(state_.settings().speed);
  player_.set_volume(state_.settings().volume);
}

App::~App() {
  {
    std::lock_guard<std::mutex> lock(mu_);
    stopping_ = true;
  }
  cv_.notify_all();
  if (worker_.joinable()) worker_.join();
  if (refresher_.joinable()) refresher_.join();
}

void App::load_fonts() {
  fonts_.small = load_font("DejaVuSansCondensed.ttf", 12, &lv_font_montserrat_12);
  fonts_.small_bold = load_font("DejaVuSansCondensed-Bold.ttf", 12, &lv_font_montserrat_12);
  fonts_.normal = load_font("DejaVuSansCondensed.ttf", 14, &lv_font_montserrat_14);
  fonts_.bold = load_font("DejaVuSansCondensed-Bold.ttf", 14, &lv_font_montserrat_14);
  fonts_.title = load_font("DejaVuSansCondensed-Bold.ttf", 18, &lv_font_montserrat_16);
}

void App::worker_loop() {
  for (;;) {
    std::function<void()> job;
    {
      std::unique_lock<std::mutex> lock(mu_);
      cv_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
      if (stopping_ && jobs_.empty()) return;
      job = std::move(jobs_.front());
      jobs_.pop_front();
    }
    job();
  }
}

void App::run_async(std::function<std::function<void()>()> job) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    jobs_.push_back([this, job = std::move(job)] {
      auto done = job();
      std::lock_guard<std::mutex> l(mu_);
      if (done) ui_queue_.push_back(std::move(done));
    });
  }
  cv_.notify_one();
}

void App::abs_async(std::function<std::function<void()>(AbsClient&)> job, std::weak_ptr<bool> alive) {
  const AbsAccount account = state_.abs();
  const bool has_alive = !alive.expired();
  run_async([this, job = std::move(job), account, alive, has_alive]() -> std::function<void()> {
    auto client = std::make_shared<AbsClient>(http_, account);
    auto done = job(*client);
    return [this, client, done = std::move(done), alive, has_alive] {
      if (client->tokens_changed() && state_.abs().server == client->account().server) {
        state_.abs() = client->account();
        save_state();
      }
      if (has_alive) {
        auto a = alive.lock();
        if (!a || !*a) return;
      }
      if (done) done();
    };
  });
}

void App::post_ui(std::function<void()> fn) {
  std::lock_guard<std::mutex> lock(mu_);
  ui_queue_.push_back(std::move(fn));
}

void App::drain_ui_queue() {
  std::deque<std::function<void()>> q;
  {
    std::lock_guard<std::mutex> lock(mu_);
    q.swap(ui_queue_);
  }
  for (auto& f : q) f();
}

void App::push(std::unique_ptr<Screen> screen) {
  if (!stack_.empty() && !screen->overlay()) lv_obj_add_flag(stack_.back()->root(), LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* root = lv_obj_create(lv_screen_active());
  make_plain(root);
  lv_obj_set_size(root, kScreenW, kScreenH);
  lv_obj_set_pos(root, 0, 0);
  lv_obj_set_style_bg_color(root, rgb(color::kBg), 0);
  lv_obj_set_style_bg_opa(root, screen->overlay() ? LV_OPA_60 : LV_OPA_COVER, 0);
  screen->set_root(root);
  screen->build(root);
  stack_.push_back(std::move(screen));
  if (toast_) lv_obj_move_foreground(toast_);
}

void App::pop() {
  if (stack_.size() <= 1) {
    quit();
    return;
  }
  stack_.pop_back();
  lv_obj_remove_flag(stack_.back()->root(), LV_OBJ_FLAG_HIDDEN);
  stack_.back()->resumed();
}

void App::open_tab(int tab) {
  stack_.clear();
  switch (tab) {
    case kTabPodcasts: push(std::make_unique<SubscriptionsScreen>(*this)); break;
    case kTabBooks: push(std::make_unique<AbsHomeScreen>(*this)); break;
    case kTabSettings: push(std::make_unique<SettingsScreen>(*this)); break;
    default: push(std::make_unique<HomeScreen>(*this)); break;
  }
}

void App::pop_to_root() {
  while (stack_.size() > 1) stack_.pop_back();
  lv_obj_remove_flag(stack_.back()->root(), LV_OBJ_FLAG_HIDDEN);
  stack_.back()->resumed();
}

void App::toast(const std::string& text, bool error) {
  if (!toast_) {
    toast_ = lv_label_create(lv_screen_active());
    lv_obj_set_style_text_font(toast_, fonts_.small, 0);
    lv_obj_set_style_bg_opa(toast_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(toast_, 8, 0);
    lv_obj_set_style_pad_ver(toast_, 3, 0);
    lv_obj_set_style_radius(toast_, 4, 0);
    lv_obj_set_style_max_width(toast_, kScreenW - 20, 0);
    lv_label_set_long_mode(toast_, LV_LABEL_LONG_MODE_WRAP);
  }
  lv_obj_set_style_bg_color(toast_, rgb(error ? 0x5A1F1C : 0x2A3446), 0);
  lv_obj_set_style_text_color(toast_, rgb(error ? 0xFFD7D4 : color::kText), 0);
  lv_label_set_text(toast_, text.c_str());
  lv_obj_align(toast_, LV_ALIGN_BOTTOM_MID, 0, -kFooterH - 4);
  lv_obj_remove_flag(toast_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(toast_);
  toast_until_ = platform::tick_ms() + (error ? 4000 : 2200);
}

void App::save_state() {
  if (!state_.save()) std::fprintf(stderr, "could not save %s/state.json\n", state_.dir().c_str());
}

// --- playback ---

void App::finish_session(bool blocking) {
  if (!now_.active) return;
  save_progress(true);
  if (now_.item.source == PlayItem::Source::Abs && !now_.abs_session.empty()) {
    const std::string id = now_.abs_session;
    const double pos = player_.status().position;
    const double dur = now_.item.duration;
    const double listened = now_.listened;
    now_.abs_session.clear();
    if (blocking) {
      AbsClient c(http_, state_.abs());
      c.close_session(id, pos, listened, dur);
    } else {
      abs_async([id, pos, listened, dur](AbsClient& c) -> std::function<void()> {
        c.close_session(id, pos, listened, dur);
        return nullptr;
      });
    }
  }
}

void App::play_podcast(const Podcast& podcast, const Episode& episode, double start) {
  finish_session(false);
  player_.stop();
  now_ = NowPlaying{};
  now_.active = true;
  now_.item.source = PlayItem::Source::Podcast;
  now_.item.id = episode.guid;
  now_.item.title = episode.title;
  now_.item.subtitle = podcast.title;
  now_.item.feed_url = podcast.feed_url;
  now_.item.audio_url = episode.audio_url;
  const EpisodeProgress prog = state_.progress(episode.guid);
  now_.item.duration = episode.duration > 0 ? episode.duration : prog.duration;
  if (start < 0) start = (prog.played || is_finished(prog.position, now_.item.duration)) ? 0 : prog.position;
  // Start a few seconds early so the listener finds their place.
  if (start > 5) start -= 3;
  now_.last_position = start;
  now_.last_save_ms = platform::tick_ms();
  state_.set_last_played(now_.item);
  save_state();
  // A downloaded copy plays without a network.
  const std::string local = downloads_.local_file(episode.guid);
  player_.load({Track{local.empty() ? episode.audio_url : local, 0, now_.item.duration}}, start, {});
  sleep_chapter_ = -1;
  open_now_playing();
}

void App::play_abs(const std::string& item_id, const std::string& episode_id, const std::string& title,
                   const std::string& subtitle, double start) {
  finish_session(false);
  player_.stop();
  now_ = NowPlaying{};
  toast("Starting " + title + "...");
  abs_async([this, item_id, episode_id, title, subtitle, start](AbsClient& c) -> std::function<void()> {
    auto session = std::make_shared<AbsSession>();
    const bool ok = c.start_session(item_id, episode_id, *session);
    const std::string err = c.error();
    const std::string header = c.auth_header();
    return [this, ok, err, session, header, item_id, episode_id, title, subtitle, start] {
      if (!ok) {
        toast(err, true);
        return;
      }
      now_ = NowPlaying{};
      now_.active = true;
      now_.item.source = PlayItem::Source::Abs;
      now_.item.id = item_id;
      now_.item.episode_id = episode_id;
      now_.item.title = session->title.empty() ? title : session->title;
      now_.item.subtitle = session->author.empty() ? subtitle : session->author;
      now_.item.duration = session->duration > 0 ? session->duration : total_duration(session->tracks);
      now_.chapters = session->chapters;
      now_.abs_session = session->id;
      double at = start >= 0 ? start : session->current_time;
      if (is_finished(at, now_.item.duration)) at = 0;
      if (start < 0 && at > 5) at -= 3;
      now_.last_position = at;
      now_.last_save_ms = platform::tick_ms();
      state_.set_last_played(now_.item);
      save_state();
      player_.load(session->tracks, at, {header});
      sleep_chapter_ = -1;
      open_now_playing();
    };
  });
}

void App::resume_last() {
  const auto& last = state_.last_played();
  if (!last) {
    toast("Nothing played yet");
    return;
  }
  if (now_.active && now_.item.id == last->id && now_.item.episode_id == last->episode_id && player_.status().loaded) {
    player_.set_paused(false);
    open_now_playing();
    return;
  }
  if (last->source == PlayItem::Source::Abs) {
    if (!state_.abs().signed_in()) {
      toast("Sign in to Audiobookshelf first", true);
      return;
    }
    play_abs(last->id, last->episode_id, last->title, last->subtitle);
    return;
  }
  Podcast p;
  p.feed_url = last->feed_url;
  p.title = last->subtitle;
  Episode e;
  e.guid = last->id;
  e.title = last->title;
  e.audio_url = last->audio_url;
  e.duration = last->duration;
  play_podcast(p, e);
}

void App::stop_playback() {
  finish_session(false);
  player_.stop();
  now_ = NowPlaying{};
  sleep_minutes_ = 0;
}

void App::open_now_playing() {
  if (!stack_.empty() && dynamic_cast<NowPlayingScreen*>(stack_.back().get())) return;
  push(std::make_unique<NowPlayingScreen>(*this));
}

void App::skip(double seconds) {
  const PlayerStatus st = player_.status();
  if (!st.loaded && !st.ended) return;
  player_.seek(st.position + seconds);
}

void App::cycle_speed() {
  double& speed = state_.settings().speed;
  size_t i = 0;
  while (i < std::size(kSpeeds) && kSpeeds[i] <= speed + 0.01) ++i;
  speed = i < std::size(kSpeeds) ? kSpeeds[i] : kSpeeds[0];
  player_.set_speed(speed);
  save_state();
}

void App::change_volume(int delta) {
  int& v = state_.settings().volume;
  v = std::clamp(v + delta, 0, 130);
  player_.set_volume(v);
  toast("Volume " + std::to_string(v) + "%");
}

void App::cycle_sleep() {
  size_t i = 0;
  while (i < std::size(kSleepSteps) && kSleepSteps[i] != sleep_minutes_) ++i;
  sleep_minutes_ = kSleepSteps[(i + 1) % std::size(kSleepSteps)];
  sleep_deadline_ = sleep_minutes_ > 0 ? platform::tick_ms() + static_cast<uint32_t>(sleep_minutes_) * 60000u : 0;
  sleep_chapter_ = sleep_minutes_ == -1 ? current_chapter() : -1;
  toast(sleep_minutes_ == 0 ? "Sleep timer off" : "Sleep: " + sleep_label());
}

std::string App::sleep_label() const {
  if (sleep_minutes_ == 0) return "";
  if (sleep_minutes_ == -1) return now_.chapters.empty() ? "end of episode" : "end of chapter";
  const uint32_t now = platform::tick_ms();
  const uint32_t left = sleep_deadline_ > now ? (sleep_deadline_ - now) / 1000 : 0;
  return format_clock(left);
}

int App::current_chapter() const {
  if (now_.chapters.empty()) return -1;
  const double pos = player_.status().position;
  int idx = 0;
  for (size_t i = 0; i < now_.chapters.size(); ++i) {
    if (now_.chapters[i].start <= pos + 0.5) idx = static_cast<int>(i);
  }
  return idx;
}

void App::save_progress(bool force) {
  if (!now_.active) return;
  const PlayerStatus st = player_.status();
  const uint32_t now = platform::tick_ms();
  if (!force && now - now_.last_save_ms < 15000) return;
  now_.last_save_ms = now;
  const double pos = st.ended ? now_.item.duration : st.position;
  if (st.duration > 0) now_.item.duration = st.duration;
  if (now_.item.source == PlayItem::Source::Podcast) {
    state_.set_progress(now_.item.id, pos, now_.item.duration);
    save_state();
  } else if (!now_.abs_session.empty()) {
    const std::string id = now_.abs_session;
    const double listened = now_.listened;
    const double dur = now_.item.duration;
    now_.listened = 0;
    abs_async([id, pos, listened, dur](AbsClient& c) -> std::function<void()> {
      c.sync_session(id, pos, listened, dur);
      return nullptr;
    });
  }
}

void App::tick_playback() {
  player_.poll();
  if (!now_.active) return;
  const PlayerStatus st = player_.status();
  // Count listening time for Audiobookshelf's statistics.
  if (st.loaded && !st.paused) {
    const double delta = st.position - now_.last_position;
    if (delta > 0 && delta < 5) now_.listened += delta / std::max(0.1, st.speed);
  }
  now_.last_position = st.position;

  if (!st.error.empty()) {
    toast(st.error, true);
    finish_session(false);
    now_.active = false;
    player_.stop();
    return;
  }
  if (st.ended) {
    if (now_.item.source == PlayItem::Source::Podcast) {
      state_.set_played(now_.item.id, true);
      if (state_.settings().delete_finished && !downloads_.local_file(now_.item.id).empty()) {
        downloads_.remove(now_.item.id);
      }
    }
    finish_session(false);
    now_.active = false;
    player_.stop();
    sleep_minutes_ = 0;
    save_state();
    toast("Finished: " + now_.item.title);
    return;
  }
  if (st.paused != now_.was_paused) {
    now_.was_paused = st.paused;
    if (st.paused) save_progress(true);
  }
  if (st.loaded && !st.paused) save_progress(false);

  // Sleep timer.
  if (sleep_minutes_ > 0 && platform::tick_ms() >= sleep_deadline_) {
    player_.set_paused(true);
    sleep_minutes_ = 0;
    toast("Sleep timer: paused");
  } else if (sleep_minutes_ == -1 && sleep_chapter_ >= 0 && current_chapter() != sleep_chapter_) {
    player_.set_paused(true);
    sleep_minutes_ = 0;
    toast("Sleep timer: paused at the end of the chapter");
  }
}

void App::handle_key(ui::KeyEvent e) {
  if (stack_.empty()) return;
  Screen* top = stack_.back().get();
  // Media keys work everywhere.
  switch (e.key) {
    case ui::Key::SwitchLanguage:
      cz::arabic::toggle();
      TextField::refresh_all();
      toast(cz::arabic::active() ? "Arabic keyboard  \xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A" : "English keyboard");
      return;
    case ui::Key::PlayPause:
      if (now_.active) {
        player_.toggle_pause();
      } else {
        resume_last();
      }
      return;
    case ui::Key::Prev:
      skip(-state_.settings().skip_back);
      return;
    case ui::Key::Next:
      skip(state_.settings().skip_forward);
      return;
    case ui::Key::VolumeDown:
      change_volume(-5);
      return;
    case ui::Key::VolumeUp:
      change_volume(5);
      return;
    default:
      break;
  }
  if (!top->takes_text()) {
    e = ui::translate_navigation_key(e);
    // Space opens the player from anywhere.
    if (e.key == ui::Key::Char && e.ch == ' ' && now_.active && !dynamic_cast<NowPlayingScreen*>(top) &&
        !top->overlay()) {
      open_now_playing();
      return;
    }
    // Left/Right switch tabs on the tab roots.
    if (top->tab() >= 0 && (e.key == ui::Key::Left || e.key == ui::Key::Right)) {
      const int step = e.key == ui::Key::Right ? 1 : kTabCount - 1;
      open_tab((top->tab() + step) % kTabCount);
      return;
    }
  }
  if (top->key(e)) return;
  if (e.key == ui::Key::Esc || (e.key == ui::Key::Backspace && !top->takes_text())) {
    // Esc on another tab goes back to Listen; on Listen it quits.
    if (top->tab() > kTabListen) {
      open_tab(kTabListen);
    } else {
      pop();
    }
  }
}

int App::run() {
  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);
  lv_obj_t* scr = lv_screen_active();
  lv_obj_set_style_bg_color(scr, rgb(color::kBg), 0);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  push(std::make_unique<HomeScreen>(*this));

  // Scripted runs for screenshots: PODSHELF_SCRIPT="keys:...;wait:500;shot:path.ppm;..."
  ScriptRunner script(std::getenv("PODSHELF_SCRIPT") ? std::getenv("PODSHELF_SCRIPT") : "");

  std::vector<ui::KeyEvent> keys;
  while (!quit_ && !g_signal_quit) {
    keys.clear();
    if (!platform_.poll(keys)) break;
    script.step(keys, platform_, [this] { quit(); });
    for (const auto& k : keys) {
      handle_key(k);
      if (quit_) break;
    }
    drain_ui_queue();
    tick_playback();
    tick_downloads();
    if (!stack_.empty()) stack_.back()->tick();
    if (toast_ && toast_until_ && platform::tick_ms() > toast_until_) {
      lv_obj_add_flag(toast_, LV_OBJ_FLAG_HIDDEN);
      toast_until_ = 0;
    }
    lv_timer_handler();
    usleep(5000);
  }
  finish_session(true);
  player_.stop();
  downloads_.stop();
  save_state();
  while (!stack_.empty()) stack_.pop_back();
  return 0;
}

// --- downloads ---

namespace {

// Asks for `need` more bytes; false (with a toast) when the disk is too full.
bool has_room(App& app, uint64_t need) {
  const uint64_t free = app.downloads().free_bytes();
  if (free >= need + Downloads::kReserveBytes) return true;
  app.toast("Not enough space: needs about " + format_bytes(need) + ", " + format_bytes(free) + " free", true);
  return false;
}

}  // namespace

void App::download_episode(const Podcast& podcast, const Episode& episode) {
  if (auto d = downloads_.get(episode.guid)) {
    if (d->status == Download::Status::Failed) {
      downloads_.retry(episode.guid);
      toast("Trying again: " + episode.title);
    } else {
      toast(d->done() ? "Already downloaded" : "Already downloading");
    }
    return;
  }
  if (!has_room(*this, estimate_size(episode))) return;
  downloads_.enqueue(podcast, episode);
  toast("Downloading " + episode.title);
}

void App::download_episodes(const Podcast& podcast, const std::vector<Episode>& episodes, const std::string& what) {
  std::vector<const Episode*> todo;
  uint64_t need = 0;
  for (const auto& e : episodes) {
    if (downloads_.get(e.guid)) continue;
    todo.push_back(&e);
    need += estimate_size(e);
  }
  if (todo.empty()) {
    toast("Nothing new to download");
    return;
  }
  if (!has_room(*this, need)) return;
  for (const Episode* e : todo) downloads_.enqueue(podcast, *e);
  toast("Downloading " + std::to_string(todo.size()) + " " + what + " (about " + format_bytes(need) + ")");
}

void App::set_auto_download(const Podcast& podcast, const std::vector<Episode>& episodes, bool on) {
  if (!on) {
    state_.set_auto_download(podcast.feed_url, false, 0);
    save_state();
    toast("Auto-download off for " + podcast.title);
    return;
  }
  if (!state_.is_subscribed(podcast.feed_url)) state_.subscribe(podcast);
  std::time_t newest = 0;
  for (const auto& e : episodes) newest = std::max(newest, e.published);
  state_.set_auto_download(podcast.feed_url, true, newest);
  save_state();
  // Start with the newest few that are not played yet.
  std::vector<Episode> first;
  for (const auto& e : episodes) {
    if (static_cast<int>(first.size()) >= state_.settings().auto_keep) break;
    if (!state_.progress(e.guid).played) first.push_back(e);
  }
  toast("Auto-download on: new episodes download by themselves");
  if (!first.empty()) download_episodes(podcast, first, first.size() == 1 ? "new episode" : "newest episodes");
}

void App::apply_auto_download(const Podcast& podcast, const Feed& feed) {
  const Podcast* sub = state_.subscription(podcast.feed_url);
  if (!sub || !sub->auto_download) return;
  const std::time_t seen = sub->auto_seen;
  std::time_t newest = seen;
  std::vector<Episode> fresh;
  for (const auto& e : feed.episodes) {  // newest first
    newest = std::max(newest, e.published);
    if (e.published <= seen) continue;
    if (static_cast<int>(fresh.size()) < state_.settings().auto_keep && !state_.progress(e.guid).played) {
      fresh.push_back(e);
    }
  }
  if (newest != seen) state_.set_auto_download(podcast.feed_url, true, newest);
  uint64_t need = 0;
  for (const auto& e : fresh) need += estimate_size(e);
  if (fresh.empty() || downloads_.free_bytes() < need + Downloads::kReserveBytes) return;
  for (const auto& e : fresh) downloads_.enqueue(*sub, e);
}

void App::refresh_feeds(bool manual) {
  if (refreshing_.exchange(true)) {
    if (manual) toast("Already checking for new episodes");
    return;
  }
  if (refresher_.joinable()) refresher_.join();
  next_refresh_ms_ = platform::tick_ms() + 60u * 60u * 1000u;
  const std::vector<Podcast> subs = state_.subscriptions();
  if (subs.empty()) {
    refreshing_ = false;
    if (manual) toast("Subscribe to a show first");
    return;
  }
  if (manual) toast("Checking " + std::to_string(subs.size()) + (subs.size() == 1 ? " show..." : " shows..."));
  const State* state = &state_;
  refresher_ = std::thread([this, subs, state, manual] {
    int failed = 0;
    for (const Podcast& p : subs) {
      {
        std::lock_guard<std::mutex> lock(mu_);
        if (stopping_) return;
      }
      const HttpResponse r = http_.get(p.feed_url);
      Feed feed;
      std::string error;
      if (!r.ok() || !parse_feed(r.body, p.feed_url, feed, error)) {
        ++failed;
        continue;
      }
      state->write_feed_cache(p.feed_url, r.body);
      auto shared = std::make_shared<Feed>(std::move(feed));
      post_ui([this, p, shared] {
        Podcast updated = p;
        if (!shared->podcast.title.empty()) updated.title = shared->podcast.title;
        if (!shared->podcast.author.empty()) updated.author = shared->podcast.author;
        state_.update_subscription(updated);
        apply_auto_download(updated, *shared);
      });
    }
    const int total = static_cast<int>(subs.size());
    post_ui([this, failed, total, manual] {
      refreshing_ = false;
      ++feeds_generation_;
      save_state();
      if (failed < total) downloads_.retry_failed();  // the network works again
      if (manual) {
        toast(failed == 0 ? "All shows are up to date"
                          : "Could not reach " + std::to_string(failed) + " of " + std::to_string(total) + " shows",
              failed > 0);
      }
    });
  });
}

void App::tick_downloads() {
  // Check the feeds a few seconds after start, then every hour.
  const uint32_t now = platform::tick_ms();
  if (next_refresh_ms_ == 0) next_refresh_ms_ = now + 4000;
  if (now >= next_refresh_ms_ && !refreshing_) refresh_feeds(false);
  // Say so when the queue is done.
  const int pending = downloads_.pending();
  if (last_pending_ > 0 && pending == 0) {
    int failed = 0;
    for (const auto& d : downloads_.list()) {
      if (d.status == Download::Status::Failed) ++failed;
    }
    if (failed > 0) {
      toast(std::to_string(failed) + (failed == 1 ? " download failed" : " downloads failed") + ": see Downloads", true);
    } else {
      toast("Downloads finished");
    }
  }
  last_pending_ = pending;
}

}  // namespace podshelf::app
