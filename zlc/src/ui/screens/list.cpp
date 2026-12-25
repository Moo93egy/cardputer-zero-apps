// Lists: folders, playlists, channels, songs and the queue. "/" searches while typing, g picks a category.
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>

#include "core/log.h"
#include "ui/app.h"

namespace zlc::ui {
namespace {

using media::Item;
using media::Kind;

struct Loaded {
  std::shared_ptr<std::vector<Item>> items;
  std::vector<std::string> folded;
  std::string error;
};

// A channel can be in several: "Comedy;Movies".
std::vector<std::string> groups(const std::string& s) {
  std::vector<std::string> out;
  size_t at = 0;
  for (size_t end; (end = s.find(';', at)) != std::string::npos; at = end + 1) out.push_back(s.substr(at, end - at));
  out.push_back(s.substr(at));
  return out;
}

class ListScreen : public Screen {
 public:
  ListScreen(App& app, ListSpec spec)
      : Screen(app), spec_(std::move(spec)), header_(root_, app.fonts, spec_.title), list_(root_, app.fonts, 2, 20, 317, 150),
        menu_(root_, app.fonts, 60, 8, 200, 154) {
    box_ = lv_obj_create(root_);
    lv_obj_remove_style_all(box_);
    lv_obj_set_size(box_, 320, 38);
    lv_obj_set_pos(box_, 0, 132);
    lv_obj_set_style_bg_color(box_, lv_color_hex(color::kBg), 0);
    lv_obj_set_style_bg_opa(box_, LV_OPA_COVER, 0);
    field_ = std::make_unique<TextField>(box_, app.fonts, 4, 0, 312, "Search (Enter: to the list, Esc: close)");
    field_->set_text(spec_.start_text);
    typing_ = spec_.search;
    show_box();
    sort_ = spec_.folder.empty() ? -1 : app.config.sort;
    load();
  }

  bool wants_text() const override { return typing_; }

  void on_show() override { list_.redraw(); }

  bool on_key(const KeyEvent& k) override {
    if (menu_.is_open()) {
      if (k.key == Key::Esc || (k.key == Key::Char && k.ch == 'g')) menu_.close();
      else menu_.on_key(k);
      return true;
    }
    if (typing_) return on_typing(k);
    switch (k.key) {
      case Key::Esc:
        if (!field_->text().empty() && !spec_.search) {  // first back to the whole list
          field_->set_text("");
          filter(false);
          show_box();
          return true;
        }
        if (!spec_.folder.empty() && spec_.folder != spec_.root) return up();
        app_.nav->pop();
        return true;
      case Key::Backspace:
        if (!spec_.folder.empty() && spec_.folder != "/") return up();
        app_.nav->pop();
        return true;
      case Key::Enter: enter(); return true;
      case Key::Tab: search(); return true;
      case Key::Char: return letter(k);
      default: return list_.handle_key(k);
    }
  }

  void tick(uint32_t) override {
    if (app_.playback->active() && app_.playback->current().url != playing_) {
      playing_ = app_.playback->current().url;
      list_.redraw();
    }
    if (!spec_.folder.empty() && drives_ != app_.drives->generation()) {
      drives_ = app_.drives->generation();
      if (access(spec_.folder.c_str(), R_OK) != 0) app_.nav->pop();  // the drive with this folder was pulled out
    }
  }

 private:
  bool on_typing(const KeyEvent& k) {
    switch (k.key) {
      case Key::Esc:
        typing_ = false;
        if (spec_.search) {
          app_.nav->pop();
          return true;
        }
        field_->set_text("");
        filter(false);
        show_box();
        return true;
      case Key::Enter:
      case Key::Tab:
        typing_ = false;
        show_box();
        return true;
      case Key::Up:
      case Key::Down:
        typing_ = false;
        show_box();
        return list_.handle_key(k);
      default:
        if (field_->handle_key(k)) filter(false);
        return true;
    }
  }

  void search() {
    typing_ = true;
    show_box();
  }

  void show_box() {
    const bool box = typing_ || !field_->text().empty();
    show(box_, box);
    field_->set_focused(typing_);
    list_.set_focused(!typing_);
  }

