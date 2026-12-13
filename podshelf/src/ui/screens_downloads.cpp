#include <algorithm>
#include <map>

#include "core/search.h"
#include "core/text.h"
#include "ui/screens.h"
#include "ui/theme.h"

namespace podshelf::app {

// --- Downloads ---

void DownloadsScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, "Downloads");
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH);
  footer_ = make_footer(app_, root, "Enter Play|D Delete|Tab More|Esc Back");
  refresh();
}

void DownloadsScreen::refresh() {
  items_ = app_.downloads().list();
  seen_generation_ = app_.downloads().generation();
  std::vector<Row> rows;
  row_item_.clear();
  auto add = [&](Row r, int item) {
    rows.push_back(std::move(r));
    row_item_.push_back(item);
  };

  int done = 0;
  for (const auto& d : items_) done += d.done() ? 1 : 0;
  const std::string space = format_bytes(app_.downloads().used_bytes()) + " USED  ·  " +
                            format_bytes(app_.downloads().free_bytes()) + " FREE";
  add(section_row(space), -1);

  if (items_.empty()) {
    list_->set_message(
        "No downloads yet.\n\nOn a show, press D to download an episode,\nor A to download the whole show.");
    row_item_.clear();
    return;
  }

  // Downloading and waiting first.
  bool heading = false;
  for (size_t i = 0; i < items_.size(); ++i) {
    const Download& d = items_[i];
    if (d.done()) continue;
    if (!heading) {
      add(section_row("DOWNLOADING"), -1);
      heading = true;
    }
    Row r;
    r.title = d.title;
    r.tile = d.show;
    uint32_t c = color::kDim;
    r.right = download_badge(app_, d.guid, c);
    r.right_color = c;
    if (d.status == Download::Status::Active) {
      r.progress = std::max(0.0, d.fraction());
      r.subtitle = format_bytes(d.bytes) + (d.total ? " of " + format_bytes(d.total) : "");
    } else if (d.status == Download::Status::Failed) {
      r.subtitle = d.error.empty() ? "Failed: press Enter to try again" : d.error + ": Enter tries again";
    } else {
      r.subtitle = d.show;
    }
    add(r, static_cast<int>(i));
  }

  // Finished downloads by show, shows in A-Z order, newest episode first.
  std::map<std::string, std::vector<int>> by_show;
  for (size_t i = 0; i < items_.size(); ++i) {
    if (items_[i].done()) by_show[to_lower(items_[i].show)].push_back(static_cast<int>(i));
  }
  for (const auto& [key, list] : by_show) {
    uint64_t bytes = 0;
    for (int i : list) bytes += items_[i].bytes;
    add(section_row(items_[list.front()].show + "  ·  " + format_bytes(bytes)), -1);
    for (int i : list) {
      const Download& d = items_[i];
      const EpisodeProgress p = app_.state().progress(d.guid);
      Row r;
      r.title = d.title;
      r.tile = d.show;
      std::string sub = format_date(d.published);
      const double dur = d.duration > 0 ? d.duration : p.duration;
      if (p.played) {
        r.dim = true;
        sub += (sub.empty() ? "" : "  ·  ") + std::string("played");
      } else if (p.position > 5 && dur > 0) {
        r.progress = p.position / dur;
        sub += (sub.empty() ? "" : "  ·  ") + format_length(dur - p.position) + " left";
      } else if (dur > 0) {
        sub += (sub.empty() ? "" : "  ·  ") + format_length(dur);
      }
      r.subtitle = sub.empty() ? " " : sub;
      r.right = format_bytes(d.bytes);
      if (app_.now().active && app_.now().item.id == d.guid) {
        r.right = LV_SYMBOL_VOLUME_MAX;
        r.right_color = color::kAccent;
      }
      add(r, i);
    }
  }
  (void)done;
  int keep = list_->selected();
  if (keep < 1) keep = 1;
  list_->set_rows(rows, std::min(keep, static_cast<int>(rows.size()) - 1));
}

const Download* DownloadsScreen::selected() const {
  const int row = list_->selected();
  if (row < 0 || row >= static_cast<int>(row_item_.size())) return nullptr;
  const int i = row_item_[row];
  return i >= 0 && i < static_cast<int>(items_.size()) ? &items_[i] : nullptr;
}

