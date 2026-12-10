#include <algorithm>
#include <memory>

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
  actions.push_back({"Show notes", 'i', [a, podcast, ep] { open_episode_notes(*a, podcast, ep); }});
  if (show_podcast) {
    actions.push_back({"Go to " + podcast.title, 'g', [a, podcast] { a->push(std::make_unique<PodcastScreen>(*a, podcast)); }});
  }
  app.push(std::make_unique<MenuScreen>(app, ep.title, std::move(actions)));
}

// --- Subscriptions (Podcasts tab) ---

namespace {
constexpr int kFirstSub = 2;  // rows: Find, heading, then the shows
}

void SubscriptionsScreen::build(lv_obj_t* root) {
  header_ = Header::tabs(app_, root, kTabPodcasts);
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH);
  make_footer(app_, root, "Enter Open|Tab More|D Remove|Z/C Tabs");
  refresh();
}

void SubscriptionsScreen::refresh() {
  const auto& subs = app_.state().subscriptions();
  std::vector<Row> rows;
  Row find{"Find a podcast", "Search by name or paste a feed address"};
  find.icon = LV_SYMBOL_PLUS;
  rows.push_back(find);
  rows.push_back(section_row(subs.empty() ? "NO SHOWS YET: FIND ONE ABOVE" : "YOUR SHOWS"));
  for (const auto& p : subs) {
    Row r{p.title.empty() ? p.feed_url : p.title, p.author.empty() ? " " : p.author};
    r.tile = r.title;
    r.right = LV_SYMBOL_RIGHT;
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
  field_ = std::make_unique<TextField>(app_, root, 6, kHeaderH + 4, kScreenW - 12, "Name, topic or feed address");
  const int top = kHeaderH + 30;
  list_ = std::make_unique<ListView>(app_, root, top, kScreenH - top - kFooterH);
  list_->set_message("Type a name or topic, then press Enter.\nA feed address (https://...) opens directly.");
  footer_ = make_footer(app_, root, "");
  focus_field(true);
}

void SearchScreen::focus_field(bool on) {
  field_->set_focus(on);
  set_footer(app_, footer_, on ? "Enter Search|Esc Back" : "Enter Open|S Subscribe|Tab Edit|Esc Back");
  if (on && list_->size() > 0) set_footer(app_, footer_, "Enter Search|" LV_SYMBOL_DOWN " Results|Esc Back");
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
  // A feed address opens the podcast directly.
  if (starts_with(to_lower(term), "http://") || starts_with(to_lower(term), "https://")) {
    Podcast p;
    p.feed_url = term;
    app_.push(std::make_unique<PodcastScreen>(app_, p));
    return;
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
    if (on_result) app_.push(std::make_unique<PodcastScreen>(app_, results_[i]));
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

void PodcastScreen::show() {
  const bool subscribed = app_.state().is_subscribed(podcast_.feed_url);
  lv_obj_t* pill_label = lv_obj_get_child(pill_, 0);
  lv_label_set_text(pill_label, subscribed ? LV_SYMBOL_OK " Subscribed" : LV_SYMBOL_PLUS " Subscribe  (S)");
  lv_obj_center(pill_label);
  lv_obj_set_style_bg_color(pill_, rgb(subscribed ? color::kSelected : color::kAccent), 0);
  lv_obj_set_style_text_color(pill_label, rgb(subscribed ? color::kOk : color::kBg), 0);
  set_footer(app_, footer_, subscribed ? "Enter Play|Tab More|M Played|S Unsubscribe"
                                       : "Enter Play|Tab More|S Subscribe|Esc Back");
  if (!have_feed_) return;
  if (feed_.episodes.empty()) {
    list_->set_message("This feed has no episodes.");
    return;
  }
  std::vector<Row> rows;
  const size_t n = std::min<size_t>(feed_.episodes.size(), 400);
  for (size_t i = 0; i < n; ++i) {
    const Episode& ep = feed_.episodes[i];
    const EpisodeProgress p = app_.state().progress(ep.guid);
    const double dur = ep.duration > 0 ? ep.duration : p.duration;
    Row r;
    r.title = ep.title;
    std::string sub = format_date(ep.published);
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
    if (app_.now().active && app_.now().item.id == ep.guid) {
      r.right = LV_SYMBOL_VOLUME_MAX;
      r.right_color = color::kAccent;
    }
    r.subtitle = sub.empty() ? " " : sub;
    rows.push_back(r);
  }
  list_->set_rows(rows, std::max(0, list_->selected()));
}

bool PodcastScreen::key(const ui::KeyEvent& e) {
  if (list_->key(e)) return true;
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
  if (e.key == ui::Key::Tab) {
    open_episode_menu(app_, podcast_, ep, false, [this] { show(); });
    return true;
  }
  return false;
}

}  // namespace podshelf::app
