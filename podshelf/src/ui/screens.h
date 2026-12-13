#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/abs.h"
#include "core/models.h"
#include "ui/app.h"
#include "ui/widgets.h"

namespace podshelf::app {

// The Listen tab: Continue (or Now playing), new episodes from your shows, and shortcuts.
class HomeScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override;
  void resumed() override { load_new(); }
  int tab() const override { return kTabListen; }

  struct NewEpisode {
    Podcast podcast;
    Episode episode;
  };

 private:
  enum class Action { Continue, Episode, Podcasts, Search, Abs, Downloads };
  struct Entry {
    Action action;
    int episode = -1;  // index in new_
  };
  void refresh();
  void load_new();
  void episode_menu(int index);
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
  lv_obj_t* footer_ = nullptr;
  std::vector<Entry> entries_;
  std::vector<NewEpisode> new_;
  bool was_active_ = false;
  bool loaded_ = false;
  unsigned feeds_generation_ = 0;
  unsigned downloads_generation_ = 0;
  uint32_t next_check_ms_ = 0;
  std::string confirm_;
};

class SettingsScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override { header_->tick(); }
  void resumed() override { refresh(); }
  int tab() const override { return kTabSettings; }

 private:
  void refresh();
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
  std::vector<int> rows_what_;
};

// Scrolling text (episode notes, book description). Enter runs `on_enter` when given.
class InfoScreen : public Screen {
 public:
  InfoScreen(App& app, std::string title, std::string text, std::function<void()> on_enter = nullptr)
      : Screen(app), title_(std::move(title)), text_(std::move(text)), on_enter_(std::move(on_enter)) {}
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override { header_->tick(); }

 private:
  std::string title_, text_;
  std::function<void()> on_enter_;
  std::unique_ptr<Header> header_;
  lv_obj_t* box_ = nullptr;
};

// --- podcasts ---

// The menu for one podcast episode: play, play from the start, mark played, show notes and,
// when `show_podcast` is set, open the show. `changed` runs after the episode changes.
void open_episode_menu(App& app, const Podcast& podcast, const Episode& episode, bool show_podcast,
                       std::function<void()> changed);
// The show notes screen for an episode (Enter plays).
void open_episode_notes(App& app, const Podcast& podcast, const Episode& episode);
// D on an episode: download it, or cancel the download, or (asking first) delete the file.
// `confirm` holds the guid waiting for a second D press.
void toggle_download(App& app, const Podcast& podcast, const Episode& episode, std::string& confirm);
// The download state of an episode as short text for the right of a row ("" when not downloaded),
// and its colour.
std::string download_badge(App& app, const std::string& guid, uint32_t& color);
// The menu for a whole show: download all, download unplayed, auto-download, remove downloads.
void open_show_download_menu(App& app, const Podcast& podcast, const std::vector<Episode>& episodes);

class SubscriptionsScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override { tick_downloads(); }
  void resumed() override { refresh(); }
  int tab() const override { return kTabPodcasts; }

 private:
  void refresh();
  void remove(int sub);
  int sub_index() const;  // the selected subscription, -1 on other rows
  void tick_downloads();
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
  int confirm_delete_ = -1;
  unsigned seen_generation_ = 0;
  uint32_t next_check_ms_ = 0;
};

// Every downloaded episode, with what is still downloading at the top and the space used.
class DownloadsScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override;
  void resumed() override { refresh(); }

 private:
  void refresh();
  const Download* selected() const;
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
  lv_obj_t* footer_ = nullptr;
  std::vector<Download> items_;
  std::vector<int> row_item_;  // row -> index in items_, -1 for headings
  std::string confirm_;
  unsigned seen_generation_ = 0;
  uint32_t next_check_ms_ = 0;
};

// Ready-made searches: language-learning podcasts by language.
class TopicsScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override { header_->tick(); }

 private:
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
};

class SearchScreen : public Screen {
 public:
  using Screen::Screen;
  // Starts with `term` already searched (from the topics list).
  SearchScreen(App& app, std::string term) : Screen(app), initial_(std::move(term)) {}
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override;
  bool takes_text() const override { return field_ && field_->focused(); }
  void resumed() override { if (!results_.empty()) show_results(); }

 private:
  void run_search();
  void focus_field(bool on);
  void show_results();
  void show_start();  // the list before any search: browse topics
  std::unique_ptr<Header> header_;
  std::unique_ptr<TextField> field_;
  std::unique_ptr<ListView> list_;
  lv_obj_t* footer_ = nullptr;
  std::vector<Podcast> results_;
  std::string initial_;
  bool busy_ = false;
};

