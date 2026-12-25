// The start page: a rail with the sections on the left, what is in them on the right.
#include <algorithm>
#include <ctime>
#include <unistd.h>

#include "ui/app.h"

namespace zlc::ui {
namespace {

// The box starts with "http://", and a pasted or typed address may bring its own; one without any gets it.
std::string whole_address(std::string url) {
  for (const char* p : {"http://", "https://"}) {
    const std::string rest = url.rfind(p, 0) == 0 ? url.substr(std::string(p).size()) : "";
    if (rest.find("://") != std::string::npos && rest.find("://") < 8) url = rest;
  }
  return url.empty() || url[0] == '/' || url.find("://") != std::string::npos ? url : "http://" + url;
}

using media::Item;
using media::Kind;

constexpr int kRail = 92;

struct Section {
  const char* name;
  const char* icon;
  bool tall;
};
enum { kContinue, kVideos, kMusic, kBrowse, kNetwork, kPlaylists, kFavorites, kSettings };
constexpr Section kSections[] = {
    {"Continue", LV_SYMBOL_PLAY, true},    {"Videos", LV_SYMBOL_VIDEO, true},     {"Music", LV_SYMBOL_AUDIO, true},
    {"Browse", LV_SYMBOL_DIRECTORY, false}, {"Network", LV_SYMBOL_WIFI, false},    {"Playlists", LV_SYMBOL_LIST, false},
    {"Favorites", LV_SYMBOL_OK, true},     {"Settings", LV_SYMBOL_SETTINGS, false}};
constexpr int kSectionCount = 8;

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app)
      : Screen(app),
        header_(root_, app.fonts, "ZLC"),
        rail_(root_, app.fonts, 2, 20, kRail, 152),
        rows_(root_, app.fonts, kRail + 4, 19, 320 - kRail - 5, 152),
        tall_(root_, app.fonts, kRail + 4, 19, 320 - kRail - 5, 152, true) {
    tall_.images = app.images;
    rail_.set(kSectionCount, [this](int i) {
      ListView::Row r;
      r.text = kSections[i].name;
      r.icon = kSections[i].icon;
      r.dim = in_pane_;
      return r;
    });
    if (app.library->history().empty()) rail_.select(kBrowse);
  }

  void on_show() override { build(true); }

  bool on_key(const KeyEvent& k) override {
    if (k.key != Key::Esc) asked_ = false;
    if (k.key == Key::Char) return letter(k);
    if (!in_pane_) {
      switch (k.key) {
        case Key::Up:
        case Key::Down:
        case Key::Home:
        case Key::End:
          rail_.handle_key(k);
          build(false);
          return true;
        case Key::Right:
        case Key::Enter:
        case Key::Tab:
          if (rail_.selected() == kSettings) app_.nav->push(make_settings_screen(app_));
          else if (pane().size() > 0) focus(true);
          return true;
        case Key::Esc:
          if (asked_) app_.quit = true;
          else app_.info("Esc again to quit");
          asked_ = !asked_;
          return true;
        default: return false;
      }
    }
    switch (k.key) {
      case Key::Esc:
      case Key::Left:
      case Key::Tab: focus(false); return true;
      case Key::Enter: enter(pane().selected()); return true;
      case Key::Right: return true;
      case Key::Backspace:
      case Key::Delete: remove(pane().selected()); return true;
      default: return pane().handle_key(k);
    }
  }

  void tick(uint32_t now) override {
    if (app_.found_generation != found_ || app_.drives->generation() != drives_ || app_.scanning != scanning_) build(true);
    if (app_.images->generation() != images_) {
      images_ = app_.images->generation();
      tall_.redraw();
    }
    if (now - clock_at_ >= 1000 || clock_at_ == 0) {
      clock_at_ = std::max<uint32_t>(1, now);
      const std::time_t t = std::time(nullptr);
      std::tm tm{};
      localtime_r(&t, &tm);
      char text[16];
      std::strftime(text, sizeof(text), "%H:%M", &tm);
      const auto& pb = *app_.playback;
      header_.set_hint(pb.active() ? "\xE2\x96\xB6 Space: back to it   " + std::string(text) : std::string("? keys   ") + text);
    }
  }

 private:
  struct Entry {
    Item item;  // or an action:
    std::string right;
    const char* icon = nullptr;
    std::function<void()> action;
    std::function<void()> remove;
  };

