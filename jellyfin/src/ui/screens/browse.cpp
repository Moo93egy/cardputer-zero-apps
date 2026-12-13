// Plain item lists (playlists, folders), search and settings.
#include <csignal>
#include <cstdlib>
#include <memory>

#include "core/log.h"
#include "ui/app.h"

namespace finch::ui {
namespace {

std::string right_text(const jf::Item& it) {
  if (it.user.played) return "✓";
  if (it.user.position_ticks > 0 && it.runtime_ticks > 0) {
    const int pct = static_cast<int>(it.user.position_ticks * 100 / it.runtime_ticks);
    return std::to_string(std::max(1, std::min(99, pct))) + "%";
  }
  if (it.type == "Series" && it.user.unplayed_count > 0) return std::to_string(it.user.unplayed_count) + " new";
  if (it.is_audio() && it.runtime_ticks > 0) return jf::format_ticks(it.runtime_ticks);
  if (it.type == "MusicAlbum" && !it.album_artist.empty()) return it.album_artist;
  if (it.year > 0 && (it.type == "Movie" || it.type == "Series")) return std::to_string(it.year);
  return {};
}

std::vector<ListView::Row> rows_for(const std::vector<jf::Item>& items, bool mixed = true) {
  std::vector<ListView::Row> rows;
  rows.reserve(items.size());
  for (const auto& it : items) {
    std::string text = jf::list_label(it);
    if (mixed && it.type == "Episode" && !it.series_name.empty() && it.parent_index_number >= 0) {
      // Lists that mix shows (Continue watching, Next up) need the show name.
      text = it.series_name + " S" + std::to_string(it.parent_index_number) + "E" + std::to_string(it.index_number) + " " + it.name;
    }
    rows.push_back({text, right_text(it), it.user.played});
  }
  return rows;
}

// ---------- Generic paged list ----------

class BrowseScreen : public Screen {
 public:
  BrowseScreen(App& app, std::string title, Loader loader, bool mixed_shows)
      : Screen(app), header_(root_, app.fonts, title), loader_(std::move(loader)), mixed_(mixed_shows) {
    list_ = std::make_unique<ListView>(root_, app.fonts, 2, 20, 316, 150);
    list_->set_empty_text("Loading...");
    list_->on_near_end = [this] { load_more(); };
    list_->on_change = [this](int) { update_hint(); };
    load_more();
  }

  void on_show() override {
    // Returning from the player: progress marks may have changed. Refresh what is loaded.
    if (shown_once_ && !loading_ && !items_.empty()) refresh();
    shown_once_ = true;
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter && !items_.empty()) {
      const int i = list_->selected();
      open_item(app_, items_[static_cast<size_t>(i)], items_, i);
      return true;
    }
    if (k.key == Key::Char && k.ch != ' ') return list_->jump_to_letter(k.ch);
    return list_->handle_key(k);
  }

 private:
  void update_hint() {
    if (total_ > 0) header_.set_hint(std::to_string(list_->selected() + 1) + "/" + std::to_string(total_));
  }

  void load_more() {
    if (loading_ || (total_ >= 0 && static_cast<int>(items_.size()) >= total_)) return;
    loading_ = true;
    auto client = app_.client;
    auto loader = loader_;
    const int start = static_cast<int>(items_.size());
    app_.api->run(
        alive_, [client, loader, start] { return loader(*client, start, 100); },
        [this, start](jf::Result<jf::ItemPage> r) {
          loading_ = false;
          if (!r.ok()) {
            list_->set_empty_text("Could not load this list.\n" + r.error.message);
            app_.error(r.error);
            if (total_ < 0) total_ = 0;
            return;
          }
          if (start != static_cast<int>(items_.size())) return;  // a refresh replaced the list meanwhile
          total_ = r.value.total;
          // A server that gives fewer items than it promised: stop asking.
          if (r.value.items.empty()) total_ = static_cast<int>(items_.size());
          auto rows = rows_for(r.value.items, mixed_);
          for (auto& it : r.value.items) items_.push_back(std::move(it));
          list_->append(std::move(rows));
          if (items_.empty()) list_->set_empty_text("Nothing here.");
          update_hint();
        });
  }

