#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "core/rss.h"
#include "core/text.h"
#include "ui/screens.h"
#include "ui/theme.h"

namespace podshelf::app {

// --- Home (Listen tab) ---

namespace {

std::string abs_host(const AbsAccount& a) {
  std::string host = a.server;
  if (auto p = host.find("://"); p != std::string::npos) host = host.substr(p + 3);
  return host;
}

}  // namespace

void HomeScreen::build(lv_obj_t* root) {
  header_ = Header::tabs(app_, root, kTabListen);
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH);
  footer_ = make_footer(app_, root, "");
  was_active_ = app_.now().active;
  feeds_generation_ = app_.feeds_generation();
  downloads_generation_ = app_.downloads().generation();
  refresh();
  load_new();
}

// Reads the saved feeds of every subscription on the worker thread and keeps the newest
// episodes of each show.
void HomeScreen::load_new() {
  const std::vector<Podcast> subs = app_.state().subscriptions();
  const State* state = &app_.state();
  async([this, subs, state]() -> std::function<void()> {
    auto found = std::make_shared<std::vector<NewEpisode>>();
    for (const Podcast& p : subs) {
      std::string xml, error;
      Feed feed;
      if (!state->read_feed_cache(p.feed_url, xml) || !parse_feed(xml, p.feed_url, feed, error)) continue;
      Podcast pod = p;
      if (pod.title.empty()) pod.title = feed.podcast.title;
      for (size_t i = 0; i < feed.episodes.size() && i < 6; ++i) {
        found->push_back(NewEpisode{pod, feed.episodes[i]});
      }
    }
    std::stable_sort(found->begin(), found->end(), [](const NewEpisode& a, const NewEpisode& b) {
      return a.episode.published > b.episode.published;
    });
    return [this, found] {
      new_ = *found;
      loaded_ = true;
      refresh();
    };
  });
}

