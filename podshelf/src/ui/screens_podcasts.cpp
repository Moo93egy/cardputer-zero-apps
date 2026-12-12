#include <algorithm>
#include <memory>
#include <unordered_map>

#include "core/rss.h"
#include "core/search.h"
#include "core/text.h"
#include "ui/screens.h"
#include "ui/theme.h"

namespace podshelf::app {

// --- Episode menu ---

void open_episode_notes(App& app, const Podcast& podcast, const Episode& ep) {
  std::string text = ep.title + "\n" + format_date(ep.published);
  if (ep.duration > 0) text += "  ·  " + format_length(ep.duration);
  text += "\n\n" + ep.description;
  App* a = &app;
  app.push(std::make_unique<InfoScreen>(app, podcast.title, text, [a, podcast, ep] { a->play_podcast(podcast, ep); }));
}

std::string download_badge(App& app, const std::string& guid, uint32_t& color) {
  const auto d = app.downloads().get(guid);
  if (!d) return {};
  switch (d->status) {
    case Download::Status::Done:
      color = color::kOk;
      return LV_SYMBOL_DOWNLOAD;
    case Download::Status::Active: {
      color = color::kAccent;
      const double f = d->fraction();
      if (f < 0) return LV_SYMBOL_DOWNLOAD " " + format_bytes(d->bytes);
      return LV_SYMBOL_DOWNLOAD " " + std::to_string(static_cast<int>(f * 100)) + "%";
    }
    case Download::Status::Queued:
      color = color::kDim;
      return LV_SYMBOL_DOWNLOAD " waiting";
    case Download::Status::Failed:
      color = color::kError;
      return LV_SYMBOL_WARNING " failed";
  }
  return {};
}

void toggle_download(App& app, const Podcast& podcast, const Episode& ep, std::string& confirm) {
  const auto d = app.downloads().get(ep.guid);
  if (!d || d->status == Download::Status::Failed) {
    confirm.clear();
    app.download_episode(podcast, ep);
    return;
  }
  if (!d->done()) {
    confirm.clear();
    app.downloads().remove(ep.guid);
    app.toast("Download cancelled");
    return;
  }
  if (confirm != ep.guid) {
    confirm = ep.guid;
    app.toast("Press D again to delete the download (" + format_bytes(d->bytes) + ")");
    return;
  }
  confirm.clear();
  app.downloads().remove(ep.guid);
  app.toast("Download deleted");
}

void open_show_download_menu(App& app, const Podcast& podcast, const std::vector<Episode>& episodes) {
  App* a = &app;
  std::vector<Episode> unplayed;
  uint64_t all_size = 0, unplayed_size = 0;
  for (const auto& e : episodes) {
    all_size += estimate_size(e);
    if (!app.state().progress(e.guid).played) {
      unplayed.push_back(e);
      unplayed_size += estimate_size(e);
    }
  }
  int have = 0;
  for (const auto& d : app.downloads().list()) {
    if (d.feed_url == podcast.feed_url) ++have;
  }
  std::vector<MenuAction> actions;
  if (!episodes.empty()) {
    actions.push_back({"All " + std::to_string(episodes.size()) + " episodes, " + format_bytes(all_size), 'a',
                       [a, podcast, episodes] { a->download_episodes(podcast, episodes, "episodes"); }});
  }
  if (!unplayed.empty() && unplayed.size() != episodes.size()) {
    actions.push_back({std::to_string(unplayed.size()) + " unplayed, " + format_bytes(unplayed_size), 'u',
                       [a, podcast, unplayed] { a->download_episodes(podcast, unplayed, "unplayed episodes"); }});
  }
  if (episodes.size() > 5) {
    std::vector<Episode> newest(episodes.begin(), episodes.begin() + 5);
    actions.push_back({"Newest 5 episodes", 'n', [a, podcast, newest] { a->download_episodes(podcast, newest, "episodes"); }});
  }
  const Podcast* sub = app.state().subscription(podcast.feed_url);
  const bool autodl = sub && sub->auto_download;
  actions.push_back({autodl ? "Auto-download new: on" : "Auto-download new: off", 'o',
                     [a, podcast, episodes, autodl] { a->set_auto_download(podcast, episodes, !autodl); }});
  if (have > 0) {
    actions.push_back({"Delete " + std::to_string(have) + " downloaded", 'x', [a, podcast] {
                         const int n = a->downloads().remove_show(podcast.feed_url);
                         a->toast("Deleted " + std::to_string(n) + (n == 1 ? " download" : " downloads"));
                       }});
  }
  app.push(std::make_unique<MenuScreen>(app, "Download the whole show", std::move(actions)));
}

void open_episode_menu(App& app, const Podcast& podcast, const Episode& ep, bool show_podcast,
                       std::function<void()> changed) {
  App* a = &app;
  const EpisodeProgress p = app.state().progress(ep.guid);
  std::vector<MenuAction> actions;
  if (p.position > 5 && !p.played) {
    actions.push_back({"Resume at " + format_clock(p.position), 0, [a, podcast, ep] { a->play_podcast(podcast, ep); }});
    actions.push_back({"Play from the start", 'r', [a, podcast, ep] { a->play_podcast(podcast, ep, 0); }});
  } else {
    actions.push_back({"Play", 0, [a, podcast, ep, played = p.played] { a->play_podcast(podcast, ep, played ? 0 : -1); }});
  }
  actions.push_back({p.played ? "Mark as not played" : "Mark as played", 'm', [a, ep, p, changed] {
                       a->state().set_played(ep.guid, !p.played);
                       a->save_state();
                       a->toast(p.played ? "Marked as not played" : "Marked as played");
                       if (changed) changed();
                     }});
  const auto dl = app.downloads().get(ep.guid);
  if (!dl || dl->status == Download::Status::Failed) {
    actions.push_back({dl ? "Try the download again" : "Download for offline", 'd',
                       [a, podcast, ep] { a->download_episode(podcast, ep); }});
  } else if (!dl->done()) {
    actions.push_back({"Cancel the download", 'd', [a, ep] {
                         a->downloads().remove(ep.guid);
                         a->toast("Download cancelled");
                       }});
  } else {
    actions.push_back({"Delete download, " + format_bytes(dl->bytes), 'd', [a, ep] {
                         a->downloads().remove(ep.guid);
                         a->toast("Download deleted");
                       }});
  }
  actions.push_back({"Show notes", 'i', [a, podcast, ep] { open_episode_notes(*a, podcast, ep); }});
  if (show_podcast) {
    actions.push_back({"Go to " + podcast.title, 'g', [a, podcast] { a->push(std::make_unique<PodcastScreen>(*a, podcast)); }});
  }
  app.push(std::make_unique<MenuScreen>(app, ep.title, std::move(actions)));
}

// --- Subscriptions (Podcasts tab) ---

namespace {
constexpr int kFirstSub = 3;  // rows: Find, Downloads, heading, then the shows
constexpr int kDownloadsRow = 1;

// "12 episodes, 340 MB" or "Downloading 2 of 5, 45%".
std::string downloads_summary(App& app) {
  const auto list = app.downloads().list();
  int done = 0, pending = 0;
  const Download* active = nullptr;
  for (const auto& d : list) {
    if (d.done()) ++done;
    if (d.status == Download::Status::Queued || d.status == Download::Status::Active) ++pending;
    if (d.status == Download::Status::Active) active = &d;
  }
  if (pending > 0) {
    std::string s = "Downloading " + std::to_string(pending) + (pending == 1 ? " episode" : " episodes");
    if (active && active->fraction() >= 0) s += ", " + std::to_string(static_cast<int>(active->fraction() * 100)) + "%";
    return s;
  }
  if (done == 0) return "Save episodes to listen offline";
  return std::to_string(done) + (done == 1 ? " episode, " : " episodes, ") + format_bytes(app.downloads().used_bytes());
}

// Reads a show's saved feed (for the menus of the Podcasts tab).
std::vector<Episode> cached_episodes(App& app, const Podcast& p) {
  std::string xml, error;
  Feed feed;
  if (!app.state().read_feed_cache(p.feed_url, xml) || !parse_feed(xml, p.feed_url, feed, error)) return {};
  return feed.episodes;
}
}

void SubscriptionsScreen::build(lv_obj_t* root) {
  header_ = Header::tabs(app_, root, kTabPodcasts);
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH);
  make_footer(app_, root, "Enter Open|Tab More|D Remove|Z/C Tabs");
  seen_generation_ = app_.downloads().generation();
  refresh();
}