void DownloadsScreen::tick() {
  header_->tick();
  const uint32_t now = platform::tick_ms();
  if (now < next_check_ms_) return;
  next_check_ms_ = now + 400;
  if (app_.downloads().generation() == seen_generation_) return;
  // While only the running download moves on, update its row; otherwise rebuild the list.
  const auto fresh = app_.downloads().list();
  bool same = fresh.size() == items_.size();
  for (size_t i = 0; same && i < fresh.size(); ++i) {
    same = fresh[i].guid == items_[i].guid && fresh[i].status == items_[i].status;
  }
  if (!same) {
    refresh();
    return;
  }
  seen_generation_ = app_.downloads().generation();
  for (size_t row = 0; row < row_item_.size(); ++row) {
    const int i = row_item_[row];
    if (i < 0 || fresh[i].status != Download::Status::Active || fresh[i].bytes == items_[i].bytes) continue;
    items_[i] = fresh[i];
    Row r;
    r.title = fresh[i].title;
    r.tile = fresh[i].show;
    uint32_t c = color::kDim;
    r.right = download_badge(app_, fresh[i].guid, c);
    r.right_color = c;
    r.progress = std::max(0.0, fresh[i].fraction());
    r.subtitle = format_bytes(fresh[i].bytes) + (fresh[i].total ? " of " + format_bytes(fresh[i].total) : "");
    list_->update_row(static_cast<int>(row), r);
  }
}

bool DownloadsScreen::key(const ui::KeyEvent& e) {
  if (list_->key(e)) {
    confirm_.clear();
    return true;
  }
  const Download* d = selected();
  if (!d) return false;
  const Download item = *d;
  App* a = &app_;
  auto play = [a, item] { a->play_podcast(item.podcast(), item.episode()); };
  auto erase = [this, a, item] {
    a->downloads().remove(item.guid);
    a->toast(item.done() ? "Download deleted" : "Download cancelled");
    refresh();
  };
  if (e.key == ui::Key::Enter) {
    if (item.done()) {
      play();
    } else if (item.status == Download::Status::Failed) {
      app_.downloads().retry(item.guid);
      app_.toast("Trying again");
    } else {
      app_.toast("Still downloading. Press D to cancel.");
    }
    return true;
  }
  if (e.key == ui::Key::Char && (e.ch == 'd' || e.ch == 'D')) {
    if (item.done() && confirm_ != item.guid) {
      confirm_ = item.guid;
      app_.toast("Press D again to delete " + item.title);
      return true;
    }
    confirm_.clear();
    erase();
    return true;
  }
  if (e.key == ui::Key::Tab) {
    std::vector<MenuAction> actions;
    if (item.done()) {
      actions.push_back({"Play", 0, play});
      actions.push_back({"Delete this download", 'd', erase});
    } else if (item.status == Download::Status::Failed) {
      actions.push_back({"Try again", 0, [a, item] { a->downloads().retry(item.guid); }});
      actions.push_back({"Remove", 'd', erase});
    } else {
      actions.push_back({"Cancel this download", 'd', erase});
    }
    actions.push_back({"Delete all from this show", 'x', [this, a, item] {
                         const int n = a->downloads().remove_show(item.feed_url);
                         a->toast("Deleted " + std::to_string(n) + (n == 1 ? " download" : " downloads"));
                         refresh();
                       }});
    actions.push_back({"Delete all played", 'p', [this, a] {
                         int n = 0;
                         for (const auto& x : a->downloads().list()) {
                           if (x.done() && a->state().progress(x.guid).played) {
                             a->downloads().remove(x.guid);
                             ++n;
                           }
                         }
                         a->toast(n == 0 ? "No played downloads" : "Deleted " + std::to_string(n) + " played");
                         refresh();
                       }});
    if (app_.downloads().pending() > 0) {
      actions.push_back({"Cancel all downloads", 'c', [this, a] {
                           a->downloads().cancel_all();
                           a->toast("Downloads cancelled");
                           refresh();
                         }});
    }
    app_.push(std::make_unique<MenuScreen>(app_, item.title, std::move(actions)));
    return true;
  }
  return false;
}

// --- Topics ---

void TopicsScreen::build(lv_obj_t* root) {
  header_ = std::make_unique<Header>(app_, root, "Learn a language");
  list_ = std::make_unique<ListView>(app_, root, kHeaderH, kScreenH - kHeaderH - kFooterH);
  make_footer(app_, root, "Enter Search|Esc Back");
  std::vector<Row> rows;
  for (const auto& t : language_topics()) {
    Row r{t.label, ""};
    r.tile = t.label;
    r.right = LV_SYMBOL_RIGHT;
    rows.push_back(r);
  }
  list_->set_rows(rows, 0);
}

bool TopicsScreen::key(const ui::KeyEvent& e) {
  if (list_->key(e)) return true;
  if (e.key != ui::Key::Enter) return false;
  const int i = list_->selected();
  const auto& topics = language_topics();
  if (i < 0 || i >= static_cast<int>(topics.size())) return true;
  app_.push(std::make_unique<SearchScreen>(app_, topics[i].term));
  return true;
}

}  // namespace podshelf::app