  void refresh() {
    loading_ = true;
    auto client = app_.client;
    auto loader = loader_;
    const int count = std::min<int>(static_cast<int>(items_.size()), 300);
    app_.api->run(
        alive_, [client, loader, count] { return loader(*client, 0, std::max(count, 100)); },
        [this](jf::Result<jf::ItemPage> r) {
          loading_ = false;
          if (!r.ok() || r.value.items.empty()) return;  // keep what is shown
          items_ = std::move(r.value.items);
          total_ = r.value.total;
          list_->set_rows(rows_for(items_, mixed_), true);
          update_hint();
        });
  }

  Header header_;
  Loader loader_;
  std::unique_ptr<ListView> list_;
  std::vector<jf::Item> items_;
  int total_ = -1;
  bool loading_ = false;
  bool shown_once_ = false;
  bool mixed_;
};

// ---------- Search ----------

class SearchScreen : public Screen {
 public:
  explicit SearchScreen(App& app) : Screen(app), header_(root_, app.fonts, "Search") {
    header_.set_hint("type, then Down");
    field_ = std::make_unique<TextField>(root_, app.fonts, 6, 20, 308, "Title, show, album or artist");
    field_->set_focused(true);
    list_ = std::make_unique<ListView>(root_, app.fonts, 2, 62, 316, 106);
    list_->set_focused(false);
    list_->set_empty_text("At least 2 letters");
  }

  bool wants_text() const override { return in_field_; }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      if (!in_field_) focus_list(false);
      else app_.nav->pop();
      return true;
    }
    if (in_field_) {
      if ((k.key == Key::Down || k.key == Key::Enter) && !items_.empty()) {
        focus_list(true);
        return true;
      }
      if (k.key == Key::Enter) {
        search_now();
        return true;
      }
      if (field_->handle_key(k)) {
        changed_at_ = app_.now;
        dirty_ = true;
      }
      return true;
    }
    if (k.key == Key::Up && list_->selected() == 0) {
      focus_list(false);
      return true;
    }
    if (k.key == Key::Enter && !items_.empty()) {
      const int i = list_->selected();
      open_item(app_, items_[static_cast<size_t>(i)], items_, i);
      return true;
    }
    return list_->handle_key(k);
  }

  void tick(uint32_t now) override {
    // Search 600 ms after the last key, not on every letter.
    if (dirty_ && now - changed_at_ > 600) search_now();
  }

 private:
  void focus_list(bool on) {
    in_field_ = !on;
    field_->set_focused(!on);
    list_->set_focused(on);
  }

  void search_now() {
    dirty_ = false;
    const std::string term = field_->text();
    if (term.size() < 2) {
      items_.clear();
      list_->set_rows({});
      list_->set_empty_text("At least 2 letters");
      return;
    }
    const int seq = ++seq_;
    list_->set_empty_text("Searching...");
    auto client = app_.client;
    app_.api->run(
        alive_,
        [client, term] {
          jf::ItemQuery q;
          q.search = term;
          q.recursive = true;
          q.include_types = "Movie,Series,Episode,MusicAlbum,Audio,MusicArtist,BoxSet";
          q.limit = 60;
          return client->items(q);
        },
        [this, seq](jf::Result<jf::ItemPage> r) {
          if (seq != seq_) return;  // an older search finished after a newer one started
          if (!r.ok()) {
            app_.error(r.error);
            list_->set_empty_text("Search failed");
            return;
          }
          items_ = std::move(r.value.items);
          list_->set_rows(rows_for(items_));
          list_->set_empty_text("No results");
        });
  }

  Header header_;
  std::unique_ptr<TextField> field_;
  std::unique_ptr<ListView> list_;
  std::vector<jf::Item> items_;
  bool in_field_ = true;
  bool dirty_ = false;
  uint32_t changed_at_ = 0;
  int seq_ = 0;
};

// ---------- Settings ----------

class SettingsScreen : public Screen {
 public:
  explicit SettingsScreen(App& app) : Screen(app), header_(root_, app.fonts, "Settings") {
    header_.set_hint("v" FINCH_VERSION);
    list_ = std::make_unique<ListView>(root_, app.fonts, 2, 20, 316, 150);
    rebuild();
  }

  void on_show() override { rebuild(); }