void SubscriptionsScreen::tick_downloads() {
  header_->tick();
  const uint32_t now = platform::tick_ms();
  if (now < next_check_ms_) return;
  next_check_ms_ = now + 400;
  const unsigned g = app_.downloads().generation();
  if (g == seen_generation_) return;
  seen_generation_ = g;
  Row dl{"Downloads", downloads_summary(app_)};
  dl.icon = LV_SYMBOL_DOWNLOAD;
  list_->update_row(kDownloadsRow, dl);
}

void SubscriptionsScreen::refresh() {
  const auto& subs = app_.state().subscriptions();
  std::vector<Row> rows;
  Row find{"Find a podcast", "Search by name or paste a feed address"};
  find.icon = LV_SYMBOL_PLUS;
  rows.push_back(find);
  Row dl{"Downloads", downloads_summary(app_)};
  dl.icon = LV_SYMBOL_DOWNLOAD;
  rows.push_back(dl);
  rows.push_back(section_row(subs.empty() ? "NO SHOWS YET: FIND ONE ABOVE" : "YOUR SHOWS"));
  for (const auto& p : subs) {
    Row r{p.title.empty() ? p.feed_url : p.title, p.author.empty() ? " " : p.author};
    r.tile = r.title;
    r.right = p.auto_download ? LV_SYMBOL_DOWNLOAD "  " LV_SYMBOL_RIGHT : LV_SYMBOL_RIGHT;
    rows.push_back(r);
  }
  const int keep = list_->selected() < 0 ? (subs.empty() ? 0 : kFirstSub) : list_->selected();
  list_->set_rows(rows, keep);
}

