// The pages with posters (home, search, library, "similar"), the choice of source and a page of text.
#include <algorithm>

#include "ui/tabs.h"

namespace zerostream::ui {
namespace {

// Films and episodes that were not watched to the end, newest first, each show once.
media::Row continue_row(const App& app) {
  media::Row row{"Continue watching", {}};
  std::vector<std::string> shows;
  for (const auto& h : app.library->history()) {
    if (h.entry.kind == media::Kind::Live) continue;
    if (h.entry.kind == media::Kind::Episode) {
      const std::string show = h.entry.source + "|" + h.entry.series_id;
      if (std::find(shows.begin(), shows.end(), show) != shows.end()) continue;
      shows.push_back(show);  // a finished episode stays: the next one waits on its page
    } else if (h.finished()) {
      continue;
    }
    row.items.push_back(h.entry);
    if (row.items.size() >= 20) break;
  }
  return row;
}

// ---------- Home ----------

class HomeScreen : public TabScreen {
 public:
  explicit HomeScreen(App& app) : TabScreen(app, Tab::Home), view_(app, root_, 20) {
    view_.on_near_end = [this] { app_.load_more_home(); };
    if (app.home.source != app.source()->id()) app.load_home();
    fill();
    view_.select(app.home.row, app.home.column);
  }

  void on_show() override { fill(); }

  void tick(uint32_t now) override {
    TabScreen::tick(now);
    if (revision_ != app_.home.revision) fill();
    view_.tick();
  }

 protected:
  void on_focus(bool page) override { view_.set_focused(page); }

  bool page_key(const KeyEvent& k) override {
    if (view_.handle_key(k)) {
      app_.home.row = view_.row();
      app_.home.column = view_.column();
      return true;
    }
    if (k.key == Key::Enter && view_.selected()) {
      open_entry(app_, *view_.selected());
      return true;
    }
    if (k.key == Key::Char && k.ch == 's') {
      app_.nav->push(make_sources_screen(app_));
      return true;
    }
    if (k.key == Key::Char && k.ch == 'r') {
      app_.load_home();
      return true;
    }
    return false;
  }

 private:
  void fill() {
    revision_ = app_.home.revision;
    std::vector<media::Row> rows;
    if (media::Row row = continue_row(app_); !row.items.empty()) rows.push_back(std::move(row));
    rows.insert(rows.end(), app_.home.rows.begin(), app_.home.rows.end());
    view_.set_note("s  " + app_.source()->name());
    const std::string& error = app_.home.error;
    view_.set_empty_text(app_.home.loading ? "Loading " + app_.source()->name() + "..."
                         : !error.empty()  ? error + "\nr  try again    s  other source"
                         : app_.source()->sections().empty() ? "This source has no home page.\nUse Search, or press s for another source."
                                                             : "Nothing here.\nr  try again    s  other source");
    view_.set_rows(std::move(rows));
  }

  RowsView view_;
  int revision_ = -1;
};

// ---------- Search ----------

class SearchScreen : public TabScreen {
 public:
  explicit SearchScreen(App& app)
      : TabScreen(app, Tab::Search), field_(root_, app.fonts, 5, 5, 310, ""), view_(app, root_, 44), ticket_(app.search_ticket) {
    set_field(true);
    view_.set_empty_text("Type a title and press Enter.\nAll " + count_text() + " searched together.");
  }
  ~SearchScreen() override { ++*ticket_; }

  bool wants_text() const override { return in_field_ && page_focused(); }

  void tick(uint32_t now) override {
    TabScreen::tick(now);
    view_.tick();
    if (due_ != 0 && static_cast<int32_t>(now - due_) >= 0) search();
  }

 protected:
  void on_focus(bool page) override {
    field_.set_focused(page && in_field_);
    view_.set_focused(page && !in_field_);
  }

  bool page_key(const KeyEvent& k) override {
    if (in_field_) {
      if (k.key == Key::Enter) {
        if (due_ != 0 || field_.text() != searched_) search();
        else if (!view_.rows().empty()) set_field(false);
        return true;
      }
      if (k.key == Key::Down) {
        if (!view_.rows().empty()) set_field(false);
        return true;
      }
      if (k.key == Key::Up || k.key == Key::Tab || k.key == Key::Esc) return false;
      // Searches by itself after a pause; asking every extension takes a while, so not after each letter.
      if (field_.handle_key(k)) due_ = field_.text().size() >= 3 ? app_.now + 1200 : 0;
      return true;
    }
    if (view_.handle_key(k)) return true;
    if (k.key == Key::Up || k.key == Key::Esc || (k.key == Key::Char && k.ch == '/')) {
      set_field(true);
      return true;
    }
    if (k.key == Key::Enter && view_.selected()) {
      open_entry(app_, *view_.selected());
      return true;
    }
    return false;
  }

