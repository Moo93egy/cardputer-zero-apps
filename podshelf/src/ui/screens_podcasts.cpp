#include <algorithm>
#include <memory>

#include "core/rss.h"
#include "core/search.h"
#include "core/text.h"
#include "ui/screens.h"
#include "ui/theme.h"

namespace podshelf::app {

// --- Subscriptions ---

void SubscriptionsScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, "Podcasts");
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH);
  make_footer(app_, root, "Enter Open   Tab Find   D Remove   Esc Back");
  refresh();
}

void SubscriptionsScreen::refresh() {
  const auto& subs = app_.state().subscriptions();
  if (subs.empty()) {
    list_->set_message("No podcasts yet.\nPress Tab to find some.");
    return;
  }
  std::vector<Row> rows;
  for (const auto& p : subs) rows.push_back(Row{p.title.empty() ? p.feed_url : p.title, p.author});
  list_->set_rows(rows, std::max(0, list_->selected()));
}

bool SubscriptionsScreen::key(const ui::KeyEvent& e) {
  const int before = list_->selected();
  if (list_->key(e)) {
    if (list_->selected() != before) confirm_delete_ = -1;
    return true;
  }
  if (e.key == ui::Key::Tab) {
    app_.push(std::make_unique<SearchScreen>(app_));
    return true;
  }
  const int i = list_->selected();
  const auto& subs = app_.state().subscriptions();
  if (i < 0 || i >= static_cast<int>(subs.size())) return false;
  if (e.key == ui::Key::Enter) {
    app_.push(std::make_unique<PodcastScreen>(app_, subs[i]));
    return true;
  }
  if (e.key == ui::Key::Char && (e.ch == 'd' || e.ch == 'D')) {
    if (confirm_delete_ != i) {
      confirm_delete_ = i;
      app_.toast("Press D again to remove " + subs[i].title);
      return true;
    }
    const std::string title = subs[i].title;
    app_.state().unsubscribe(subs[i].feed_url);
    app_.save_state();
    confirm_delete_ = -1;
    app_.toast("Removed " + title);
    refresh();
    return true;
  }
  return false;
}

// --- Search ---

void SearchScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, "Find podcasts");
  field_ = std::make_unique<TextField>(app_, root, 6, kHeaderH + 4, kScreenW - 12, "Name, topic or feed address");
  field_->set_focus(true);
  const int top = kHeaderH + 30;
  list_ = std::make_unique<ListView>(app_, root, top, kScreenH - top - kFooterH);
  list_->set_message("Type a name and press Enter.");
  make_footer(app_, root, "Enter Search or Open   Up Edit search   Esc Back");
}

void SearchScreen::tick() {
  header_->tick();
  field_->tick();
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
        list_->set_message("Nothing found.");
        return;
      }
      std::vector<Row> rows;
      for (const auto& p : results_) {
        Row r{p.title, p.author.empty() ? p.genre : p.author};
        if (app_.state().is_subscribed(p.feed_url)) {
          r.right = LV_SYMBOL_OK;
          r.right_color = color::kOk;
        }
        rows.push_back(r);
      }
      list_->set_rows(rows);
      field_->set_focus(false);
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
      field_->set_focus(false);
      return true;
    }
    if (field_->key(e)) return true;
    if (e.key == ui::Key::Backspace) return true;  // empty box: stay
    return false;
  }
  if (e.key == ui::Key::Up && list_->selected() == 0) {
    field_->set_focus(true);
    return true;
  }
  if (list_->key(e)) return true;
  if (e.key == ui::Key::Tab || e.key == ui::Key::Backspace) {
    field_->set_focus(true);
    return true;
  }
  if (e.key == ui::Key::Char) {  // typing starts a new search
    field_->set_focus(true);
    field_->key(e);
    return true;
  }
  if (e.key == ui::Key::Enter) {
    const int i = list_->selected();
    if (i >= 0 && i < static_cast<int>(results_.size())) {
      app_.push(std::make_unique<PodcastScreen>(app_, results_[i]));
    }
    return true;
  }
  return false;
}

// --- Podcast (episode list) ---

void PodcastScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, podcast_.title.empty() ? "Podcast" : podcast_.title);
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH);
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
  lv_label_set_text(footer_, subscribed ? "Enter Play   M Played   I Notes   S Unsubscribe"
                                        : "Enter Play   I Notes   S Subscribe   Esc Back");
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
    std::string text = ep.title + "\n" + format_date(ep.published);
    if (ep.duration > 0) text += "  ·  " + format_length(ep.duration);
    text += "\n\n" + ep.description;
    const Podcast pod = podcast_;
    const Episode episode = ep;
    App* app = &app_;
    app_.push(std::make_unique<InfoScreen>(app_, podcast_.title, text,
                                           [app, pod, episode] { app->play_podcast(pod, episode); }));
    return true;
  }
  return false;
}

}  // namespace podshelf::app