int SubscriptionsScreen::sub_index() const {
  const int i = list_->selected() - kFirstSub;
  return i >= 0 && i < static_cast<int>(app_.state().subscriptions().size()) ? i : -1;
}

void SubscriptionsScreen::remove(int i) {
  const auto& subs = app_.state().subscriptions();
  if (i < 0 || i >= static_cast<int>(subs.size())) return;
  const std::string title = subs[i].title;
  app_.state().unsubscribe(subs[i].feed_url);
  app_.save_state();
  confirm_delete_ = -1;
  app_.toast("Removed " + title);
  refresh();
}

bool SubscriptionsScreen::key(const ui::KeyEvent& e) {
  const int before = list_->selected();
  if (list_->key(e)) {
    if (list_->selected() != before) confirm_delete_ = -1;
    return true;
  }
  const int i = sub_index();
  const auto& subs = app_.state().subscriptions();
  if (e.key == ui::Key::Enter) {
    if (i >= 0) {
      app_.push(std::make_unique<PodcastScreen>(app_, subs[i]));
    } else if (list_->selected() == kDownloadsRow) {
      app_.push(std::make_unique<DownloadsScreen>(app_));
    } else {
      app_.push(std::make_unique<SearchScreen>(app_));
    }
    return true;
  }
  if (i < 0) return false;
  if (e.key == ui::Key::Tab) {
    const Podcast pod = subs[i];
    App* a = &app_;
    std::vector<MenuAction> actions = {
        {"Open episodes", 0, [a, pod] { a->push(std::make_unique<PodcastScreen>(*a, pod)); }},
        {"Download episodes...", 'a', [a, pod] {
           const auto eps = cached_episodes(*a, pod);
           if (eps.empty()) {
             a->toast("Open the show once first, to load its episodes", true);
             return;
           }
           open_show_download_menu(*a, pod, eps);
         }},
        {"Check for new episodes", 'r', [a] { a->refresh_feeds(true); }},
        {"Unsubscribe", 'd', [this, i] { remove(i); }},
    };
    app_.push(std::make_unique<MenuScreen>(app_, pod.title, std::move(actions)));
    return true;
  }
  if (e.key == ui::Key::Char && (e.ch == 'd' || e.ch == 'D')) {
    if (confirm_delete_ != i) {
      confirm_delete_ = i;
      app_.toast("Press D again to remove " + subs[i].title);
      return true;
    }
    remove(i);
    return true;
  }
  return false;
}