  ListView& pane() { return kSections[rail_.selected()].tall ? tall_ : rows_; }

  void focus(bool pane_too) {
    in_pane_ = pane_too;
    rail_.set_focused(!pane_too);
    rail_.redraw();
    rows_.set_focused(pane_too);
    tall_.set_focused(pane_too);
  }

  bool letter(const KeyEvent& k) {
    if (k.ch == ' ' && app_.playback->active()) {
      app_.nav->push(make_player_screen(app_));
      return true;
    }
    if (k.ch >= '1' && k.ch <= '8') {
      rail_.select(k.ch - '1');
      focus(false);
      build(false);
      return true;
    }
    switch (k.ch) {
      case '?': app_.nav->push(make_help_screen(app_)); return true;
      case '/': search(); return true;
      case 'r':
        app_.rescan();
        app_.info("Looking for videos and music...");
        return true;
      case 's': {
        app_.config.sort = (app_.config.sort + 1) % 3;
        static const char* const kNames[] = {"Sorted by name", "Newest first", "Biggest first"};
        app_.info(kNames[app_.config.sort]);
        build(false);
        return true;
      }
      case 'h':
      case 'a':
      case 'e': {
        const int i = pane().selected();
        if (!in_pane_ || i >= static_cast<int>(entries_.size())) return true;
        if (k.ch == 'e') {
          eject(i);
          return true;
        }
        const Item it = entries_[static_cast<size_t>(i)].item;
        if (it.url.empty()) return true;
        if (k.ch == 'a') app_.playback->enqueue(it);
        else favorite(it);
        return true;
      }
      default: break;
    }
    if (k.ctrl && k.ch == 'n') ask_address();
    return true;
  }

  void favorite(const Item& it) {
    app_.info(app_.library->toggle_favorite(it) ? "Added to favorites" : "Removed from favorites");
    build(true);
  }

  void eject(int i) {
    if (rail_.selected() != kBrowse) return;
    const std::string mount = entries_[static_cast<size_t>(i)].item.url;
    for (const auto& d : app_.drives->drives()) {
      if (d.mount.empty() || d.mount != mount) continue;
      if (app_.playback->active() && app_.playback->current().url.rfind(mount + "/", 0) == 0) app_.playback->stop(true);
      app_.drives->eject(d.device);
      app_.info("Ejecting " + d.label + "...");
    }
  }

  // Looks through everything the scan found.
  void search() {
    auto found = app_.found;
    ListSpec s;
    s.title = "Search videos and music";
    s.search = true;
    s.empty = "Nothing found";
    s.load = [found](std::string&) {
      std::vector<Item> all = found->videos;
      all.insert(all.end(), found->songs.begin(), found->songs.end());
      return all;
    };
    app_.nav->push(make_list_screen(app_, std::move(s)));
  }

  void ask_address() {
    Question q;
    q.title = "Open network stream";
    q.labels = {"Address"};
    q.values = {"http://"};
    q.hint = "http, https, rtsp, rtmp, udp, ftp ...   Enter: play";
    App& app = app_;
    q.answer = [&app](const std::vector<std::string>& v) -> std::string {
      const std::string url = whole_address(v[0]);
      if (!media::is_network(url) || url.size() < url.find("://") + 4) return "That is not an address like http://...";
      const Item it = media::item_of(url);
      if (it.kind == Kind::Playlist) app.open(it);
      else app.play(std::make_shared<std::vector<Item>>(1, it), 0);
      return "";
    };
    app_.nav->push(make_question_screen(app_, std::move(q)));
  }

