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

class HomeScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override;
  void resumed() override { refresh(); }

 private:
  enum class Action { Continue, Podcasts, Search, Abs, NowPlaying, Settings };
  void refresh();
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
  std::vector<Action> actions_;
};

class SettingsScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override { header_->tick(); }

 private:
  void refresh();
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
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

class SubscriptionsScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override { header_->tick(); }
  void resumed() override { refresh(); }

 private:
  void refresh();
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
  int confirm_delete_ = -1;
};

class SearchScreen : public Screen {
 public:
  using Screen::Screen;
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override;
  bool takes_text() const override { return field_ && field_->focused(); }

 private:
  void run_search();
  std::unique_ptr<Header> header_;
  std::unique_ptr<TextField> field_;
  std::unique_ptr<ListView> list_;
  std::vector<Podcast> results_;
  bool busy_ = false;
};

class PodcastScreen : public Screen {
 public:
  PodcastScreen(App& app, Podcast podcast) : Screen(app), podcast_(std::move(podcast)) {}
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  void tick() override { header_->tick(); }
  void resumed() override { show(); }

 private:
  void load();
  void show();
  void apply(const std::string& xml, bool from_network);
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
  lv_obj_t* footer_ = nullptr;
  Podcast podcast_;
  Feed feed_;
  bool have_feed_ = false;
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

 private:
  struct Entry {
    enum class Kind { Item, Library, SignOut } kind;
    AbsItem item;
    AbsLibrary library;
  };
  void load();
  std::unique_ptr<Header> header_;
  std::unique_ptr<ListView> list_;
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
  std::unique_ptr<Header> header_;
  lv_obj_t* title_ = nullptr;
  lv_obj_t* subtitle_ = nullptr;
  lv_obj_t* chapter_ = nullptr;
  lv_obj_t* state_icon_ = nullptr;
  lv_obj_t* bar_ = nullptr;
  lv_obj_t* elapsed_ = nullptr;
  lv_obj_t* remaining_ = nullptr;
  lv_obj_t* info_ = nullptr;
  lv_obj_t* help_ = nullptr;
  std::string last_title_;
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