void HomeScreen::refresh() {
  const State& st = app_.state();
  const NowPlaying& now = app_.now();
  std::vector<Row> rows;
  entries_.clear();

  // Continue / Now playing.
  const std::optional<PlayItem>& last = st.last_played();
  if (now.active || last) {
    const PlayItem& it = now.active ? now.item : *last;
    const bool abs = it.source == PlayItem::Source::Abs;
    Row r;
    r.kicker = now.active ? (app_.player().status().paused ? "PAUSED" : "NOW PLAYING") : "CONTINUE LISTENING";
    r.title = it.title;
    r.tile = it.subtitle.empty() ? it.title : it.subtitle;
    std::string sub = it.subtitle;
    if (!abs) {
      const EpisodeProgress p = st.progress(it.id);
      const double dur = p.duration > 0 ? p.duration : it.duration;
      if (dur > 0 && p.position > 0) {
        r.progress = std::min(1.0, p.position / dur);
        sub += "  ·  " + format_length(std::max(0.0, dur - p.position)) + " left";
      }
    }
    r.subtitle = sub.empty() ? " " : sub;
    r.right = LV_SYMBOL_PLAY;
    r.right_color = abs ? color::kAccent2 : color::kAccent;
    rows.push_back(r);
    entries_.push_back(Entry{Action::Continue});
  }

  // New episodes from subscriptions, skipping played ones and the one in Continue.
  const std::string current = now.active ? now.item.id : (last ? last->id : "");
  int shown = 0;
  for (size_t i = 0; i < new_.size() && shown < 12; ++i) {
    const Episode& ep = new_[i].episode;
    const EpisodeProgress p = st.progress(ep.guid);
    if (p.played || ep.guid == current) continue;
    if (shown == 0) {
      rows.push_back(section_row("NEW EPISODES"));
      entries_.push_back(Entry{Action::Episode, -1});
    }
    Row r;
    r.title = ep.title;
    r.tile = new_[i].podcast.title;
    std::string sub = new_[i].podcast.title;
    const std::string date = format_date(ep.published);
    if (!date.empty()) sub += "  ·  " + date;
    const double dur = ep.duration > 0 ? ep.duration : p.duration;
    if (p.position > 5 && dur > 0) {
      r.progress = p.position / dur;
      sub += "  ·  " + format_length(dur - p.position) + " left";
    } else if (dur > 0) {
      r.right = format_length(dur);
    }
    uint32_t badge_color = color::kDim;
    const std::string badge = download_badge(app_, ep.guid, badge_color);
    if (!badge.empty()) {
      r.right = badge;
      r.right_color = badge_color;
    }
    r.subtitle = sub;
    rows.push_back(r);
    entries_.push_back(Entry{Action::Episode, static_cast<int>(i)});
    ++shown;
  }

  // Ways to find more to listen to.
  rows.push_back(section_row(st.subscriptions().empty() ? "GET STARTED" : "MORE"));
  entries_.push_back(Entry{Action::Episode, -1});
  Row find{"Find a podcast", "Search by name or paste a feed address"};
  find.icon = LV_SYMBOL_PLUS;
  rows.push_back(find);
  entries_.push_back(Entry{Action::Search});
  if (!st.subscriptions().empty()) {
    const size_t n = st.subscriptions().size();
    Row subs{"Your podcasts", std::to_string(n) + (n == 1 ? " show" : " shows")};
    subs.icon = LV_SYMBOL_LIST;
    rows.push_back(subs);
    entries_.push_back(Entry{Action::Podcasts});
  }
  {
    const auto list = app_.downloads().list();
    int done = 0, pending = 0;
    for (const auto& d : list) {
      if (d.done()) ++done;
      else if (d.status != Download::Status::Failed) ++pending;
    }
    if (!list.empty()) {
      Row dl{"Downloads", pending > 0 ? "Downloading " + std::to_string(pending) + ", " + std::to_string(done) + " ready offline"
                                      : std::to_string(done) + (done == 1 ? " episode" : " episodes") + " ready offline"};
      dl.icon = LV_SYMBOL_DOWNLOAD;
      rows.push_back(dl);
      entries_.push_back(Entry{Action::Downloads});
    }
  }
  Row abs{"Audiobookshelf", st.abs().signed_in() ? "Your books on " + abs_host(st.abs())
                                                  : "Connect your server for audiobooks"};
  abs.icon = LV_SYMBOL_DIRECTORY;
  rows.push_back(abs);
  entries_.push_back(Entry{Action::Abs});

  list_->set_rows(rows, list_->selected() < 0 ? 0 : list_->selected());
  set_footer(app_, footer_, now.active ? "Enter Play|Tab More|Space Player|Z/C Tabs" : "Enter Play|Tab More|Z/C Tabs|Esc Quit");
}

void HomeScreen::tick() {
  header_->tick();
  // New feeds were fetched: read them again. Downloads moved on: redraw (twice a second at most).
  if (feeds_generation_ != app_.feeds_generation()) {
    feeds_generation_ = app_.feeds_generation();
    load_new();
  }
  const uint32_t now = platform::tick_ms();
  if (now >= next_check_ms_) {
    next_check_ms_ = now + 500;
    if (downloads_generation_ != app_.downloads().generation()) {
      downloads_generation_ = app_.downloads().generation();
      refresh();
    }
  }
  // Swap Continue and Now playing when playback starts or stops.
  if (was_active_ != app_.now().active) {
    was_active_ = app_.now().active;
    refresh();
    list_->select(0);  // Continue / Now playing
  }
}

void HomeScreen::episode_menu(int index) {
  if (index < 0 || index >= static_cast<int>(new_.size())) return;
  open_episode_menu(app_, new_[index].podcast, new_[index].episode, true, [this] { refresh(); });
}