  void ask_playlist(bool file) {
    App& app = app_;
    const auto add = [&app](const std::string& name, const std::string& url) {
      Item p;
      p.kind = Kind::Playlist;
      p.url = url;
      p.title = name;
      auto& all = app.config.playlists;
      all.erase(std::remove_if(all.begin(), all.end(), [&url](const Item& i) { return i.url == url; }), all.end());
      all.push_back(p);
      app.save();
      app.info("Playlist added: " + name);
    };
    if (file) {
      ListSpec s;
      s.title = "Choose an M3U, PLS or XSPF file";
      s.load = [found = app_.found](std::string&) { return found->playlists; };
      s.empty = "No playlists on the SD card or a USB drive. Copy one there, or add it by its link.";
      s.pick = [&app, add](const Item& it) {
        add(it.title, it.url);
        app.nav->pop();
      };
      app_.nav->push(make_list_screen(app_, std::move(s)));
      return;
    }
    Question q;
    q.title = "Add M3U playlist";
    q.labels = {"Link", "Name (may stay empty)"};
    q.values = {"http://", ""};
    q.hint = "Tab: next box   Enter: add";
    q.answer = [add](const std::vector<std::string>& v) -> std::string {
      const std::string url = whole_address(v[0]);
      if (!media::is_network(url) || url.size() < url.find("://") + 4) return "That is not a link like http://...";
      std::string name = v[1];
      if (name.empty()) {
        const std::string rest = url.substr(url.find("://") + 3);
        name = rest.substr(0, rest.find_first_of("/?#"));
        name = name.substr(name.rfind('@') + 1);
      }
      add(name, url);
      return "";
    };
    app_.nav->push(make_question_screen(app_, std::move(q)));
  }

  void enter(int i) {
    if (i < 0 || i >= static_cast<int>(entries_.size())) return;
    const Entry e = entries_[static_cast<size_t>(i)];  // the action may rebuild the list
    if (e.action) {
      e.action();
      return;
    }
    // Videos play on with the ones after them; what was started before goes on alone.
    if (rail_.selected() == kVideos || (rail_.selected() == kFavorites && e.item.playable())) {
      auto list = std::make_shared<std::vector<Item>>();
      for (const auto& x : entries_) list->push_back(x.item);
      if (e.item.local() && access(e.item.url.c_str(), R_OK) != 0) return app_.open(e.item);
      app_.play(std::move(list), i);
      return;
    }
    app_.open(e.item);
  }

  void remove(int i) {
    if (i < 0 || i >= static_cast<int>(entries_.size()) || !entries_[static_cast<size_t>(i)].remove) return;
    const auto f = entries_[static_cast<size_t>(i)].remove;
    f();
    build(true);
  }

  void add_action(const std::string& text, const char* icon, std::function<void()> f, const std::string& right = "") {
    Entry e;
    e.item.title = text;
    e.icon = icon;
    e.right = right;
    e.action = std::move(f);
    entries_.push_back(std::move(e));
  }

  void add_item(Item it, std::string right = "", const char* icon = nullptr) {
    Entry e;
    e.item = std::move(it);
    e.right = std::move(right);
    e.icon = icon;
    entries_.push_back(std::move(e));
  }

