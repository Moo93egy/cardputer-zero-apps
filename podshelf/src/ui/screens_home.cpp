#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "core/text.h"
#include "ui/screens.h"
#include "ui/theme.h"

namespace podshelf::app {

// --- Home ---

void HomeScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, "PodShelf");
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH);
  make_footer(app_, root, "Enter Open   fn+Q Play/Pause   Esc Quit");
  refresh();
}

void HomeScreen::refresh() {
  const State& st = app_.state();
  std::vector<Row> rows;
  actions_.clear();

  Row cont;
  if (const auto& last = st.last_played()) {
    cont.title = std::string(LV_SYMBOL_PLAY "  ") + last->title;
    cont.subtitle = "Continue: " + last->subtitle;
    if (last->source == PlayItem::Source::Podcast) {
      const EpisodeProgress p = st.progress(last->id);
      const double dur = p.duration > 0 ? p.duration : last->duration;
      if (dur > 0) cont.progress = std::min(1.0, p.position / dur);
    }
  } else {
    cont.title = LV_SYMBOL_PLAY "  Continue";
    cont.subtitle = "Nothing played yet";
  }
  rows.push_back(cont);
  actions_.push_back(Action::Continue);

  if (app_.now().active) {
    Row np;
    np.title = LV_SYMBOL_VOLUME_MAX "  Now playing";
    np.subtitle = app_.now().item.title;
    rows.push_back(np);
    actions_.push_back(Action::NowPlaying);
  }

  const size_t n = st.subscriptions().size();
  rows.push_back(Row{LV_SYMBOL_LIST "  Podcasts",
                     n == 0 ? "No subscriptions yet" : std::to_string(n) + (n == 1 ? " subscription" : " subscriptions")});
  actions_.push_back(Action::Podcasts);
  rows.push_back(Row{LV_SYMBOL_PLUS "  Find podcasts", "Search the directory or paste a feed address"});
  actions_.push_back(Action::Search);

  Row abs;
  abs.title = LV_SYMBOL_DIRECTORY "  Audiobookshelf";
  if (st.abs().signed_in()) {
    std::string host = st.abs().server;
    if (auto p = host.find("://"); p != std::string::npos) host = host.substr(p + 3);
    abs.subtitle = (st.abs().username.empty() ? "Signed in" : st.abs().username) + " on " + host;
  } else {
    abs.subtitle = "Audiobooks and podcasts from your server";
  }
  rows.push_back(abs);
  actions_.push_back(Action::Abs);
  rows.push_back(Row{LV_SYMBOL_SETTINGS "  Settings", ""});
  actions_.push_back(Action::Settings);

  list_->set_rows(rows, list_->selected() < 0 ? 0 : list_->selected());
}

void HomeScreen::tick() {
  header_->tick();
  // Show or hide the Now playing row when playback starts or stops.
  const bool has_np = std::find(actions_.begin(), actions_.end(), Action::NowPlaying) != actions_.end();
  if (has_np != app_.now().active) refresh();
}

bool HomeScreen::key(const ui::KeyEvent& e) {
  if (list_->key(e)) return true;
  if (e.key == ui::Key::Esc) {
    app_.quit();
    return true;
  }
  if (e.key != ui::Key::Enter) return false;
  const int i = list_->selected();
  if (i < 0 || i >= static_cast<int>(actions_.size())) return true;
  switch (actions_[i]) {
    case Action::Continue: app_.resume_last(); break;
    case Action::NowPlaying: app_.open_now_playing(); break;
    case Action::Podcasts: app_.push(std::make_unique<SubscriptionsScreen>(app_)); break;
    case Action::Search: app_.push(std::make_unique<SearchScreen>(app_)); break;
    case Action::Abs:
      if (app_.state().abs().signed_in()) {
        app_.push(std::make_unique<AbsHomeScreen>(app_));
      } else {
        app_.push(std::make_unique<AbsLoginScreen>(app_));
      }
      break;
    case Action::Settings: app_.push(std::make_unique<SettingsScreen>(app_)); break;
  }
  return true;
}

// --- Settings ---

void SettingsScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, "Settings");
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH);
  make_footer(app_, root, "Enter Change   Esc Back");
  refresh();
}

void SettingsScreen::refresh() {
  const State& st = app_.state();
  char speed[16];
  std::snprintf(speed, sizeof speed, "%.2gx", st.settings().speed);
  std::vector<Row> rows = {
      {"Skip back", "", std::to_string(st.settings().skip_back) + " s", -1, false, color::kAccent},
      {"Skip forward", "", std::to_string(st.settings().skip_forward) + " s", -1, false, color::kAccent},
      {"Playback speed", "", speed, -1, false, color::kAccent},
      {"Volume", "", std::to_string(st.settings().volume) + "%", -1, false, color::kAccent},
  };
  if (st.abs().signed_in()) {
    rows.push_back({"Sign out of Audiobookshelf", st.abs().server});
  }
  rows.push_back({"About PodShelf", "Version " PODSHELF_VERSION_STRING ", MIT license"});
  list_->set_rows(rows, list_->selected() < 0 ? 0 : list_->selected());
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
  const bool signed_in = app_.state().abs().signed_in();
  if (i == 0) {
    s.skip_back = cycle(s.skip_back, {5, 10, 15, 30, 60});
  } else if (i == 1) {
    s.skip_forward = cycle(s.skip_forward, {10, 15, 30, 45, 60, 90});
  } else if (i == 2) {
    app_.cycle_speed();
  } else if (i == 3) {
    s.volume = cycle(s.volume, {25, 50, 75, 100, 115, 130});
    app_.player().set_volume(s.volume);
  } else if (i == 4 && signed_in) {
    app_.abs_async([](AbsClient& c) -> std::function<void()> {
      c.logout();
      return nullptr;
    });
    app_.state().abs() = AbsAccount{};
    app_.toast("Signed out of Audiobookshelf");
  } else {
    app_.push(std::make_unique<InfoScreen>(
        app_, "About PodShelf",
        "PodShelf " PODSHELF_VERSION_STRING "\n\nPodcasts and Audiobookshelf for the Cardputer Zero.\n\n"
        "Podcast search uses the public Apple Podcasts directory. Audiobookshelf needs your own server; "
        "PodShelf talks only to the address you enter.\n\n"
        "Keys: fn+Q play/pause, fn+W back, fn+E forward, fn+S/fn+D volume. F X Z C move in lists.\n\n"
        "Not affiliated with Apple or the Audiobookshelf project. MIT license."));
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
  make_footer(app_, root, on_enter_ ? "Enter Play   Up/Down Scroll   Esc Back" : "Up/Down Scroll   Esc Back");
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
        {"play", ui::Key::PlayPause}, {"next", ui::Key::Next}, {"prev", ui::Key::Prev}};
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