bool HomeScreen::key(const ui::KeyEvent& e) {
  if (list_->key(e)) {
    confirm_.clear();
    return true;
  }
  const int i = list_->selected();
  if (i < 0 || i >= static_cast<int>(entries_.size())) return false;
  const Entry en = entries_[i];
  if (e.key == ui::Key::Tab || (e.key == ui::Key::Char && (e.ch == 'o' || e.ch == 'O'))) {
    if (en.action == Action::Episode) {
      episode_menu(en.episode);
    } else if (en.action == Action::Continue && app_.now().active) {
      app_.open_now_playing();
    }
    return true;
  }
  if (e.key == ui::Key::Char && (e.ch == 'd' || e.ch == 'D') && en.action == Action::Episode && en.episode >= 0) {
    toggle_download(app_, new_[en.episode].podcast, new_[en.episode].episode, confirm_);
    return true;
  }
  if (e.key != ui::Key::Enter) return false;
  switch (en.action) {
    case Action::Continue:
      if (app_.now().active) {
        app_.open_now_playing();
      } else {
        app_.resume_last();
      }
      break;
    case Action::Episode:
      if (en.episode >= 0) app_.play_podcast(new_[en.episode].podcast, new_[en.episode].episode);
      break;
    case Action::Podcasts: app_.open_tab(kTabPodcasts); break;
    case Action::Search: app_.push(std::make_unique<SearchScreen>(app_)); break;
    case Action::Abs: app_.open_tab(kTabBooks); break;
    case Action::Downloads: app_.push(std::make_unique<DownloadsScreen>(app_)); break;
  }
  return true;
}

// --- Settings ---

void SettingsScreen::build(lv_obj_t* root) {
  header_ = Header::tabs(app_, root, kTabSettings);
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH);
  make_footer(app_, root, "Enter Change|Z/C Tabs|Esc Back");
  refresh();
}

namespace {
enum class SettingRow {
  None, SkipBack, SkipForward, Speed, Volume, Downloads, AutoKeep, DeleteFinished, CheckNow, SignOut, SignIn, Keys, About
};
}

void SettingsScreen::refresh() {
  const State& st = app_.state();
  char speed[16];
  std::snprintf(speed, sizeof speed, "%.2gx", st.settings().speed);
  std::vector<Row> rows;
  std::vector<SettingRow> what;
  auto add = [&](Row r, SettingRow w) {
    rows.push_back(std::move(r));
    what.push_back(w);
  };
  auto value = [](const std::string& title, const std::string& v) {
    return Row{title, "", v + "  " LV_SYMBOL_RIGHT, -1, false, color::kAccent};
  };
  add(section_row("PLAYER"), SettingRow::None);
  add(value("Skip back", std::to_string(st.settings().skip_back) + " s"), SettingRow::SkipBack);
  add(value("Skip forward", std::to_string(st.settings().skip_forward) + " s"), SettingRow::SkipForward);
  add(value("Playback speed", speed), SettingRow::Speed);
  add(value("Volume", std::to_string(st.settings().volume) + "%"), SettingRow::Volume);
  add(section_row("DOWNLOADS"), SettingRow::None);
  add(Row{"Downloads", format_bytes(app_.downloads().used_bytes()) + " used, " +
                           format_bytes(app_.downloads().free_bytes()) + " free", LV_SYMBOL_RIGHT},
      SettingRow::Downloads);
  add(value("Auto-download takes", "newest " + std::to_string(st.settings().auto_keep)), SettingRow::AutoKeep);
  add(value("Delete after playing", st.settings().delete_finished ? "On" : "Off"), SettingRow::DeleteFinished);
  add(Row{"Check for new episodes", app_.refreshing() ? "Checking..." : "Shows are checked every hour", ""},
      SettingRow::CheckNow);
  add(section_row("AUDIOBOOKSHELF"), SettingRow::None);
  if (st.abs().signed_in()) {
    add(Row{"Sign out", st.abs().username.empty() ? st.abs().server : st.abs().username + " on " + st.abs().server},
        SettingRow::SignOut);
  } else {
    add(Row{"Sign in", "Connect your own server"}, SettingRow::SignIn);
  }
  add(section_row("HELP"), SettingRow::None);
  add(Row{"Keyboard shortcuts", ""}, SettingRow::Keys);
  add(Row{"About PodShelf", "Version " PODSHELF_VERSION_STRING ", MIT license"}, SettingRow::About);
  rows_what_.clear();
  for (SettingRow w : what) rows_what_.push_back(static_cast<int>(w));
  list_->set_rows(rows, list_->selected() < 0 ? 1 : list_->selected());
}