  bool letter(const KeyEvent& k) {
    if (k.ctrl) return false;
    const Item* it = selected();
    switch (k.ch) {
      case '/': search(); break;
      case ' ':
        if (app_.playback->active()) app_.nav->push(make_player_screen(app_));
        break;
      case 'g': choose_group(); break;
      case 'h':
        if (it) app_.info(app_.library->toggle_favorite(*it) ? "Added to favorites" : "Removed from favorites");
        break;
      case 'a':
        if (it) app_.playback->enqueue(*it);
        break;
      case 's': {
        if (!spec_.folder.empty()) app_.config.sort = sort_ = (sort_ + 1) % 3;
        else sort_ = sort_ == 0 ? -1 : 0;
        static const char* const kNames[] = {"In the list's order", "Sorted by name", "Newest first", "Biggest first"};
        app_.info(kNames[sort_ + 1]);
        load();
        break;
      }
      case 'r': load(); break;
      case 'p':
        if (visible_.empty()) break;
        play(0);  // everything from the top
        break;
      case '?': app_.nav->push(make_help_screen(app_)); break;
      default: break;
    }
    return true;
  }

  const Item* selected() const {
    const int i = list_.selected();
    return data_.items && i < static_cast<int>(visible_.size()) ? &(*data_.items)[static_cast<size_t>(visible_[static_cast<size_t>(i)])] : nullptr;
  }

  bool up() {
    came_from_ = spec_.folder;
    spec_.folder = media::parent(spec_.folder);
    if (spec_.folder.size() < spec_.root.size()) spec_.root = spec_.folder;
    field_->set_text("");
    show_box();
    load();
    return true;
  }

  void enter() {
    const Item* s = selected();
    if (!s) return;
    const Item it = *s;
    if (it.kind == Kind::Folder) {
      if (spec_.folder.empty()) return app_.open(it);
      spec_.folder = it.url;
      field_->set_text("");
      show_box();
      load();
      return;
    }
    if (spec_.pick) {
      spec_.pick(it);
      return;
    }
    if (it.playable()) play(list_.selected());
    else app_.open(it);
  }

  // The list as it is shown now becomes the queue, so "next" is the next line.
  void play(int from) {
    auto queue = std::make_shared<std::vector<Item>>();
    int at = 0;
    const Kind kind = (*data_.items)[static_cast<size_t>(visible_[static_cast<size_t>(from)])].kind;
    for (int i = 0; i < static_cast<int>(visible_.size()); ++i) {
      const Item& it = (*data_.items)[static_cast<size_t>(visible_[static_cast<size_t>(i)])];
      if (i == from) at = static_cast<int>(queue->size());
      // Films and songs in one folder do not follow each other.
      if (it.playable() && (spec_.folder.empty() || it.kind == kind || i == from)) queue->push_back(it);
    }
    if (queue->empty()) return;
    app_.play(std::move(queue), at);
  }

  void choose_group() {
    std::map<std::string, int> count;
    if (data_.items) {
      for (const Item& it : *data_.items) {
        for (const auto& g : groups(it.group)) ++count[g];
      }
    }
    if (count.size() < 2) return app_.info("No categories in this list");
    Menu m;
    m.title = "Category";
    std::vector<std::pair<std::string, int>> all(count.begin(), count.end());
    std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return media::natural_less(a.first, b.first); });
    const int total = static_cast<int>(data_.items->size());
    m.rows = [this, all, total] {
      std::vector<Menu::Row> rows;
      const auto pick = [this](const std::string& g, bool on) {
        return [this, g, on] {
          group_ = g;
          grouped_ = on;
          menu_.close();
          filter(false);
        };
      };
      rows.push_back({"All", std::to_string(total), pick("", false), nullptr, !grouped_});
      for (const auto& [g, n] : all) rows.push_back({g.empty() ? "Without a category" : g, std::to_string(n), pick(g, true), nullptr, grouped_ && g == group_});
      return rows;
    };
    menu_.open(std::move(m));
  }