class PodcastScreen : public Screen {
 public:
  PodcastScreen(App& app, Podcast podcast) : Screen(app), podcast_(std::move(podcast)) {}
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override;
  void resumed() override { show(); }

 private:
  void load();
  void show();
  Row episode_row(size_t index) const;
  void apply(const std::string& xml, bool from_network);
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
  lv_obj_t* footer_ = nullptr;
  lv_obj_t* author_ = nullptr;
  lv_obj_t* pill_ = nullptr;
  Podcast podcast_;
  Feed feed_;
  bool have_feed_ = false;
  std::string confirm_;
  std::vector<std::string> badges_;  // download state each row was drawn with
  unsigned seen_generation_ = 0;
  uint32_t next_check_ms_ = 0;
};

// --- Audiobookshelf ---

class AbsLoginScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override;
  bool takes_text() const override { return true; }

 private:
  void focus(int index);
  void submit();
  std::unique_ptr<Header> header_;
  std::vector<std::unique_ptr<TextField>> fields_;
  lv_obj_t* status_ = nullptr;
  int focus_ = 0;
  bool busy_ = false;
};

class AbsHomeScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override { header_->tick(); }
  void resumed() override { load(); }
  int tab() const override { return kTabBooks; }

 private:
  struct Entry {
    enum class Kind { Item, Library, SignOut, SignIn, None } kind;
    AbsItem item;
    AbsLibrary library;
  };
  void load();
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
  lv_obj_t* footer_ = nullptr;
  std::vector<Entry> entries_;
};

class AbsLibraryScreen : public Screen {
 public:
  AbsLibraryScreen(App& app, AbsLibrary lib) : Screen(app), lib_(std::move(lib)) {}
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override;
  void resumed() override { show(); }
  bool takes_text() const override { return field_ && field_->focused(); }

 private:
  void load_page();
  void run_search();
  void show();
  std::unique_ptr<Header> header_;
  std::unique_ptr<TextField> field_;
  std::unique_ptr<ListView> list_;
  AbsLibrary lib_;
  std::vector<AbsItem> items_;
  int total_ = 0;
  int page_ = 0;
  bool busy_ = false;
  bool searching_ = false;
};

class AbsItemScreen : public Screen {
 public:
  AbsItemScreen(App& app, AbsItem item) : Screen(app), item_(std::move(item)) {}
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override { header_->tick(); }
  void resumed() override { load(); }

 private:
  struct Entry {
    enum class Kind { Resume, Start, About, Chapter, Episode } kind;
    double start = 0;
    std::string episode_id;
    std::string title;
  };
  void load();
  void show();
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
  AbsItem item_;
  std::vector<AbsEpisode> episodes_;
  std::vector<Chapter> chapters_;
  std::vector<Entry> entries_;
  bool loaded_ = false;
};

// --- player ---

class NowPlayingScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override;

 private:
  enum Button { kBack, kPrevChapter, kPlay, kNextChapter, kForward, kButtonCount };
  lv_obj_t* make_button(lv_obj_t* root, int x, int w, const std::string& keycap, const std::string& text);
  void flash(int button);
  std::unique_ptr<Header> header_;
  lv_obj_t* tile_ = nullptr;
  lv_obj_t* title_ = nullptr;
  lv_obj_t* subtitle_ = nullptr;
  lv_obj_t* chapter_ = nullptr;
  lv_obj_t* bar_ = nullptr;
  lv_obj_t* elapsed_ = nullptr;
  lv_obj_t* remaining_ = nullptr;
  lv_obj_t* footer_ = nullptr;
  lv_obj_t* help_ = nullptr;
  lv_obj_t* buttons_[kButtonCount] = {};
  lv_obj_t* play_icon_ = nullptr;
  uint32_t flash_until_[kButtonCount] = {};
  uint32_t accent_ = color::kAccent;
  std::string last_title_;
  std::string last_footer_;
  std::string last_icon_;
  bool last_chapters_ = true;
};

class ChaptersScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override { header_->tick(); }

 private:
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
};

// Feeds key presses and takes screenshots for automated runs (PODSHELF_SCRIPT).
class ScriptRunner {
 public:
  explicit ScriptRunner(const std::string& script);
  void step(std::vector<ui::KeyEvent>& keys, platform::Platform& platform, const std::function<void()>& quit);

 private:
  std::vector<std::string> steps_;
  size_t next_ = 0;
  uint32_t wait_until_ = 0;
};

}  // namespace podshelf::app