bool SettingsScreen::key(const ui::KeyEvent& e) {
  if (list_->key(e)) return true;
  if (e.key != ui::Key::Enter) return false;
  Settings& s = app_.state().settings();
  auto cycle = [](int v, std::initializer_list<int> steps) {
    for (int x : steps) {
      if (x > v) return x;
    }
    return *steps.begin();
  };
  const int i = list_->selected();
  if (i < 0 || i >= static_cast<int>(rows_what_.size())) return true;
  switch (static_cast<SettingRow>(rows_what_[i])) {
    case SettingRow::None: return true;
    case SettingRow::SkipBack: s.skip_back = cycle(s.skip_back, {5, 10, 15, 30, 60}); break;
    case SettingRow::SkipForward: s.skip_forward = cycle(s.skip_forward, {10, 15, 30, 45, 60, 90}); break;
    case SettingRow::Speed: app_.cycle_speed(); break;
    case SettingRow::Volume:
      s.volume = cycle(s.volume, {25, 50, 75, 100, 115, 130});
      app_.player().set_volume(s.volume);
      break;
    case SettingRow::Downloads:
      app_.push(std::make_unique<DownloadsScreen>(app_));
      return true;
    case SettingRow::AutoKeep: s.auto_keep = cycle(s.auto_keep, {1, 3, 5, 10}); break;
    case SettingRow::DeleteFinished: s.delete_finished = !s.delete_finished; break;
    case SettingRow::CheckNow:
      app_.refresh_feeds(true);
      break;
    case SettingRow::SignOut:
      app_.abs_async([](AbsClient& c) -> std::function<void()> {
        c.logout();
        return nullptr;
      });
      app_.state().abs() = AbsAccount{};
      app_.toast("Signed out of Audiobookshelf");
      break;
    case SettingRow::SignIn:
      app_.push(std::make_unique<AbsLoginScreen>(app_));
      return true;
    case SettingRow::Keys:
      app_.push(std::make_unique<InfoScreen>(
          app_, "Keyboard shortcuts",
          "EVERYWHERE\n"
          "Z / C  switch tabs (Listen, Podcasts, Books, Settings)\n"
          "F / X  move up / down in lists\n"
          "Enter  open or play\n"
          "Tab  more actions for the selected row\n"
          "Space  open the player while something plays\n"
          "Esc  back\n"
          "fn+Q  play / pause    fn+W / fn+E  skip\n"
          "fn+S / fn+D  volume\n\n"
          "EPISODES\n"
          "M  mark played    I  show notes    S  subscribe\n"
          "D  download (again: delete)    A  download the whole show\n\n"
          "PLAYER\n"
          "Space / Enter  play / pause\n"
          "Z / C  skip back / forward\n"
          "F / X  volume up / down\n"
          "B / N  previous / next chapter    K  chapter list\n"
          "P  speed    T  sleep timer    O  stop"));
      return true;
    case SettingRow::About:
      app_.push(std::make_unique<InfoScreen>(
          app_, "About PodShelf",
          "PodShelf " PODSHELF_VERSION_STRING "\n\nPodcasts and Audiobookshelf for the Cardputer Zero.\n\n"
          "Podcast search uses the public Apple Podcasts directory. Downloads go to ~/.local/share/podshelf/downloads. "
          "Audiobookshelf needs your own server; "
          "PodShelf talks only to the address you enter.\n\n"
          "Not affiliated with Apple or the Audiobookshelf project. MIT license."));
      return true;
  }
  app_.save_state();
  refresh();
  return true;
}