  void load() {
    drives_ = app_.drives->generation();
    list_.set(0, nullptr);
    visible_.clear();
    data_ = {};
    list_.set_empty_text(spec_.from_web ? "Downloading..." : "Reading...");
    if (!spec_.folder.empty()) {
      const std::string home = app_.home();
      std::string where = spec_.folder;
      if (where.rfind(home, 0) == 0 && home.size() > 1) where = "SD card" + where.substr(home.size());
      header_.set_title(where.size() > 24 ? media::base_name(where) : where);
    }
    const int ticket = ++ticket_;
    Worker* worker = spec_.from_web ? app_.web : app_.files;
    worker->run(
        alive_,
        [folder = spec_.folder, load = spec_.load, subs = spec_.subtitles, sort = sort_] {
          Loaded d;
          d.items = std::make_shared<std::vector<Item>>(folder.empty() ? load(d.error) : media::list_folder(folder, d.error, subs));
          if (sort >= 0) media::sort_items(*d.items, static_cast<media::Sort>(sort));
          d.folded.reserve(d.items->size());
          for (const Item& it : *d.items) d.folded.push_back(media::fold(it.title));
          return d;
        },
        [this, ticket](Loaded d) {
          if (ticket != ticket_) return;
          data_ = std::move(d);
          list_.set_empty_text(data_.error.empty() ? spec_.empty : data_.error);
          filter(false);
          for (int i = 0; !came_from_.empty() && i < static_cast<int>(visible_.size()); ++i) {
            if ((*data_.items)[static_cast<size_t>(visible_[static_cast<size_t>(i)])].url == came_from_) list_.select(i);
          }
          came_from_.clear();
        });
  }

  void filter(bool keep) {
    if (!data_.items) return;
    visible_ = media::search(data_.folded, field_->text());
    if (grouped_) {
      visible_.erase(std::remove_if(visible_.begin(), visible_.end(), [this](int i) { 
                                      const auto g = groups((*data_.items)[static_cast<size_t>(i)].group);
                                      return std::find(g.begin(), g.end(), group_) == g.end();
                                    }), visible_.end());
    }
    const int n = static_cast<int>(visible_.size());
    header_.set_hint((grouped_ ? group_ + "  " : "") + std::to_string(n) + "   / search");
    if (n == 0 && !field_->text().empty()) list_.set_empty_text("Nothing found");
    list_.set(n, [this](int i) {
      const Item& it = (*data_.items)[static_cast<size_t>(visible_[static_cast<size_t>(i)])];
      ListView::Row r = row_of(app_, it);
      if (it.kind == Kind::Folder) r.right.clear();
      else if (!it.group.empty() && !grouped_) r.right = groups(it.group).front().substr(0, 24);
      else if (r.right.empty() && it.size) r.right = media::size_text(it.size);
      return r;
    }, keep);
  }

  ListSpec spec_;
  Header header_;
  ListView list_;
  lv_obj_t* box_;
  std::unique_ptr<TextField> field_;
  MenuView menu_;
  Loaded data_;
  std::vector<int> visible_;  // places in data_.items
  std::string group_;
  bool grouped_ = false;
  bool typing_ = false;
  int sort_ = -1;  // -1: as it came
  int ticket_ = 0;
  int drives_ = 0;
  std::string came_from_;
  std::string playing_;
};

// ---------- the queue ----------

class QueueScreen : public Screen {
 public:
  explicit QueueScreen(App& app) : Screen(app), header_(root_, app.fonts, "Queue"), list_(root_, app.fonts, 2, 20, 317, 150) {
    header_.set_hint("Backspace: take out   w: save");
    list_.set_empty_text("Nothing is playing");
    build();
    list_.select(app.playback->place());
  }
  bool on_key(const KeyEvent& k) override {
    Playback& pb = *app_.playback;
    switch (k.key) {
      case Key::Esc: app_.nav->pop(); return true;
      case Key::Enter:
        pb.jump_to(list_.selected());
        app_.nav->pop();
        return true;
      case Key::Backspace:
      case Key::Delete:
        if (list_.selected() == pb.place()) app_.info("This one is playing");
        pb.remove(list_.selected());
        build();
        return true;
      case Key::Char:
        if (k.ch == 'w') save();
        else if (k.ch == 'r') pb.toggle_shuffle(), build();
        else if (k.ch == 'l') pb.cycle_repeat();
        return true;
      default: return list_.handle_key(k);
    }
  }
  void tick(uint32_t) override {
    if (app_.playback->place() != place_ || app_.playback->active() != active_) build();
  }

