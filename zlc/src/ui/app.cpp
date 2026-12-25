#include "ui/app.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <nlohmann/json.hpp>
#include <random>

#include "core/arabic_keys.h"
#include "core/crash.h"
#include "core/log.h"
#include "platform/platform.h"
#include "ui/equalizer.h"
#include "ui/script.h"

namespace zlc::ui {

using media::Item;
using media::Kind;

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
void App::error(const std::string& text) { toast->show(text, Toast::Kind::Error, 3500); }
void App::info(const std::string& text) { toast->show(text, Toast::Kind::Info, 1500); }

std::string App::home() const {
  if (const char* m = std::getenv("ZLC_MEDIA"); m && *m) return m;  // for tests and screenshots
  const char* h = std::getenv("HOME");
  return h && *h ? h : "/";
}

bool App::is_sd(const std::string& path) const {
  for (const auto& d : drives->drives()) {
    if (!d.mount.empty() && path.rfind(d.mount + "/", 0) == 0) return false;
  }
  return true;
}

void App::rescan() {
  std::vector<std::string> roots = {home()};
  for (const auto& d : drives->drives()) {
    if (!d.mount.empty()) roots.push_back(d.mount);
  }
  scanning = true;
  static const auto always = std::make_shared<bool>(true);
  scanner->run(
      always, [this, roots] { return std::make_shared<media::Library>(media::scan(roots, stop_scan)); },
      [this](std::shared_ptr<media::Library> lib) {
        log::info("found %zu videos, %zu songs, %zu playlists", lib->videos.size(), lib->songs.size(), lib->playlists.size());
        found = std::move(lib);
        scanning = false;
        ++found_generation;
      });
}

void App::play(media::ItemList list, int index, double start_s) {
  playback->play(std::move(list), index, start_s);
  if (playback->active()) nav->push(make_player_screen(*this));
}

void App::open(const Item& item) {
  if (item.kind == Kind::Folder) {
    ListSpec s;
    s.title = item.title;
    s.folder = s.root = item.url;
    nav->push(make_list_screen(*this, std::move(s)));
  } else if (item.kind == Kind::Playlist) {
    nav->push(make_list_screen(*this, playlist_spec(*this, item)));
  } else if (item.local() && access(item.url.c_str(), R_OK) != 0) {
    error("Not there now. If it is on a USB drive, plug the drive in.");
  } else {
    play(std::make_shared<std::vector<Item>>(1, item), 0);
  }
}

bool App::monitor_connected() const {
  const char* forced = std::getenv("ZLC_OUTPUT");
  if (forced && std::string(forced) == "hdmi") return true;
  player::HdmiConnector c;
  return player::find_connected_hdmi(c);
}

player::VideoOut App::video_out(bool any) const {
  player::VideoOut out;
  const char* forced = std::getenv("ZLC_OUTPUT");
  const std::string f = forced ? forced : "";
  if (f == "lcd") return out;
  player::HdmiConnector c;
  const bool found = player::find_connected_hdmi(c);
  const bool want = any || f == "hdmi" || config.output == store::Output::Hdmi || (config.output == store::Output::Auto && found);
  if (!want) return out;
  if (!found && f != "hdmi") return out;  // asked for HDMI but no monitor: the caller says so
  out.hdmi = true;
  // The Pi desktop on the monitor owns the screen: play in a window there. ZLC_HDMI_MODE=drm skips it.
  const char* mode = std::getenv("ZLC_HDMI_MODE");
  if (!(mode && std::string(mode) == "drm")) player::find_desktop_session(out.desktop);
  out.drm_device = found ? c.device : "/dev/dri/card0";
  out.drm_connector = found ? c.connector : "HDMI-A-1";
  out.monitor_sound = config.hdmi_sound_on_monitor;
  return out;
}

const char* icon_of(Kind kind) {
  switch (kind) {
    case Kind::Video: return LV_SYMBOL_VIDEO;
    case Kind::Audio: return LV_SYMBOL_AUDIO;
    case Kind::Stream: return LV_SYMBOL_WIFI;
    case Kind::Playlist: return LV_SYMBOL_LIST;
    case Kind::Folder: return LV_SYMBOL_DIRECTORY;
    default: return LV_SYMBOL_FILE;
  }
}

ImageRef image_of(const Item& item) {
  ImageRef r;
  if (item.local() && (item.kind == Kind::Video || item.kind == Kind::Audio)) {
    r.url = item.url;
  } else if (item.logo.rfind("http", 0) == 0) {
    r.url = item.logo;
    r.contain = true;
    r.bg = color::kCard;
  } else if (item.kind == Kind::Folder && !item.logo.empty() && item.logo[0] == '/') {
    r.url = item.logo;  // an album shows the cover of its first song
  }
  return r;
}

ListView::Row row_of(App& app, const Item& item) {
  ListView::Row r;
  r.text = item.title;
  r.icon = icon_of(item.kind);
  r.image = image_of(item);
  r.marked = app.playback->active() && app.playback->current().url == item.url;
  std::vector<std::string> facts;
  const auto add = [&facts](const std::string& s) {
    if (!s.empty()) facts.push_back(s);
  };
  double length = item.duration_s;
  if (item.kind == Kind::Folder) {
    if (!item.logo.empty()) {  // an album
      add(std::to_string(item.size) + (item.size == 1 ? " song" : " songs"));
      if (const auto* f = app.images->facts(item.logo); f && !f->artist.empty()) add(f->artist);
      else add(item.group);
    } else {
      add("Folder");
    }
  } else if (item.local()) {
    if (const auto* f = app.images->facts(item.url)) {
      if (f->duration_s > 0) length = f->duration_s;
      if (item.kind == Kind::Audio) {
        add(f->artist);
        add(f->album);
      } else if (f->height > 0) {
        add(std::to_string(std::min(f->width, f->height)) + "p");  // the whole size is in the media information
      }
    }
    if (facts.empty() || item.kind != Kind::Audio) {
      std::string e = media::extension(item.url);
      for (char& c : e) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      add(e);
      if (item.size) add(media::size_text(item.size));
    }
  } else {
    add(item.group.empty() ? (item.kind == Kind::Playlist ? "Playlist" : "Stream") : item.group);
  }
  for (size_t i = 0; i < facts.size(); ++i) r.sub += (i ? " \xC2\xB7 " : "") + facts[i];
  if (length > 0) r.right = media::time_text(length);
  if (item.kind != Kind::Folder && item.kind != Kind::Audio) {
    if (const auto* s = app.library->find(item.url); s && s->duration_s > 0) r.progress = s->finished() ? 100 : s->percent();
  }
  return r;
}

// ---------- Playback ----------

Playback::Playback(App& app, std::unique_ptr<player::Player> engine) : app_(app), engine_(std::move(engine)) {}

Playback::~Playback() { stop(); }

void Playback::say(const std::string& text) { app_.toast->show(text, Toast::Kind::Info, 1300); }

const Item& Playback::current() const {
  static const Item kNone;
  if (!list_ || place_ < 0 || place_ >= count()) return kNone;
  return at(place_);
}

void Playback::make_order(int first) {
  const int n = static_cast<int>(list_->size());
  order_.clear();
  for (int i = 0; i < n; ++i) {
    if ((*list_)[static_cast<size_t>(i)].playable()) order_.push_back(i);
  }
  if (app_.config.shuffle) {
    static std::mt19937 rng{std::random_device{}()};
    std::shuffle(order_.begin(), order_.end(), rng);
  }
  const auto it = std::find(order_.begin(), order_.end(), first);
  place_ = it == order_.end() ? 0 : static_cast<int>(it - order_.begin());
  if (app_.config.shuffle && !order_.empty()) {
    std::swap(order_.front(), order_[static_cast<size_t>(place_)]);
    place_ = 0;
  }
}

void Playback::play(media::ItemList list, int index, double start_s) {
  if (!list || index < 0 || index >= static_cast<int>(list->size())) return;
  stop();
  list_ = std::move(list);
  make_order(index);
  if (order_.empty()) return;
  failures_ = 0;
  monitor_retries_ = 0;
  processor_ = decoder_again_ = false;
  start_current(start_s);
}

void Playback::enqueue(const Item& item) {
  if (!item.playable()) return;
  if (!active_) {
    app_.play(std::make_shared<std::vector<Item>>(1, item), 0);
    return;
  }
  auto all = std::make_shared<std::vector<Item>>(*list_);
  all->push_back(item);
  list_ = std::move(all);
  order_.push_back(static_cast<int>(list_->size()) - 1);
  say("Added to the queue: " + item.title);
}

void Playback::remove(int place) {
  if (place < 0 || place >= count() || place == place_) return;
  order_.erase(order_.begin() + place);
  if (place < place_) --place_;
}

// A channel: its stream has no end, wants a small buffer, and is tuned in again when it drops.
bool Playback::guess_live(const Item& item) const {
  if (item.local()) return false;
  if (item.kind == Kind::Stream) return item.duration_s <= 0;
  return false;
}

std::vector<std::pair<std::string, std::string>> Playback::properties() const {
  const store::Config& c = app_.config;
  const bool lcd = !out_.hdmi;
  char sub_scale[16], speed[16], sd[16], ad[16], zoom[16];
  // The small screen needs bigger letters than a television.
  std::snprintf(sub_scale, sizeof(sub_scale), "%.2f", c.sub_size / 100.0 * (lcd ? 1.7 : 1.0));
  std::snprintf(speed, sizeof(speed), "%.2f", speed_);
  std::snprintf(sd, sizeof(sd), "%.3f", sub_delay_);
  std::snprintf(ad, sizeof(ad), "%.3f", audio_delay_);
  std::snprintf(zoom, sizeof(zoom), "%.3f", zoom_);
  std::vector<std::pair<std::string, std::string>> p = {
      {"speed", speed}, {"mute", muted_ ? "yes" : "no"}, {"af", audio_filters(c)}, {"sub-scale", sub_scale},
      {"sub-auto", "fuzzy"}, {"sub-font", "DejaVu Sans Condensed"}, {"sub-delay", sd}, {"audio-delay", ad},
      {"video-aspect-override", aspect_ ? aspects()[static_cast<size_t>(aspect_)] : "no"}, {"video-zoom", zoom},
      {"deinterlace", deinterlace_ ? "yes" : "no"}, {"sub-visibility", c.subs_on ? "yes" : "no"},
      {"osd-level", "0"}, {"sub-fonts-dir", assets_dir() + "/fonts"}};
  if (!c.sub_lang.empty()) p.emplace_back("slang", c.sub_lang);
  if (!c.audio_lang.empty()) p.emplace_back("alang", c.audio_lang);
  if (audio_ > 0) p.emplace_back("aid", std::to_string(audio_));
  if (subtitle_ >= 0) p.emplace_back("sid", subtitle_ ? std::to_string(subtitle_) : "no");
  return p;
}

void Playback::start_current(double start_s) {
  active_ = true;
  state_ = player::State{};
  was_loaded_ = false;
  opened_at_ = now_;
  live_ = false;
  tracks_.clear();
  tag_title_.clear();
  tag_artist_.clear();
  tag_album_.clear();
  record_.clear();
  const Item item = current();
  bool resumed = false;
  if (!keep_choices_) {
    audio_ = 0;
    subtitle_ = -1;
    extra_subs_.clear();
    sub_delay_ = audio_delay_ = zoom_ = 0;
    aspect_ = crop_ = 0;
    deinterlace_ = false;
    if (const store::Seen* s = app_.library->find(item.url)) {
      audio_ = s->audio;
      subtitle_ = s->subtitle;
      if (start_s == kResume && app_.config.resume && item.kind != Kind::Audio && !s->finished() && s->position_s > 30) {
        start_s = s->position_s - 3;
        resumed = true;
      }
    }
  }
  keep_choices_ = false;
  start_s = std::max(0.0, start_s);
  heavy_told_ = dead_ = false;
  out_ = app_.video_out();
  if (!out_.hdmi && app_.config.output == store::Output::Hdmi && !app_.monitor_connected()) {
    app_.toast->show("No monitor on the HDMI port. Playing here.", Toast::Kind::Warning, 3000);
  }
  player::Tuning tune;
  tune.live = guess_live(item);
  tune.local = item.local();
  tune.processor = processor_ || app_.config.processor_only;
  tune.buffer = app_.config.buffer;
  tune.user_agent = item.user_agent;
  if (crop_) tune.crop = crops()[static_cast<size_t>(crop_)];
  std::vector<std::string> headers;
  if (!item.referrer.empty()) headers.push_back("Referer: " + item.referrer);
  // A song has no picture of its own on the small screen (the page shows its cover); on the monitor its cover is shown.
  tune.properties = properties();
  const bool video = item.kind != Kind::Audio || out_.hdmi;
  log::info("playing %s", item.local() ? media::base_name(item.url).c_str() : item.url.c_str());
  if (!engine_->start(item.url, start_s, video, app_.config.volume, headers, out_, tune)) {
    const std::string why = engine_->poll(now_).error;
    app_.error(why.empty() ? "Cannot play this" : why);
    active_ = false;
    return;
  }
  if (resumed) app_.toast->show("Goes on at " + media::time_text(start_s) + "  \xC2\xB7  Backspace: from the start", Toast::Kind::Info, 3500);
  last_save_ = now_;
  store::Seen seen;
  if (const store::Seen* s = app_.library->find(item.url)) seen = *s;
  seen.item = item;
  seen.position_s = start_s;
  app_.library->record(seen);
}

void Playback::restart_at(double at) {
  save_progress();
  engine_->stop();
  keep_choices_ = true;
  start_current(guess_live(current()) ? 0 : at);
}

void Playback::save_progress(bool finished) {
  if (!active_ || !state_.loaded) return;
  store::Seen s;
  s.item = current();
  s.duration_s = state_.duration_s;
  s.position_s = finished ? state_.duration_s : state_.position_s;
  s.audio = audio_;
  s.subtitle = subtitle_;
  if (!tag_title_.empty() && s.item.kind == Kind::Audio) s.item.title = tag_title_;
  app_.library->record(s);
}

void Playback::stop(bool closed) {
  if (!active_) return;
  save_progress();
  engine_->stop();
  if (closed) engine_->closed(1);
  active_ = false;
}

void Playback::next(bool by_itself) {
  if (!active_) return;
  const store::Repeat r = app_.config.repeat;
  if (by_itself && r == store::Repeat::One) {
    engine_->stop();
    start_current(0);
    return;
  }
  if (place_ + 1 >= count()) {
    if (r != store::Repeat::All) {
      if (by_itself) stop();
      else say("This is the last one");
      return;
    }
    jump_to(0);
    return;
  }
  jump_to(place_ + 1);
}

void Playback::prev() {
  if (!active_) return;
  if ((state_.position_s > 5 && !live()) || (place_ == 0 && app_.config.repeat != store::Repeat::All)) {
    seek_to(0);
    return;
  }
  jump_to(place_ == 0 ? count() - 1 : place_ - 1);
}

void Playback::jump_to(int place) {
  if (place < 0 || place >= count()) return;
  if (active_) save_progress(state_.ended);
  engine_->stop();
  place_ = place;
  retries_ = 0;
  monitor_retries_ = 0;
  processor_ = decoder_again_ = false;
  // Within a list, the next film starts where it was left, too.
  start_current(kResume);
}

void Playback::toggle_pause() {
  if (!active_) return;
  engine_->set_paused(!state_.paused);
  state_.paused = !state_.paused;
}

void Playback::seek(double seconds) {
  if (!active_) return;
  if (live()) {
    say("This stream cannot be wound");
    return;
  }
  char amount[32];
  std::snprintf(amount, sizeof(amount), "%.1f", seconds);
  engine_->command({"seek", amount, "relative"});
}

void Playback::seek_to(double seconds) {
  if (!active_ || live()) return;
  char at[32];
  std::snprintf(at, sizeof(at), "%.2f", std::max(0.0, seconds));
  engine_->command({"seek", at, "absolute+exact"});
}

void Playback::change_volume(int delta) {
  int& v = app_.config.volume;
  v = std::clamp(v + delta, 0, 200);
  engine_->set_volume(v);
  if (muted_ && delta > 0) toggle_mute();
  say("Volume " + std::to_string(v) + "%");
}

void Playback::toggle_mute() {
  muted_ = !muted_;
  engine_->set("mute", muted_ ? "yes" : "no");
  say(muted_ ? "Muted" : "Sound on");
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
  restart_at(state_.position_s);
}

void Playback::set_speed(double speed) {
  speed_ = std::clamp(std::round(speed * 100) / 100, 0.25, 4.0);
  char v[16];
  std::snprintf(v, sizeof(v), "%.2f", speed_);
  engine_->set("speed", v);
  say(std::string("Speed ") + v + "x");
}

void Playback::step_speed(int direction, bool fine) {
  if (fine) return set_speed(speed_ + 0.1 * direction);
  static const double kSteps[] = {0.25, 0.33, 0.5, 0.67, 0.75, 1, 1.25, 1.5, 2, 3, 4};
  double to = speed_;
  if (direction > 0) {
    for (double s : kSteps) if (s > speed_ + 0.01) { to = s; break; }
  } else {
    for (double s : kSteps) if (s < speed_ - 0.01) to = s;
  }
  set_speed(to);
}

void Playback::frame_step() {
  if (!state_.has_video) return;
  engine_->command({"frame-step"});
  state_.paused = true;
}

void Playback::set_repeat(store::Repeat r) {
  app_.config.repeat = r;
  app_.save();
  say(r == store::Repeat::Off ? "Repeat off" : r == store::Repeat::All ? "Repeat all" : "Repeat this one");
}

void Playback::cycle_repeat() { set_repeat(static_cast<store::Repeat>((static_cast<int>(app_.config.repeat) + 1) % 3)); }

void Playback::toggle_shuffle() {
  app_.config.shuffle = !app_.config.shuffle;
  app_.save();
  if (active_ && list_) make_order(order_[static_cast<size_t>(place_)]);
  say(app_.config.shuffle ? "Random order" : "In order");
}

void Playback::chapter(int delta) {
  const int n = std::atoi(engine_->get("chapters").c_str());
  if (n < 1) {
    say("No chapters in this file");
    return;
  }
  const int at = std::clamp(std::atoi(engine_->get("chapter").c_str()) + delta, 0, n - 1);
  engine_->set("chapter", std::to_string(at));
  const std::string name = engine_->get("chapter-list/" + std::to_string(at) + "/title");
  say("Chapter " + std::to_string(at + 1) + " of " + std::to_string(n) + (name.empty() ? "" : ": " + name));
}

void Playback::loop_ab() {
  if (!active_ || live()) return;
  const bool a = engine_->get("ab-loop-a") != "no", b = engine_->get("ab-loop-b") != "no";
  engine_->command({"ab-loop"});
  say(!a ? "A-B loop: start at " + media::time_text(state_.position_s) : !b ? "A-B loop: repeats up to " + media::time_text(state_.position_s) : "A-B loop off");
}

namespace {
std::string stamp_name(const char* folder, const std::string& ending) {
  const char* h = std::getenv("HOME");
  const std::string dir = std::string(h && *h ? h : "/tmp") + "/" + folder;
  mkdir(dir.c_str(), 0755);
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
  localtime_r(&t, &tm);
  char name[64];
  std::strftime(name, sizeof(name), "/zlc-%Y-%m-%d-%H%M%S", &tm);
  return dir + name + ending;
}
}  // namespace

void Playback::snapshot() {
  if (!state_.has_video) return say("No picture to save");
  const std::string to = stamp_name("Pictures", ".png");
  engine_->command({"screenshot-to-file", to, "subtitles"});
  say("Saved in Pictures: " + media::base_name(to));
}

void Playback::toggle_record() {
  if (!active_) return;
  if (recording()) {
    engine_->set("stream-record", "");
    say("Recording saved: " + media::base_name(record_));
    record_.clear();
    return;
  }
  if (current().local()) return say("Only streams can be recorded");
  record_ = stamp_name("Videos", state_.has_video ? ".mkv" : ".mka");
  if (!engine_->set("stream-record", record_)) {
    record_.clear();
    return say("This cannot be recorded");
  }
  say("Recording to Videos: " + media::base_name(record_));
}

void Playback::select_track(const std::string& type, int id) {
  const char* name = type == "audio" ? "aid" : type == "sub" ? "sid" : "vid";
  engine_->set(name, id ? std::to_string(id) : "no");
  if (type == "audio") audio_ = id;
  if (type == "sub") {
    subtitle_ = id;
    if (id) {
      app_.config.subs_on = true;
      engine_->set("sub-visibility", "yes");
    }
  }
  std::string label = "off";
  for (Track& t : tracks_) {
    if (t.type != type) continue;
    t.selected = t.id == id;
    if (t.selected) label = t.label;
  }
  say((type == "audio" ? "Audio: " : type == "sub" ? "Subtitles: " : "Video: ") + label);
}

void Playback::cycle_track(const std::string& type, int direction) {
  std::vector<int> ids;
  if (type == "sub") ids.push_back(0);
  int at = 0;
  for (const Track& t : tracks_) {
    if (t.type != type) continue;
    if (t.selected) at = static_cast<int>(ids.size());
    ids.push_back(t.id);
  }
  const int n = static_cast<int>(ids.size());
  if (n < 2) return say(type == "sub" ? "No subtitles. Tab: add a file" : n ? "Only one audio track" : "No sound in this file");
  select_track(type, ids[static_cast<size_t>((at + direction + n) % n)]);
}

void Playback::toggle_subtitles() {
  bool& on = app_.config.subs_on;
  on = !on;
  app_.save();
  engine_->set("sub-visibility", on ? "yes" : "no");
  say(on ? "Subtitles on" : "Subtitles off");
}

void Playback::add_subtitle(const std::string& path) {
  extra_subs_.push_back(path);
  app_.config.subs_on = true;
  engine_->set("sub-visibility", "yes");
  engine_->command({"sub-add", path, "select"});
  last_look_ = now_ - 1500;  // read the tracks soon
  say("Subtitles: " + media::base_name(path));
}

void Playback::lift_subtitles(bool on) {
  if (engine_ && !out_.hdmi) engine_->set("sub-pos", on ? "82" : "100");
}

void Playback::change_sub_delay(double by) {
  sub_delay_ += by;
  engine_->set("sub-delay", std::to_string(sub_delay_));
  say("Subtitle delay " + std::to_string(static_cast<int>(std::lround(sub_delay_ * 1000))) + " ms");
}

void Playback::change_audio_delay(double by) {
  audio_delay_ += by;
  engine_->set("audio-delay", std::to_string(audio_delay_));
  say("Audio delay " + std::to_string(static_cast<int>(std::lround(audio_delay_ * 1000))) + " ms");
}

void Playback::change_sub_size(int by) {
  int& s = app_.config.sub_size;
  s = std::clamp(s + by, 50, 250);
  engine_->set("sub-scale", std::to_string(s / 100.0 * (out_.hdmi ? 1.0 : 1.7)));
  say("Subtitle size " + std::to_string(s) + "%");
}

const std::vector<const char*>& Playback::aspects() {
  static const std::vector<const char*> v = {"Default", "16:9", "4:3", "1:1", "16:10", "2.21:1", "2.35:1", "2.39:1", "5:4"};
  return v;
}

const std::vector<const char*>& Playback::crops() {
  static const std::vector<const char*> v = {"Default", "16/10", "16/9", "4/3", "1.85", "2.21", "2.35", "2.39", "5/3", "5/4", "1/1"};
  return v;
}

void Playback::set_aspect(int i) {
  const int n = static_cast<int>(aspects().size());
  aspect_ = (i % n + n) % n;
  engine_->set("video-aspect-override", aspect_ ? aspects()[static_cast<size_t>(aspect_)] : "no");
  say(std::string("Aspect ratio: ") + aspects()[static_cast<size_t>(aspect_)]);
}

void Playback::set_crop(int i) {
  const int n = static_cast<int>(crops().size());
  crop_ = (i % n + n) % n;
  std::string name = crops()[static_cast<size_t>(crop_)];
  engine_->set("crop", crop_ ? name : "");
  std::replace(name.begin(), name.end(), '/', ':');
  say("Crop: " + name);
}

void Playback::set_zoom(double z) {
  zoom_ = std::clamp(z, -1.0, 2.0);
  if (std::fabs(zoom_) < 0.01) zoom_ = 0;
  engine_->set("video-zoom", std::to_string(zoom_));
  say("Zoom " + std::to_string(static_cast<int>(std::lround(std::pow(2, zoom_) * 100))) + "%");
}

void Playback::toggle_deinterlace() {
  deinterlace_ = !deinterlace_;
  // The pictures of the hardware decoder go straight to the monitor. Only the processor can deinterlace.
  if (out_.hdmi) restart_at(state_.position_s);
  else engine_->set("deinterlace", deinterlace_ ? "yes" : "no");
  say(deinterlace_ ? "Deinterlace on" : "Deinterlace off");
}

void Playback::apply_audio_filters() {
  if (active_) engine_->set("af", audio_filters(app_.config));
}

void Playback::set_sleep(int minutes) {
  sleep_at_end_ = minutes < 0;
  sleep_at_ = minutes > 0 ? std::max<uint32_t>(1, now_ + static_cast<uint32_t>(minutes) * 60000u) : 0;
  say(minutes < 0 ? "Stops at the end of this one" : minutes ? "Stops in " + std::to_string(minutes) + " minutes" : "Sleep timer off");
}

int Playback::sleep_minutes_left() const {
  if (sleep_at_end_) return -1;
  if (!sleep_at_) return 0;
  return static_cast<int>(static_cast<int32_t>(sleep_at_ - now_) / 60000) + 1;
}

std::string Playback::title() const {
  if (!tag_title_.empty() && (current().kind == Kind::Audio)) return tag_title_;
  return current().title;
}

std::string Playback::subtitle() const {
  std::string s = tag_artist_;
  if (!tag_album_.empty()) s += (s.empty() ? "" : " \xC2\xB7 ") + tag_album_;
  if (s.empty() && !current().local() && tag_title_ != current().title) s = tag_title_;  // what the radio plays now
  return s.empty() ? current().group : s;
}

void Playback::read_tracks() {
  const auto j = nlohmann::json::parse(engine_->get("track-list"), nullptr, false);
  if (!j.is_array()) return;
  tracks_.clear();
  try {
    for (const auto& t : j) {
      Track k;
      k.id = t.value("id", 0);
      k.type = t.value("type", "");
      k.selected = t.value("selected", false);
      k.external = t.value("external", false);
      const std::string lang = t.value("lang", ""), title = t.value("title", "");
      static const std::pair<const char*, const char*> kNames[] = {
          {"en", "English"}, {"eng", "English"}, {"ar", "Arabic"}, {"ara", "Arabic"}, {"de", "German"}, {"ger", "German"}, {"deu", "German"},
          {"fr", "French"}, {"fre", "French"}, {"fra", "French"}, {"es", "Spanish"}, {"spa", "Spanish"}, {"no", "Norwegian"}, {"nor", "Norwegian"},
          {"nob", "Norwegian"}, {"it", "Italian"}, {"ita", "Italian"}, {"tr", "Turkish"}, {"tur", "Turkish"}, {"sv", "Swedish"}, {"swe", "Swedish"},
          {"da", "Danish"}, {"dan", "Danish"}, {"nl", "Dutch"}, {"dut", "Dutch"}, {"nld", "Dutch"}, {"ja", "Japanese"}, {"jpn", "Japanese"},
          {"ko", "Korean"}, {"kor", "Korean"}, {"zh", "Chinese"}, {"chi", "Chinese"}, {"zho", "Chinese"}, {"ru", "Russian"}, {"rus", "Russian"},
          {"pt", "Portuguese"}, {"por", "Portuguese"}, {"pl", "Polish"}, {"pol", "Polish"}};
      std::string l = lang == "und" ? "" : lang;
      for (const auto& [code, name] : kNames) if (l == code) l = name;
      if (!title.empty() && title != l) l += (l.empty() ? "" : ", ") + title;
      if (l.empty()) l = "Track " + std::to_string(k.id);
      if (k.type == "audio") {
        const std::string codec = t.value("codec", "");
        const int ch = t.value("demux-channel-count", 0);
        if (!codec.empty()) l += ", " + codec;
        if (ch) l += ch == 1 ? " mono" : ch == 2 ? " stereo" : ch == 6 ? " 5.1" : ch == 8 ? " 7.1" : " " + std::to_string(ch) + " ch";
      }
      k.label = l;
      tracks_.push_back(std::move(k));
    }
  } catch (const std::exception& e) {
    log::warn("track list: %s", e.what());
  }
}

// The file is open: what could not be told before.
void Playback::loaded() {
  read_tracks();
  for (const auto& s : extra_subs_) engine_->command({"sub-add", s, subtitle_ == 0 ? "auto" : "select"});
  failures_ = 0;
}

std::vector<std::pair<std::string, std::string>> Playback::info() {
  std::vector<std::pair<std::string, std::string>> r;
  const auto add = [&r](const std::string& name, const std::string& value) {
    if (!value.empty() && value != "0" && value != "no") r.emplace_back(name, value);
  };
  const Item& it = current();
  if (it.local()) {
    add("File", media::base_name(it.url));
    add("Folder", media::parent(it.url));
    add("Size", media::size_text(std::strtoull(engine_->get("file-size").c_str(), nullptr, 10)));
  } else {
    const size_t h = it.url.find("://") + 3;
    const std::string host = it.url.substr(h, it.url.find_first_of("/?#", h) - h);
    add("From", host.substr(host.rfind('@') + 1));
  }
  add("Format", engine_->get("file-format"));
  if (state_.duration_s > 0) add("Length", media::time_text(state_.duration_s));
  if (state_.has_video) {
    add("Video", engine_->get("video-codec"));
    const std::string w = engine_->get("current-tracks/video/demux-w"), h = engine_->get("current-tracks/video/demux-h");
    if (!w.empty()) add("Picture", w + "x" + h);
    const double fps = std::atof(engine_->get("container-fps").c_str());
    char f[16];
    std::snprintf(f, sizeof(f), "%.4g", fps);
    if (fps > 0) add("Frames a second", f);
    const double kbit = std::atof(engine_->get("video-bitrate").c_str()) / 1000;
    if (kbit > 0) add("Video rate", std::to_string(static_cast<int>(kbit)) + " kbit/s");
    const std::string hw = engine_->get("hwdec-current");
    r.emplace_back("Decoded by", hw.empty() || hw == "no" ? "processor" : hw);
    r.emplace_back("Frames dropped", engine_->get("frame-drop-count") + " late, " + engine_->get("decoder-frame-drop-count") + " skipped");
  }
  if (state_.has_audio) {
    add("Audio", engine_->get("audio-codec"));
    add("Sound", engine_->get("audio-params/samplerate") + " Hz, " + engine_->get("audio-params/hr-channels"));
    const double kbit = std::atof(engine_->get("audio-bitrate").c_str()) / 1000;
    if (kbit > 0) add("Audio rate", std::to_string(static_cast<int>(kbit)) + " kbit/s");
    add("Sound goes to", engine_->get("current-ao"));
  }
  add("Title", tag_title_);
  add("Artist", tag_artist_);
  add("Album", tag_album_);
  return r;
}

bool Playback::render(uint8_t* buf, int w, int h, size_t stride) {
  return active_ && engine_->render(buf, w, h, stride);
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
  const double at = state_.position_s;
  if (monitor_gone_ >= 2 && active_ && out_.hdmi) {
    log::info("HDMI monitor unplugged, playing on the LCD");
    app_.toast->show("Monitor unplugged. Playing here.", Toast::Kind::Info, 2500);
    restart_at(at);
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
    restart_at(at);
  }
}

void Playback::tick(uint32_t now) {
  now_ = now;
  if (now - monitor_at_ >= 1000) {
    monitor_at_ = now;
    watch_monitor();
  }
  if (sleep_at_ && static_cast<int32_t>(now - sleep_at_) >= 0) {
    sleep_at_ = 0;
    if (active_) {
      stop();
      app_.info("Sleep timer: stopped");
    }
  }
  if (!active_) return;
  state_ = engine_->poll(now);
  if (state_.loaded && !was_loaded_) {
    was_loaded_ = true;
    loaded();
    last_look_ = now - 1500;
  }
  if (state_.loaded && !state_.ended) live_ = !state_.seekable && !current().local() && (state_.duration_s <= 0 || guess_live(current()));
  if (state_.loaded && now - last_look_ >= 2000) {
    last_look_ = now;
    read_tracks();
    tag_title_ = engine_->get("media-title");
    if (tag_title_ == media::base_name(current().url) || media::has_scheme(tag_title_)) tag_title_.clear();
    if (current().kind != Kind::Stream || !state_.has_video) {
      tag_artist_ = engine_->get("metadata/by-key/artist");
      tag_album_ = engine_->get("metadata/by-key/album");
    }
  }
  if (state_.needs_processor && !processor_) {
    processor_ = true;
    app_.toast->show("These subtitles are pictures. The video may not be smooth with them.", Toast::Kind::Info, 3500);
    restart_at(state_.position_s);
    return;
  }
  if (state_.decoder_failed && !processor_) {
    // One that worked and then hung mostly works again. One that never showed anything does not.
    processor_ = decoder_again_ || !state_.started;
    decoder_again_ = true;
    log::warn("the hardware decoder failed, %s", processor_ ? "going on with the processor" : "trying it once more");
    restart_at(state_.position_s);
    return;
  }
  if (state_.picture_failed) {
    if (monitor_retries_++ == 0) {
      log::warn("no picture on the monitor, trying once more");
      restart_at(state_.position_s);
      return;
    }
    stop();
    app_.error("The monitor shows no picture. Tab plays on the Cardputer screen.");
    return;
  }
  if (!state_.heavy.empty() && !state_.failed && !heavy_told_) {
    heavy_told_ = true;
    app_.toast->show("Much for the Zero (" + state_.heavy + "). It may not be smooth.", Toast::Kind::Warning, 4000);
  }
  const Item item = current();
  // A drive that was pulled out: files end early or fail. Keep the place, and do not run through the rest of the list.
  if ((state_.failed || state_.ended) && item.local() && app_.drives->gone(item.url)) {
    log::warn("the drive with the file is gone");
    app_.toast->show("The drive was unplugged. Plug it in again and open this from Continue.", Toast::Kind::Warning, 5000);
    stop();
    return;
  }
  if ((state_.failed || state_.ended) && live_ && was_loaded_ && retries_ < 3) {
    // Channels drop now and then: tune in again.
    ++retries_;
    log::warn("stream ended (%s), reconnecting (%d)", state_.error.c_str(), retries_);
    app_.toast->show("Connecting again...", Toast::Kind::Warning, 1500);
    engine_->stop();
    keep_choices_ = true;
    start_current(0);
    return;
  }
  // Some servers keep the line open and never send anything.
  if (!item.local() && !state_.started && !state_.paused && !state_.failed && now - opened_at_ > (state_.loaded ? 40000u : 25000u)) {
    state_.failed = true;
    state_.error = "nothing came for too long";
  }
  if (state_.failed) {
    log::error("playback failed: %s", state_.error.c_str());
    const bool stream = !item.local();
    const std::string skip = stream && place_ + 1 < count() ? "\nn: the next one" : "";
    app_.error((!state_.heavy.empty() ? "Too much for the Zero: " + state_.heavy : stream ? "\"" + item.title + "\" does not answer or cannot be played. It may be off the air." : "Cannot play " + media::base_name(item.url)) + skip);
    // In a list of files, go on with the next one. A channel that is off stays the person's choice.
    if (!stream && place_ + 1 < count() && ++failures_ < 5) next();
    else stop();
    dead_ = stream;
    return;
  }
  if (state_.ended) {
    save_progress(true);
    if (sleep_at_end_) {
      sleep_at_end_ = false;
      stop();
      return;
    }
    next(true);
    return;
  }
  if (state_.started && state_.position_s > 10) retries_ = 0;
  if (now - last_save_ >= 15000 && !state_.paused && !live()) {
    last_save_ = now;
    save_progress();
  }
}

// ---------- main loop ----------

namespace {
std::atomic<bool> g_quit{false};
constexpr unsigned kQuitSeconds = 1;  // the launcher kills us two seconds later

// A hanging drive or player must not keep the program from ending.
void on_quit_signal(int) {
  g_quit = true;
  alarm(kQuitSeconds);
}
void on_quit_late(int) { _exit(0); }

// Keys that do the same everywhere, as in VLC's menus.
bool global_key(App& app, const KeyEvent& k) {
  Playback& pb = *app.playback;
  if (pb.active()) {
    switch (k.key) {
      case Key::PlayPause: pb.toggle_pause(); return true;
      case Key::Next: pb.next(); return true;
      case Key::Prev: pb.prev(); return true;
      case Key::VolumeUp: pb.change_volume(5); return true;
      case Key::VolumeDown: pb.change_volume(-5); return true;
      default: break;
    }
  }
  if (pb.can_skip() && (k.key == Key::Next || (k.key == Key::Char && k.ch == 'n' && !k.ctrl)) && app.nav->top() && !app.nav->top()->wants_text()) {
    pb.jump_to(pb.place() + 1);
    if (pb.active()) app.nav->push(make_player_screen(app));
    return true;
  }
  if (k.key == Key::Char && k.ctrl && (k.ch == 'q' || k.ch == 'Q')) {
    app.quit = true;
    return true;
  }
  return false;
}
}  // namespace

int run(const std::vector<std::string>& files) {
  App app;
  app.dir = store::config_dir();
  log::open(app.dir);
  crash::install(app.dir);
  const bool crashed_before = crash::last_run_crashed(app.dir, true);
  log::info("ZLC %s starting, data in %s", ZLC_VERSION, app.dir.c_str());

  std::signal(SIGINT, on_quit_signal);
  std::signal(SIGTERM, on_quit_signal);
  std::signal(SIGALRM, on_quit_late);
  // First of all, the desktop on the monitor goes.
  auto engine = player::make_player();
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
  app.library = std::make_unique<store::Library>(app.dir);
  net::CurlHttp http;
  app.http = &http;

  {
    // Scope: everything that owns LVGL objects or threads goes away before lv_deinit.
    media::DriveWatch drives;
    app.drives = &drives;
    Worker files_worker("files");
    Worker web("web");
    Worker scanner("scanner", true);
    app.files = &files_worker;
    app.web = &web;
    app.scanner = &scanner;
    // Before the Navigator: lists on screens hold pictures from it, so it must go last.
    ImageCache images(http, 3 * 1024 * 1024, store::cache_dir() + "/files");
    app.images = &images;
    Navigator nav(screen);
    Toast toast(lv_layer_top(), app.fonts);
    app.nav = &nav;
    app.toast = &toast;
    Playback playback(app, std::move(engine));
    app.playback = &playback;

    nav.reset(make_home_screen(app));
    if (!files.empty()) {
      auto list = std::make_shared<std::vector<Item>>();
      for (const auto& f : files) {
        char* full = media::has_scheme(f) ? nullptr : realpath(f.c_str(), nullptr);
        Item it = media::item_of(full ? full : f);
        std::free(full);
        struct stat st {};
        if (it.local() && stat(it.url.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) it.kind = Kind::Folder;
        if (it.kind == Kind::Other) it.kind = Kind::Video;  // asked for by name: let the player try
        list->push_back(std::move(it));
      }
      if (list->size() == 1) app.open(list->front());
      else app.play(list, 0);
    }
    nav.apply();

    if (damaged) toast.show("Settings file was damaged. Starting fresh.", Toast::Kind::Warning, 4000);
    else if (crashed_before) toast.show("ZLC closed unexpectedly last time. A report was saved.", Toast::Kind::Warning, 4000);

    std::unique_ptr<Script> script;
    if (const char* s = std::getenv("ZLC_SCRIPT")) script = std::make_unique<Script>(s);

    std::vector<KeyEvent> keys;
    uint32_t esc_since = 0;
    std::vector<media::Drive> known;
    int drive_generation = -1;
    uint32_t last_frame = platform::tick_ms();
    const bool stay = std::getenv("ZLC_NO_QUIT") != nullptr;  // for the random-key test
    while (!g_quit && !app.quit) {
      app.now = platform::tick_ms();
      keys.clear();
      if (!plat->poll(keys)) break;
      if (script && !script->tick(app.now, keys, *plat, files_worker.busy() || web.busy() || scanner.busy())) break;

      for (const auto& raw : keys) {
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
        if (global_key(app, raw)) continue;
        Screen* top = nav.top();
        if (!top) continue;
        top->on_key(top->wants_text() ? raw : translate_navigation_key(raw));
        nav.apply();  // a key may open or close a screen; the next key goes to the new one
      }

      if (drives.generation() != drive_generation) {
        const bool first = drive_generation < 0;
        drive_generation = drives.generation();
        const auto list = drives.drives();
        for (const auto& d : list) {
          if (first || std::find(known.begin(), known.end(), d) != known.end()) continue;
          if (!d.mount.empty()) toast.show("USB drive ready: " + d.label, Toast::Kind::Info, 2500);
          else if (!d.problem.empty()) toast.show(d.label + ": " + d.problem, Toast::Kind::Warning, 5000);
        }
        known = list;
        app.rescan();
      }
      files_worker.pump();
      web.pump();
      scanner.pump();
      images.set_quiet(playback.active() && !playback.state().paused);
      images.pump();
      nav.apply();
      playback.tick(app.now);
      if (Screen* top = nav.top()) top->tick(app.now);
      if (stay) app.quit = false;
      nav.apply();
      toast.set_top(nav.top() && nav.top()->shows_video());
      toast.tick(app.now);
      const uint32_t wait = lv_timer_handler();
      // Sleep less while a video plays (frames), more when idle (battery).
      const uint32_t frame = playback.active() && playback.state().has_video && !playback.on_hdmi() ? 8 : std::min<uint32_t>(wait, 20);
      const uint32_t spent = platform::tick_ms() - last_frame;
      if (spent < frame) usleep((frame - spent) * 1000);
      last_frame = platform::tick_ms();
    }
    log::info("quitting");
    alarm(kQuitSeconds);
    app.stop_scan = true;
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

}  // namespace zlc::ui