// --- Search ---

void SearchScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, "Find a podcast");
  field_ = std::make_unique<TextField>(app_, root, 6, kHeaderH + 4, kScreenW - 12, "Name, topic or link");
  const int top = kHeaderH + 30;
  list_ = std::make_unique<ListView>(app_, root, top, kScreenH - top - kFooterH);
  footer_ = make_footer(app_, root, "");
  if (!initial_.empty()) {
    field_->set_value(initial_);
    focus_field(false);
    run_search();
    return;
  }
  show_start();
  focus_field(true);
}

void SearchScreen::show_start() {
  results_.clear();
  Row lang{"Learn a language", "Lessons and slow news, by language"};
  lang.icon = LV_SYMBOL_AUDIO;
  lang.right = LV_SYMBOL_RIGHT;
  Row tip{"Found a show on YouTube?", "Type its name: most also have a podcast"};
  tip.icon = LV_SYMBOL_EYE_OPEN;
  list_->set_rows({lang, tip}, 0);
}

void SearchScreen::focus_field(bool on) {
  field_->set_focus(on);
  set_footer(app_, footer_, on ? "Enter Search|Esc Back" : "Enter Open|S Subscribe|Tab Edit|Esc Back");
  if (on && list_->size() > 0) {
    set_footer(app_, footer_, results_.empty() ? "Enter Search|" LV_SYMBOL_DOWN " Browse|Esc Back"
                                               : "Enter Search|" LV_SYMBOL_DOWN " Results|Esc Back");
  }
  if (!on && results_.empty()) set_footer(app_, footer_, "Enter Open|Tab Type|Esc Back");
}

void SearchScreen::tick() {
  header_->tick();
  field_->tick();
}

void SearchScreen::show_results() {
  std::vector<Row> rows;
  for (const auto& p : results_) {
    Row r{p.title, p.author.empty() ? p.genre : p.author};
    r.tile = p.title;
    if (app_.state().is_subscribed(p.feed_url)) {
      r.right = LV_SYMBOL_OK;
      r.right_color = color::kOk;
    }
    rows.push_back(r);
  }
  list_->set_rows(rows, std::max(0, list_->selected()));
}

void SearchScreen::run_search() {
  const std::string term = trim(field_->value());
  if (term.empty() || busy_) return;
  switch (classify_link(term)) {
    case LinkKind::YouTube:
      results_.clear();
      list_->set_message(
          "YouTube links can't be downloaded.\nType the show's name instead:\nmost YouTube shows are podcasts too.");
      return;
    case LinkKind::Spotify:
      results_.clear();
      list_->set_message("Spotify links can't be opened.\nType the show's name instead.");
      return;
    case LinkKind::ApplePodcasts: {
      busy_ = true;
      list_->set_message("Looking up the show...");
      Http* http = &app_.http();
      const std::string id = apple_podcast_id(term);
      async([this, http, id]() -> std::function<void()> {
        auto found = std::make_shared<Podcast>();
        std::string error;
        const bool ok = lookup_apple_podcast(*http, id, *found, error);
        return [this, ok, error, found] {
          busy_ = false;
          if (!ok) {
            list_->set_message(error);
            return;
          }
          results_ = {*found};
          show_results();
          list_->select(0);
          focus_field(false);
          app_.push(std::make_unique<PodcastScreen>(app_, *found));
        };
      });
      return;
    }
    case LinkKind::Feed: {
      // A feed address opens the podcast directly.
      Podcast p;
      p.feed_url = term;
      app_.push(std::make_unique<PodcastScreen>(app_, p));
      return;
    }
    case LinkKind::None: break;
  }
  busy_ = true;
  list_->set_message("Searching...");
  Http* http = &app_.http();
  async([this, http, term]() -> std::function<void()> {
    auto results = std::make_shared<std::vector<Podcast>>();
    std::string error;
    const bool ok = search_podcasts(*http, term, *results, error);
    return [this, ok, error, results] {
      busy_ = false;
      if (!ok) {
        list_->set_message(error);
        return;
      }
      results_ = *results;
      if (results_.empty()) {
        list_->set_message("Nothing found. Try another word.");
        return;
      }
      show_results();
      list_->select(0);
      focus_field(false);
    };
  });
}