 private:
  void build() {
    place_ = app_.playback->place();
    active_ = app_.playback->active();
    list_.set(active_ ? app_.playback->count() : 0, [this](int i) {
      ListView::Row r = row_of(app_, app_.playback->at(i));
      r.marked = i == app_.playback->place();
      if (r.marked) r.icon = LV_SYMBOL_PLAY;
      return r;
    }, true);
  }
  void save() {
    Question q;
    q.title = "Save as a playlist";
    q.labels = {"Name"};
    q.values = {""};
    q.hint = "Saved as an M3U file in the folder Playlists";
    App& app = app_;
    q.answer = [&app](const std::vector<std::string>& v) -> std::string {
      std::string name = v[0];
      for (char& c : name) {
        if (c == '/') c = '-';
      }
      if (name.empty() || name[0] == '.') return "Type a name";
      const std::string dir = app.home() + "/Playlists";
      std::vector<Item> items;
      for (int i = 0; i < app.playback->count(); ++i) items.push_back(app.playback->at(i));
      if (access(dir.c_str(), F_OK) != 0 && mkdir(dir.c_str(), 0755) != 0) return "Cannot make the folder " + dir;
      if (!store::write_atomic(dir + "/" + name + ".m3u8", media::write_m3u(items))) return "Cannot write to " + dir;
      app.info("Saved: Playlists/" + name + ".m3u8");
      app.rescan();
      return "";
    };
    app_.nav->push(make_question_screen(app_, std::move(q)));
  }
  Header header_;
  ListView list_;
  int place_ = -1;
  bool active_ = false;
};

// ---------- free channels by country ----------

// Tries the project's site, then the same files on GitHub.
std::vector<std::string> sources(const std::string& file, bool api) {
  return {"https://iptv-org.github.io/" + std::string(api ? "api/" : "iptv/") + file,
          "https://raw.githubusercontent.com/iptv-org/" + std::string(api ? "api" : "iptv") + "/gh-pages/" + file};
}

net::HttpResponse fetch(net::Http& http, const std::vector<std::string>& urls, media::M3uReader* reader) {
  net::HttpResponse r;
  for (const auto& u : urls) {
    net::HttpRequest q;
    q.url = u;
    q.timeout_ms = 120000;
    q.low_speed_s = 15;
    q.max_body = 64u * 1024 * 1024;
    size_t got = 0;
    if (reader) q.on_chunk = [reader, &got](const char* d, size_t n) {
      got += n;
      return reader->feed(d, n);
    };
    r = http.send(q);
    if (r.status == 200 || got > 0) break;
    log::warn("%s: %ld %s", u.c_str(), r.status, r.error.c_str());
  }
  return r;
}

std::string why(const net::HttpResponse& r) {
  if (r.status == 0) return "No answer. Is the Zero online?";
  if (r.status == 404) return "Not found (404)";
  if (r.status == 401 || r.status == 403) return "The server refuses this link (" + std::to_string(r.status) + ")";
  return "The server says " + std::to_string(r.status);
}

ListSpec channels_spec(App& app, const std::string& name, const std::string& file) {
  ListSpec s;
  s.title = name;
  s.from_web = true;
  s.empty = "No free channels for " + name;
  s.load = [&http = *app.http, file](std::string& error) {
    media::M3uReader reader("https://iptv-org.github.io/iptv/");
    const auto r = fetch(http, sources(file, false), &reader);
    auto items = reader.finish();
    if (items.empty() && r.status != 404) error = why(r);
    for (Item& it : items) it.kind = Kind::Stream;
    return items;
  };
  return s;
}