  void build(bool keep) {
    found_ = app_.found_generation;
    drives_ = app_.drives->generation();
    scanning_ = app_.scanning;
    entries_.clear();
    std::string empty;
    const media::Library& lib = *app_.found;
    const char* const looking = "Looking for files...";
    switch (rail_.selected()) {
      case kContinue:
        for (const auto& s : app_.library->history()) {
          if (entries_.size() >= 100) break;
          add_item(s.item);
          entries_.back().right = s.item.kind == Kind::Stream || s.duration_s <= 0 ? "" : s.finished() ? "seen" : media::time_text(s.position_s);
          const std::string url = s.item.url;
          entries_.back().remove = [this, url] { app_.library->forget(url); };
        }
        empty = "What you play shows up here, and goes on where you stopped.";
        break;
      case kVideos: {
        auto all = lib.videos;
        media::sort_items(all, static_cast<media::Sort>(app_.config.sort));
        for (auto& v : all) add_item(std::move(v));
        empty = scanning_ ? looking : "No videos yet. Copy some to the SD card, or plug in a USB stick or SSD.";
        break;
      }
      case kMusic: {
        auto albums = lib.albums();
        if (app_.config.sort == 1) media::sort_items(albums, media::Sort::Newest);
        if (!lib.songs.empty()) {
          Item all;
          all.kind = Kind::Folder;
          all.title = "All songs";
          all.size = lib.songs.size();
          all.logo = lib.songs.front().url;
          add_item(all);
          entries_.back().action = [this] {
            ListSpec s;
            s.title = "All songs";
            s.load = [found = app_.found](std::string&) { return found->songs; };
            app_.nav->push(make_list_screen(app_, std::move(s)));
          };
        }
        for (auto& a : albums) add_item(std::move(a));
        empty = scanning_ ? looking : "No music yet. Copy some to the SD card, or plug in a USB stick or SSD.";
        break;
      }
      case kBrowse: {
        Item home;
        home.kind = Kind::Folder;
        home.url = app_.home();
        home.title = "SD card";
        add_item(home, "home folder", LV_SYMBOL_SD_CARD);
        for (const auto& d : app_.drives->drives()) {
          Item it;
          it.kind = Kind::Folder;
          it.title = d.label;
          it.url = d.mount;
          if (!d.mount.empty()) {
            add_item(it, media::size_text(d.free) + " free", LV_SYMBOL_USB);
          } else {
            const std::string device = d.device, problem = d.problem;
            add_action(d.label, LV_SYMBOL_USB, [this, device, problem] {
              if (!problem.empty()) app_.toast->show(problem, Toast::Kind::Warning, 5000);
              app_.drives->retry(device);
            }, problem.empty() ? "Enter: connect" : "not readable");
          }
        }
        Item all;
        all.kind = Kind::Folder;
        all.url = "/";
        all.title = "All folders";
        add_item(all);
        break;
      }
      case kNetwork:
        add_action("Open network stream...", LV_SYMBOL_PLUS, [this] { ask_address(); });
        add_action("Free channels by country", LV_SYMBOL_WIFI, [this] { app_.nav->push(make_countries_screen(app_)); });
        for (const auto& s : app_.library->history()) {
          if (s.item.local()) continue;
          add_item(s.item, s.item.group);
          const std::string url = s.item.url;
          entries_.back().remove = [this, url] { app_.library->forget(url); };
          if (entries_.size() >= 32) break;
        }
        break;
      case kPlaylists:
        add_action("Add M3U by link...", LV_SYMBOL_PLUS, [this] { ask_playlist(false); });
        add_action("Add M3U from a file...", LV_SYMBOL_PLUS, [this] { ask_playlist(true); });
        if (app_.playback->active()) add_action("Now playing", LV_SYMBOL_PLAY, [this] { app_.nav->push(make_queue_screen(app_)); }, std::to_string(app_.playback->count()));
        for (const auto& p : app_.config.playlists) {
          add_item(p, p.local() ? "file" : "link");
          const std::string url = p.url;
          entries_.back().remove = [this, url] {
            auto& all = app_.config.playlists;
            all.erase(std::remove_if(all.begin(), all.end(), [&url](const Item& i) { return i.url == url; }), all.end());
            app_.save();
            app_.info("Removed from the list");
          };
        }
        for (const auto& p : lib.playlists) {
          if (std::none_of(app_.config.playlists.begin(), app_.config.playlists.end(), [&p](const Item& i) { return i.url == p.url; })) add_item(p, "found");
        }
        break;
      case kFavorites:
        for (const auto& f : app_.library->favorites()) {
          add_item(f);
          entries_.back().remove = [this, f] { app_.library->toggle_favorite(f); };
        }
        empty = "Press h on a video, song, folder or channel to keep it here.";
        break;
      default: break;
    }
    const bool tall = kSections[rail_.selected()].tall;
    rows_.set_visible(!tall);
    tall_.set_visible(tall);
    ListView& list = pane();
    (tall ? rows_ : tall_).set(0, nullptr);  // its rows are gone
    list.set_empty_text(rail_.selected() == kSettings ? "Enter opens the settings: screen, sound, subtitles, playback" : empty);
    list.set(static_cast<int>(entries_.size()), [this](int i) {
      const Entry& e = entries_[static_cast<size_t>(i)];
      ListView::Row r;
      if (e.item.url.empty() && e.action && e.item.kind == Kind::Other) {
        r.text = e.item.title;
      } else {
        r = row_of(app_, e.item);
      }
      if (e.icon) r.icon = e.icon;
      if (!e.right.empty()) r.right = e.right;
      if (r.right.size() > 24) r.right.clear();
      return r;
    }, keep);
    if (entries_.empty() && in_pane_) focus(false);
  }

  Header header_;
  ListView rail_;
  ListView rows_;
  ListView tall_;
  std::vector<Entry> entries_;
  bool in_pane_ = false;
  bool asked_ = false;
  bool scanning_ = false;
  int found_ = -1;
  int drives_ = -1;
  uint32_t images_ = 0;
  uint32_t clock_at_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }

}  // namespace zlc::ui