bool SearchScreen::key(const ui::KeyEvent& e) {
  if (field_->focused()) {
    if (e.key == ui::Key::Enter) {
      run_search();
      return true;
    }
    if (e.key == ui::Key::Down && list_->size() > 0) {
      focus_field(false);
      return true;
    }
    if (field_->key(e)) return true;
    if (e.key == ui::Key::Backspace) return true;  // empty box: stay
    return false;
  }
  if (e.key == ui::Key::Up && list_->selected() == 0) {
    focus_field(true);
    return true;
  }
  if (list_->key(e)) return true;
  if (e.key == ui::Key::Tab || e.key == ui::Key::Backspace) {
    focus_field(true);
    return true;
  }
  const int i = list_->selected();
  const bool on_result = i >= 0 && i < static_cast<int>(results_.size());
  if (e.key == ui::Key::Char && (e.ch == 's' || e.ch == 'S') && on_result) {
    const Podcast& p = results_[i];
    if (app_.state().is_subscribed(p.feed_url)) {
      app_.state().unsubscribe(p.feed_url);
      app_.toast("Unsubscribed");
    } else {
      app_.state().subscribe(p);
      app_.toast("Subscribed to " + p.title);
    }
    app_.save_state();
    show_results();
    return true;
  }
  if (e.key == ui::Key::Char) {  // typing starts a new search
    focus_field(true);
    field_->key(e);
    return true;
  }
  if (e.key == ui::Key::Enter) {
    if (on_result) {
      app_.push(std::make_unique<PodcastScreen>(app_, results_[i]));
    } else if (results_.empty() && i == 0) {
      app_.push(std::make_unique<TopicsScreen>(app_));
    } else if (results_.empty() && i == 1) {
      app_.push(std::make_unique<InfoScreen>(
          app_, "Shows from YouTube",
          "PodShelf can't download YouTube videos or playlists: YouTube's terms don't allow apps to save "
          "its videos, so an app that did could not be in the Store.\n\n"
          "The good news: most shows on YouTube, and nearly all language-learning shows, also publish the "
          "same episodes as a podcast. Type the show's or the channel's name here to find it, then press A "
          "on the show to download every episode.\n\n"
          "You can also paste an Apple Podcasts link or an RSS feed address."));
    }
    return true;
  }
  return false;
}

// --- Podcast (episode list) ---

void PodcastScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, podcast_.title.empty() ? "Podcast" : podcast_.title);
  // A strip under the header: who makes the show, and whether you follow it.
  constexpr int kStripH = 20;
  author_ = make_label(root, app_.fonts().small, color::kDim, podcast_.author);
  lv_obj_set_width(author_, 180);
  lv_label_set_long_mode(author_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(author_, 10, kHeaderH + 4);
  pill_ = lv_obj_create(root);
  make_plain(pill_);
  lv_obj_set_size(pill_, LV_SIZE_CONTENT, 16);
  lv_obj_set_style_pad_hor(pill_, 6, 0);
  lv_obj_set_style_radius(pill_, 8, 0);
  lv_obj_set_style_bg_opa(pill_, LV_OPA_COVER, 0);
  make_label(pill_, app_.fonts().small_bold, color::kBg, "");
  lv_obj_align(pill_, LV_ALIGN_TOP_RIGHT, -6, kHeaderH + 2);
  list_ = std::make_unique<ListView>(app_, root, kHeaderH + kStripH, kScreenH - kHeaderH - kStripH - kFooterH);
  footer_ = make_footer(app_, root, "");
  list_->set_message("Loading episodes...");
  std::string cached;
  if (app_.state().read_feed_cache(podcast_.feed_url, cached)) apply(cached, false);
  load();
}