class CountriesScreen : public Screen {
 public:
  explicit CountriesScreen(App& app)
      : Screen(app), header_(root_, app.fonts, "Free channels"), field_(root_, app.fonts, 4, 20, 312, "Country (type to search)"),
        list_(root_, app.fonts, 2, 62, 317, 108) {
    header_.set_hint("from iptv-org");
    field_.set_focused(true);
    list_.set_empty_text("Downloading...");
    const std::string saved = store::cache_dir() + "/countries.json";
    app.web->run(
        alive_,
        [&http = *app.http, saved] {
          const auto r = fetch(http, sources("countries.json", true), nullptr);
          auto all = media::parse_countries(r.body);
          if (!all.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(store::cache_dir(), ec);
            store::write_atomic(saved, r.body);
            return std::make_pair(all, std::string());
          }
          std::ifstream in(saved);  // the last answer
          all = media::parse_countries(std::string(std::istreambuf_iterator<char>(in), {}));
          return std::make_pair(all, all.empty() ? why(r) : std::string());
        },
        [this](std::pair<std::vector<media::Country>, std::string> got) {
          all_ = std::move(got.first);
          list_.set_empty_text(got.second.empty() ? "No country with this name" : got.second);
          for (const auto& c : all_) folded_.push_back(media::fold(c.name));
          filter();
        });
  }
  bool wants_text() const override { return true; }
  bool on_key(const KeyEvent& k) override {
    switch (k.key) {
      case Key::Esc: app_.nav->pop(); return true;
      case Key::Enter: enter(); return true;
      case Key::Char:
      case Key::Backspace:
      case Key::Delete:
        if (field_.handle_key(k)) filter();
        return true;
      default: return list_.handle_key(k);
    }
  }

 private:
  void filter() {
    visible_ = media::search(folded_, field_.text());
    list_.set(all_.empty() ? 0 : static_cast<int>(visible_.size()) + 1, [this](int i) {
      ListView::Row r;
      if (i == static_cast<int>(visible_.size())) {
        r.icon = LV_SYMBOL_WIFI;
        r.text = field_.text().empty() ? "All countries" : "Channels named \"" + field_.text() + "\"";
        r.right = "all countries";
        return r;
      }
      const auto& c = all_[static_cast<size_t>(visible_[static_cast<size_t>(i)])];
      r.text = c.name;
      r.right = c.code;
      for (char& ch : r.right) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      r.icon = LV_SYMBOL_RIGHT;
      return r;
    });
  }
  void enter() {
    if (all_.empty()) return;
    const int i = list_.selected();
    if (i < static_cast<int>(visible_.size())) {
      const auto c = all_[static_cast<size_t>(visible_[static_cast<size_t>(i)])];
      app_.nav->push(make_list_screen(app_, channels_spec(app_, c.name, "countries/" + c.code + ".m3u")));
      return;
    }
    // Every channel, with its country as the category.
    ListSpec s = channels_spec(app_, "All channels", "index.country.m3u");
    s.start_text = field_.text();
    s.search = field_.text().empty();
    app_.nav->push(make_list_screen(app_, std::move(s)));
  }
  Header header_;
  TextField field_;
  ListView list_;
  std::vector<media::Country> all_;
  std::vector<std::string> folded_;
  std::vector<int> visible_;
};

}  // namespace

ListSpec playlist_spec(App& app, const Item& playlist) {
  ListSpec s;
  s.title = playlist.title;
  s.empty = "Nothing to play in this playlist";
  const std::string url = playlist.url;
  if (playlist.local()) {
    s.load = [url](std::string& error) { return media::read_playlist_file(url, error); };
    return s;
  }
  s.from_web = true;
  s.load = [&http = *app.http, url](std::string& error) {
    const std::string e = media::extension(url.substr(0, url.find_first_of("?#")));
    if (e == "pls" || e == "xspf") {
      const auto r = fetch(http, {url}, nullptr);
      if (r.status != 200) error = why(r);
      return media::parse_playlist(r.body, url);
    }
    media::M3uReader reader(url);
    const auto r = fetch(http, {url}, &reader);
    if (reader.is_hls()) return std::vector<Item>{[&url] {  // the link was a stream all along
      Item it = media::item_of(url);
      it.kind = Kind::Stream;
      return it;
    }()};
    auto items = reader.finish();
    if (items.empty() && r.status != 200) error = why(r);
    return items;
  };
  return s;
}

std::unique_ptr<Screen> make_list_screen(App& app, ListSpec spec) { return std::make_unique<ListScreen>(app, std::move(spec)); }
std::unique_ptr<Screen> make_countries_screen(App& app) { return std::make_unique<CountriesScreen>(app); }
std::unique_ptr<Screen> make_queue_screen(App& app) { return std::make_unique<QueueScreen>(app); }

}  // namespace zlc::ui