 private:
  std::string count_text() const {
    const size_t n = app_.catalog->sources().size();
    return n == 1 ? "sources (1 now) are" : std::to_string(n) + " sources are";
  }

  void set_field(bool on) {
    in_field_ = on;
    field_.set_focused(on);
    view_.set_focused(!on);
  }

  void search() {
    due_ = 0;
    searched_ = field_.text();
    std::string q = searched_;
    while (!q.empty() && q.back() == ' ') q.pop_back();
    const int ticket = ++*ticket_;
    view_.set_rows({});
    view_.set_note("");
    if (q.empty()) return;
    // The chosen source first.
    auto sources = app_.catalog->sources();
    const std::string first = app_.source()->id();
    std::stable_partition(sources.begin(), sources.end(), [&](const auto& s) { return s->id() == first; });
    open_ = static_cast<int>(sources.size());
    failed_.clear();
    view_.set_empty_text("Searching...");
    show_open();
    for (const auto& s : sources) {
      auto now = ticket_;
      app_.bulk->run(
          alive_,
          [s, q, ticket, now] {
            if (*now != ticket) return media::Result<std::vector<media::Entry>>::of({});
            return s->search(q);
          },
          [this, s, q, ticket](media::Result<std::vector<media::Entry>> r) {
            if (*ticket_ != ticket) return;
            --open_;
            if (!r.ok()) {
              log::warn("search in %s: %s", s->name().c_str(), r.error.message.c_str());
              failed_ += (failed_.empty() ? "" : ", ") + s->name();
            } else if (!r.value.empty()) {
              auto rows = view_.rows();
              rows.push_back({s->name() + " (" + std::to_string(r.value.size()) + ")", std::move(r.value)});
              view_.set_rows(std::move(rows));
            }
            if (open_ == 0) view_.set_empty_text("Nothing found for \"" + q + "\"" + (failed_.empty() ? "" : "\nNo answer from " + failed_));
            show_open();
          });
    }
  }

  void show_open() { view_.set_note(open_ > 0 ? std::to_string(open_) + " to go" : failed_.empty() ? "" : "No answer: " + failed_); }

  TextField field_;
  RowsView view_;
  std::shared_ptr<std::atomic<int>> ticket_;
  std::string searched_, failed_;
  int open_ = 0;
  uint32_t due_ = 0;
  bool in_field_ = true;
};

// ---------- Library ----------

class LibraryScreen : public TabScreen {
 public:
  explicit LibraryScreen(App& app) : TabScreen(app, Tab::Library), view_(app, root_, 20) {
    view_.set_empty_text("Nothing here yet.\nPress h on a title to keep it.");
    fill();
  }
  void on_show() override { fill(); }
  void tick(uint32_t now) override {
    TabScreen::tick(now);
    view_.tick();
  }

 protected:
  void on_focus(bool page) override { view_.set_focused(page); }

  bool page_key(const KeyEvent& k) override {
    const media::Entry* e = view_.selected();
    if (k.key == Key::Enter && e) {
      open_entry(app_, *e);
      return true;
    }
    if (e && (k.key == Key::Delete || k.key == Key::Backspace || (k.key == Key::Char && k.ch == 'd'))) {
      const std::string row = view_.rows()[static_cast<size_t>(view_.row())].name;
      if (row == kFilms || row == kShows || row == kLive) app_.toggle_favorite(*e);
      else app_.library->remove_history(e->key());
      fill();
      return true;
    }
    if (!view_.handle_key(k)) return false;
    if (k.key == Key::Char) fill();
    return true;
  }

 private:
  static constexpr const char* kFilms = "My films";
  static constexpr const char* kShows = "My series";
  static constexpr const char* kLive = "My channels";