void PodcastScreen::load() {
  Http* http = &app_.http();
  const std::string url = podcast_.feed_url;
  async([this, http, url]() -> std::function<void()> {
    const HttpResponse r = http->get(url);
    return [this, r] {
      if (!r.ok()) {
        if (!have_feed_) list_->set_message(describe_failure(r));
        else app_.toast("Offline: showing saved episodes", true);
        return;
      }
      apply(r.body, true);
    };
  });
}

void PodcastScreen::apply(const std::string& xml, bool from_network) {
  Feed feed;
  std::string error;
  if (!parse_feed(xml, podcast_.feed_url, feed, error)) {
    if (!have_feed_) list_->set_message(error);
    return;
  }
  feed_ = std::move(feed);
  have_feed_ = true;
  if (podcast_.title.empty() || from_network) {
    if (!feed_.podcast.title.empty()) podcast_.title = feed_.podcast.title;
    if (!feed_.podcast.author.empty()) podcast_.author = feed_.podcast.author;
    if (!feed_.podcast.artwork_url.empty()) podcast_.artwork_url = feed_.podcast.artwork_url;
    header_->set_title(podcast_.title);
    lv_label_set_text(author_, podcast_.author.c_str());
  }
  if (from_network) {
    app_.state().write_feed_cache(podcast_.feed_url, xml);
    if (app_.state().is_subscribed(podcast_.feed_url)) {
      app_.state().update_subscription(podcast_);
      app_.save_state();
    }
  }
  show();
}

namespace {
// What each download looks like now, to spot the rows that need drawing again.
std::unordered_map<std::string, std::string> download_keys(App& app) {
  std::unordered_map<std::string, std::string> keys;
  for (const auto& d : app.downloads().list()) {
    keys[d.guid] = std::to_string(static_cast<int>(d.status)) + ":" + std::to_string(d.bytes);
  }
  return keys;
}
}  // namespace

void PodcastScreen::show() {
  const bool subscribed = app_.state().is_subscribed(podcast_.feed_url);
  lv_obj_t* pill_label = lv_obj_get_child(pill_, 0);
  lv_label_set_text(pill_label, subscribed ? LV_SYMBOL_OK " Subscribed" : LV_SYMBOL_PLUS " Subscribe  (S)");
  lv_obj_center(pill_label);
  lv_obj_set_style_bg_color(pill_, rgb(subscribed ? color::kSelected : color::kAccent), 0);
  lv_obj_set_style_text_color(pill_label, rgb(subscribed ? color::kOk : color::kBg), 0);
  set_footer(app_, footer_, "Enter Play|D Download|A Whole show|Tab More");
  if (!have_feed_) return;
  if (feed_.episodes.empty()) {
    list_->set_message("This feed has no episodes.");
    return;
  }
  std::vector<Row> rows;
  const size_t n = std::min<size_t>(feed_.episodes.size(), 400);
  const auto state = download_keys(app_);
  badges_.assign(n, "");
  for (size_t i = 0; i < n; ++i) {
    rows.push_back(episode_row(i));
    auto it = state.find(feed_.episodes[i].guid);
    if (it != state.end()) badges_[i] = it->second;
  }
  seen_generation_ = app_.downloads().generation();
  list_->set_rows(rows, std::max(0, list_->selected()));
}