// --- Info ---

void InfoScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, title_);
  box_ = lv_obj_create(root);
  make_plain(box_);
  lv_obj_add_flag(box_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(box_, kScreenW, kScreenH - kHeaderH - kFooterH);
  lv_obj_set_pos(box_, 0, kHeaderH);
  lv_obj_set_style_pad_hor(box_, 10, 0);
  lv_obj_set_style_pad_ver(box_, 6, 0);
  lv_obj_t* l = make_label(box_, app_.fonts().normal, color::kText, text_.empty() ? "No description." : text_);
  lv_obj_set_width(l, kScreenW - 20);
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
  make_footer(app_, root, on_enter_ ? "Enter Play|F/X Scroll|Esc Back" : "F/X Scroll|Esc Back");
}

bool InfoScreen::key(const ui::KeyEvent& e) {
  switch (e.key) {
    case ui::Key::Up: lv_obj_scroll_by_bounded(box_, 0, 40, LV_ANIM_OFF); return true;
    case ui::Key::Down: lv_obj_scroll_by_bounded(box_, 0, -40, LV_ANIM_OFF); return true;
    case ui::Key::Left:
    case ui::Key::PageUp: lv_obj_scroll_by_bounded(box_, 0, 110, LV_ANIM_OFF); return true;
    case ui::Key::Right:
    case ui::Key::PageDown: lv_obj_scroll_by_bounded(box_, 0, -110, LV_ANIM_OFF); return true;
    case ui::Key::Enter:
      if (on_enter_) {
        auto f = on_enter_;
        app_.pop();
        f();
      }
      return true;
    default: return false;
  }
}

// --- ScriptRunner ---

ScriptRunner::ScriptRunner(const std::string& script) {
  size_t start = 0;
  while (start < script.size()) {
    size_t end = script.find(';', start);
    if (end == std::string::npos) end = script.size();
    if (end > start) steps_.push_back(script.substr(start, end - start));
    start = end + 1;
  }
}

void ScriptRunner::step(std::vector<ui::KeyEvent>& keys, platform::Platform& platform,
                        const std::function<void()>& quit) {
  if (next_ >= steps_.size()) return;
  const uint32_t now = platform::tick_ms();
  if (now < wait_until_) return;
  const std::string s = steps_[next_++];
  const auto colon = s.find(':');
  const std::string cmd = s.substr(0, colon);
  const std::string arg = colon == std::string::npos ? "" : s.substr(colon + 1);
  wait_until_ = now + 120;  // let the screen settle between steps
  if (cmd == "wait") {
    wait_until_ = now + static_cast<uint32_t>(std::atoi(arg.c_str()));
  } else if (cmd == "type") {
    for (char c : arg) keys.push_back(ui::KeyEvent{ui::Key::Char, c, false});
  } else if (cmd == "key") {
    static const struct { const char* name; ui::Key key; } kKeys[] = {
        {"enter", ui::Key::Enter}, {"esc", ui::Key::Esc},   {"up", ui::Key::Up},     {"down", ui::Key::Down},
        {"left", ui::Key::Left},   {"right", ui::Key::Right}, {"tab", ui::Key::Tab}, {"bs", ui::Key::Backspace},
        {"play", ui::Key::PlayPause}, {"next", ui::Key::Next}, {"prev", ui::Key::Prev},
        {"lang", ui::Key::SwitchLanguage}};
    for (const auto& k : kKeys) {
      if (arg == k.name) keys.push_back(ui::KeyEvent{k.key, 0, false});
    }
  } else if (cmd == "shot") {
    lv_refr_now(nullptr);
    if (!platform.save_snapshot(arg)) std::fprintf(stderr, "screenshot failed: %s\n", arg.c_str());
  } else if (cmd == "quit") {
    quit();
  }
}

}  // namespace podshelf::app