  void tick(uint32_t now) override {
    // The HDMI line follows the cable.
    if (now - last_check_ > 2000) {
      last_check_ = now;
      const bool m = app_.monitor_connected();
      if (m != monitor_) rebuild();
    }
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    const bool cycle = k.key == Key::Left || k.key == Key::Right;
    if (k.key == Key::Enter || cycle) {
      const int dir = k.key == Key::Left ? -1 : 1;
      const int i = list_->selected();
      if (i < 0 || i >= static_cast<int>(rows_.size())) return true;
      switch (rows_[static_cast<size_t>(i)]) {
        case Row::Quality: {
          int q = static_cast<int>(app_.config.quality);
          q = (q + 3 + dir) % 3;
          app_.config.quality = static_cast<store::Quality>(q);
          app_.save();
          break;
        }
        case Row::Output: {
          // Auto -> Cardputer screen -> HDMI monitor
          static const store::Output order[] = {store::Output::Auto, store::Output::Lcd, store::Output::Hdmi};
          int at = 0;
          for (int j = 0; j < 3; ++j) {
            if (order[j] == app_.config.output) at = j;
          }
          app_.config.output = order[(at + 3 + dir) % 3];
          app_.save();
          break;
        }
        case Row::HdmiQuality:
          app_.config.hdmi_quality = app_.config.hdmi_quality == store::HdmiQuality::P720 ? store::HdmiQuality::P1080
                                                                                          : store::HdmiQuality::P720;
          app_.save();
          break;
        case Row::HdmiSound:
          app_.config.hdmi_sound_on_monitor = !app_.config.hdmi_sound_on_monitor;
          app_.save();
          break;
        case Row::SignOut:
          if (!cycle) app_.sign_out();
          return true;
        case Row::ChangeServer:
          if (cycle) return true;
          app_.playback->stop();
          app_.config.server_url.clear();
          app_.config.token.clear();
          app_.config.user_id.clear();
          app_.save();
          app_.nav->reset(make_server_screen(app_));
          return true;
        default: return true;
      }
      rebuild();
      return true;
    }
    return list_->handle_key(k);
  }

 private:
  enum class Row { Quality, Output, HdmiQuality, HdmiSound, Monitor, SignOut, ChangeServer, Server, Logs };

  void rebuild() {
    static const char* q[] = {"Low (saves data)", "Normal", "High (480p)"};
    monitor_ = app_.monitor_connected();
    player::HdmiConnector c;
    const bool found = player::find_connected_hdmi(c);
    std::string monitor = monitor_ ? "Connected" : "Not connected";
    if (found && !c.best_mode.empty()) monitor += " (" + c.best_mode + ")";
    player::DesktopSession desk;
    if (monitor_ && player::find_desktop_session(desk)) monitor += ", desktop";
    const char* out = app_.config.output == store::Output::Auto  ? "Auto (HDMI if plugged in)"
                      : app_.config.output == store::Output::Hdmi ? "HDMI monitor"
                                                                  : "Cardputer screen";
    rows_ = {Row::Quality, Row::Output, Row::HdmiQuality, Row::HdmiSound, Row::Monitor, Row::SignOut, Row::ChangeServer, Row::Server, Row::Logs};
    list_->set_rows({{"Video quality (screen)", "\xE2\x97\x80 " + std::string(q[static_cast<int>(app_.config.quality)]) + " \xE2\x96\xB6", false},
                     {"Play videos on", "\xE2\x97\x80 " + std::string(out) + " \xE2\x96\xB6", false},
                     {"HDMI quality", app_.config.hdmi_quality == store::HdmiQuality::P1080 ? "1080p 30 fps (8 Mbps)" : "720p (3 Mbps)", false},
                     {"HDMI sound", app_.config.hdmi_sound_on_monitor ? "Monitor speakers" : "Cardputer speaker", false},
                     {"HDMI monitor", monitor, true},
                     {"Sign out", app_.config.user_name, false},
                     {"Change server", app_.config.server_name, false},
                     {"Server", app_.config.server_url, true},
                     {"Logs", app_.dir, true}},
                    true);
  }

  Header header_;
  std::unique_ptr<ListView> list_;
  std::vector<Row> rows_;
  bool monitor_ = false;
  uint32_t last_check_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_search_screen(App& app) { return std::make_unique<SearchScreen>(app); }
std::unique_ptr<Screen> make_settings_screen(App& app) { return std::make_unique<SettingsScreen>(app); }
std::unique_ptr<Screen> make_browse_screen(App& app, const std::string& title, Loader loader) {
  return std::make_unique<BrowseScreen>(app, title, std::move(loader), false);
}

}  // namespace finch::ui