Row PodcastScreen::episode_row(size_t i) const {
  const Episode& ep = feed_.episodes[i];
  const EpisodeProgress p = app_.state().progress(ep.guid);
  const double dur = ep.duration > 0 ? ep.duration : p.duration;
  Row r;
  r.title = ep.title;
  std::string sub = format_date(ep.published);
  std::vector<std::string> right;
  if (p.played) {
    r.dim = true;
    r.right = LV_SYMBOL_OK;
    r.right_color = color::kOk;
  } else if (p.position > 5 && dur > 0) {
    r.progress = p.position / dur;
    const std::string left = format_length(dur - p.position);
    if (!left.empty()) sub += (sub.empty() ? "" : "  ·  ") + left + " left";
  } else if (dur > 0) {
    sub += (sub.empty() ? "" : "  ·  ") + format_length(dur);
  }
  uint32_t badge_color = color::kDim;
  const std::string badge = download_badge(app_, ep.guid, badge_color);
  if (!badge.empty()) {
    r.right = p.played ? badge + " " LV_SYMBOL_OK : badge;
    r.right_color = badge_color;
  }
  if (app_.now().active && app_.now().item.id == ep.guid) {
    r.right = LV_SYMBOL_VOLUME_MAX;
    r.right_color = color::kAccent;
  }
  r.subtitle = sub.empty() ? " " : sub;
  return r;
}

void PodcastScreen::tick() {
  header_->tick();
  // Redraw the rows whose download moved on, a few times a second at most.
  const uint32_t now = platform::tick_ms();
  if (!have_feed_ || now < next_check_ms_) return;
  next_check_ms_ = now + 300;
  const unsigned g = app_.downloads().generation();
  if (g == seen_generation_) return;
  seen_generation_ = g;
  const auto state = download_keys(app_);
  const size_t n = std::min<size_t>(feed_.episodes.size(), static_cast<size_t>(list_->size()));
  badges_.resize(n);
  for (size_t i = 0; i < n; ++i) {
    // Only rows with a download (or that just lost one) change.
    auto it = state.find(feed_.episodes[i].guid);
    const std::string key = it == state.end() ? std::string() : it->second;
    if (key == badges_[i]) continue;
    badges_[i] = key;
    list_->update_row(static_cast<int>(i), episode_row(i));
  }
}

bool PodcastScreen::key(const ui::KeyEvent& e) {
  if (list_->key(e)) {
    confirm_.clear();
    return true;
  }
  if (e.key == ui::Key::Char && (e.ch == 's' || e.ch == 'S')) {
    if (app_.state().is_subscribed(podcast_.feed_url)) {
      app_.state().unsubscribe(podcast_.feed_url);
      app_.toast("Unsubscribed");
    } else {
      app_.state().subscribe(podcast_);
      app_.toast("Subscribed to " + podcast_.title);
    }
    app_.save_state();
    show();
    return true;
  }
  const int i = list_->selected();
  if (!have_feed_ || i < 0 || i >= static_cast<int>(feed_.episodes.size())) return false;
  const Episode& ep = feed_.episodes[i];
  if (e.key == ui::Key::Enter) {
    app_.play_podcast(podcast_, ep);
    return true;
  }
  if (e.key == ui::Key::Char && (e.ch == 'm' || e.ch == 'M')) {
    const bool played = !app_.state().progress(ep.guid).played;
    app_.state().set_played(ep.guid, played);
    app_.save_state();
    app_.toast(played ? "Marked as played" : "Marked as new");
    show();
    return true;
  }
  if (e.key == ui::Key::Char && (e.ch == 'i' || e.ch == 'I')) {
    open_episode_notes(app_, podcast_, ep);
    return true;
  }
  if (e.key == ui::Key::Char && (e.ch == 'd' || e.ch == 'D')) {
    toggle_download(app_, podcast_, ep, confirm_);
    return true;
  }
  if (e.key == ui::Key::Char && (e.ch == 'a' || e.ch == 'A')) {
    open_show_download_menu(app_, podcast_, feed_.episodes);
    return true;
  }
  if (e.key == ui::Key::Tab) {
    open_episode_menu(app_, podcast_, ep, false, [this] { show(); });
    return true;
  }
  return false;
}

}  // namespace podshelf::app