  void fill() {
    std::vector<media::Row> rows;
    auto add = [&rows](media::Row r) {
      if (!r.items.empty()) rows.push_back(std::move(r));
    };
    add(continue_row(app_));
    for (const auto& [kind, name] : {std::pair{media::Kind::Series, kShows}, {media::Kind::Movie, kFilms}, {media::Kind::Live, kLive}}) {
      media::Row r{name, {}};
      for (const auto& e : app_.library->favorites()) if (e.kind == kind) r.items.push_back(e);
      add(std::move(r));
    }
    media::Row seen{"Watched", {}};
    for (const auto& h : app_.library->history()) if (h.finished() || h.entry.kind == media::Kind::Live) seen.items.push_back(h.entry);
    add(std::move(seen));
    view_.set_note(rows.empty() ? "" : "d  remove");
    view_.set_rows(std::move(rows));
  }

  RowsView view_;
};

// ---------- A few rows on a page of their own ("Similar") ----------

class RowsScreen : public Screen {
 public:
  RowsScreen(App& app, const std::string& title, std::vector<media::Row> rows) : Screen(app), header_(root_, app.fonts, title), view_(app, root_, 20) {
    view_.set_rows(std::move(rows));
  }
  void tick(uint32_t) override { view_.tick(); }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) app_.nav->pop();
    else if (k.key == Key::Enter && view_.selected()) open_entry(app_, *view_.selected());
    else return view_.handle_key(k);
    return true;
  }

 private:
  Header header_;
  RowsView view_;
};

// ---------- Which source ----------

class SourcesScreen : public Screen {
 public:
  explicit SourcesScreen(App& app) : Screen(app), header_(root_, app.fonts, "Source"), list_(root_, app.fonts, 2, 20, 316, 150) {
    header_.set_hint("Enter choose");
    std::vector<ListView::Row> rows;
    int at = 0;
    for (const auto& s : app.catalog->sources()) {
      const bool on = s->id() == app.source()->id();
      if (on) at = static_cast<int>(rows.size());
      rows.push_back({s->name(), (on ? "\xE2\x9C\x93  " : "") + s->language() + (s->sections().empty() ? "  search only" : ""), false});
    }
    rows.push_back({"+ Get more from a repository", "", true});
    list_.set_rows(std::move(rows));
    list_.select(at);
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key != Key::Enter) return list_.handle_key(k);
    const auto& sources = app_.catalog->sources();
    const size_t i = static_cast<size_t>(list_.selected());
    if (i < sources.size()) {
      app_.use_source(sources[i]->id());
      app_.nav->reset(make_home_screen(app_));
    } else {
      app_.nav->reset(make_extensions_screen(app_));
    }
    return true;
  }

 private:
  Header header_;
  ListView list_;
};

// ---------- Text ----------

class TextScreen : public Screen {
 public:
  TextScreen(App& app, const std::string& title, const std::string& text) : Screen(app), header_(root_, app.fonts, title) {
    box_ = lv_obj_create(root_);
    lv_obj_remove_style_all(box_);
    lv_obj_set_pos(box_, 0, 20);
    lv_obj_set_size(box_, 320, 150);
    lv_obj_t* l = make_label(box_, app.fonts.normal, color::kText, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, 304);
    lv_obj_set_pos(l, 8, 4);
    lv_obj_update_layout(box_);
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc || k.key == Key::Enter) app_.nav->pop();
    else if (k.key == Key::Down || k.key == Key::PageDown || k.key == Key::Right) scroll(k.key == Key::Down ? 34 : 130);
    else if (k.key == Key::Up || k.key == Key::PageUp || k.key == Key::Left) scroll(k.key == Key::Up ? -34 : -130);
    return true;
  }

 private:
  void scroll(int by) {
    const int32_t end = lv_obj_get_scroll_y(box_) + std::max<int32_t>(0, lv_obj_get_scroll_bottom(box_));
    lv_obj_scroll_to_y(box_, std::clamp<int32_t>(lv_obj_get_scroll_y(box_) + by, 0, end), LV_ANIM_OFF);
  }
  Header header_;
  lv_obj_t* box_;
};

}  // namespace

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }
std::unique_ptr<Screen> make_search_screen(App& app) { return std::make_unique<SearchScreen>(app); }
std::unique_ptr<Screen> make_library_screen(App& app) { return std::make_unique<LibraryScreen>(app); }
std::unique_ptr<Screen> make_sources_screen(App& app) { return std::make_unique<SourcesScreen>(app); }
std::unique_ptr<Screen> make_rows_screen(App& app, const std::string& title, std::vector<media::Row> rows) {
  return std::make_unique<RowsScreen>(app, title, std::move(rows));
}
std::unique_ptr<Screen> make_text_screen(App& app, const std::string& title, const std::string& text) {
  return std::make_unique<TextScreen>(app, title, text);
}

}  // namespace zerostream::ui
