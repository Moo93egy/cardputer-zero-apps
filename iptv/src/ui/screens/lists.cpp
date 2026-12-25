// Favorites, the watch history, search and settings.
#include <algorithm>
#include <cctype>
#include <memory>

#include "core/log.h"
#include "platform/platform.h"
#include "ui/app.h"

namespace smartzeros::ui {
namespace {

const char* kind_tag(iptv::Kind k) {
  switch (k) {
    case iptv::Kind::Live: return "TV";
    case iptv::Kind::Movie: return "Film";
    case iptv::Kind::Series: return "Show";
    case iptv::Kind::Episode: return "Episode";
  }
  return "";
}

// ---------- Favorites ----------

class FavoritesScreen : public Screen {
 public:
  explicit FavoritesScreen(App& app) : Screen(app), header_(root_, app.fonts, "\xE2\x99\xA5 Favorites") {
    list_ = std::make_unique<ListView>(root_, app.fonts, 2, 20, 316, 150);
    header_.set_hint("h on anything saves it");
  }

  void on_show() override {
    const auto& lib = *app_.library;
    list_->set_rows({{"Channels", std::to_string(lib.favorites(iptv::Kind::Live).size()), false},
                     {"Movies", std::to_string(lib.favorites(iptv::Kind::Movie).size()), false},
                     {"Series", std::to_string(lib.favorites(iptv::Kind::Series).size()), false}},
                    true);
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter || k.key == Key::Right) {
      switch (list_->selected()) {
        case 0: app_.nav->push(make_live_screen(app_, "#fav")); break;
        case 1: app_.nav->push(make_grid_screen(app_, "Favorite movies", app_.library->favorites(iptv::Kind::Movie))); break;
        default: app_.nav->push(make_grid_screen(app_, "Favorite series", app_.library->favorites(iptv::Kind::Series))); break;
      }
      return true;
    }
    return list_->handle_key(k);
  }

 private:
  Header header_;
  std::unique_ptr<ListView> list_;
};

// ---------- History ----------

class HistoryScreen : public Screen {
 public:
  explicit HistoryScreen(App& app) : Screen(app), header_(root_, app.fonts, "Recently watched") {
    header_.set_hint("d remove \xC2\xB7 c clear");
    list_ = std::make_unique<ListView>(root_, app.fonts, 2, 20, 316, 150);
    list_->set_empty_text("Nothing watched yet");
  }

  void on_show() override { rebuild(true); }

  bool on_key(const KeyEvent& k) override {
    const auto& h = app_.library->history();
    const int i = list_->selected();
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter && i >= 0 && i < static_cast<int>(h.size())) {
      const iptv::Entry e = h[static_cast<size_t>(i)].entry;
      if (e.kind == iptv::Kind::Live) {
        std::vector<iptv::Entry> chans;
        int at = 0;
        for (const auto& x : h) {
          if (x.entry.kind != iptv::Kind::Live) continue;
          if (x.entry.key() == e.key()) at = static_cast<int>(chans.size());
          chans.push_back(x.entry);
        }
        open_entry(app_, e, chans, at);
      } else if (e.kind == iptv::Kind::Episode) {
        open_entry(app_, e, {e}, 0);
      } else {
        open_entry(app_, e, {e}, 0);
      }
      return true;
    }
    if (k.key == Key::Char && k.ch == 'd' && i >= 0 && i < static_cast<int>(h.size())) {
      app_.library->remove_history(h[static_cast<size_t>(i)].entry.key());
      rebuild(true);
      return true;
    }
    if (k.key == Key::Char && k.ch == 'c') {
      if (app_.now - clear_at_ < 3000) {
        app_.library->clear_history();
        rebuild(false);
        app_.toast->show("History cleared", Toast::Kind::Info);
      } else {
        clear_at_ = app_.now;
        app_.toast->show("Press c again to clear the history", Toast::Kind::Warning, 2500);
      }
      return true;
    }
    return list_->handle_key(k);
  }

 private:
  void rebuild(bool keep) {
    std::vector<ListView::Row> rows;
    const time_t now = std::time(nullptr);
    for (const auto& h : app_.library->history()) {
      std::string name = h.entry.kind == iptv::Kind::Episode ? h.entry.series_name + " " + iptv::episode_label(h.entry) : h.entry.name;
      std::string right;
      if (h.entry.kind == iptv::Kind::Live) right = "TV \xC2\xB7 " + iptv::day_text(h.when, now);
      else if (h.finished()) right = "\xE2\x9C\x93";
      else right = std::to_string(h.percent()) + "% \xC2\xB7 " + iptv::day_text(h.when, now);
      rows.push_back({name, right, false});
    }
    list_->set_rows(std::move(rows), keep);
  }

  Header header_;
  std::unique_ptr<ListView> list_;
  uint32_t clear_at_ = 0;
};

// ---------- Search ----------

class SearchScreen : public Screen {
 public:
  explicit SearchScreen(App& app) : Screen(app), header_(root_, app.fonts, "Search") {
    header_.set_hint("Tab: results \xC2\xB7 Esc back");
    field_ = std::make_unique<TextField>(root_, app.fonts, 6, 20, 308, "Channel, film or show");
    field_->set_focused(true);
    list_ = std::make_unique<ListView>(root_, app.fonts, 2, 60, 316, 110);
    list_->set_empty_text("Loading the catalogue...");
    list_->set_focused(false);
    load();
  }

  bool wants_text() const override { return in_field_; }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      if (!in_field_) set_field(true);
      else app_.nav->pop();
      return true;
    }
    if (in_field_) {
      if (k.key == Key::Tab || k.key == Key::Down || k.key == Key::Enter) {
        if (!results_.empty()) set_field(false);
        return true;
      }
      if (field_->handle_key(k)) due_ = app_.now + 250;
      return true;
    }
    if (k.key == Key::Tab || (k.key == Key::Up && list_->selected() == 0)) {
      set_field(true);
      return true;
    }
    if (k.key == Key::Enter) {
      const int i = list_->selected();
      if (i >= 0 && i < static_cast<int>(results_.size())) {
        // Channels zap through the other channels found.
        std::vector<iptv::Entry> same;
        int at = 0;
        for (const auto& r : results_) {
          if (r.kind != results_[static_cast<size_t>(i)].kind) continue;
          if (r.key() == results_[static_cast<size_t>(i)].key()) at = static_cast<int>(same.size());
          same.push_back(r);
        }
        open_entry(app_, results_[static_cast<size_t>(i)], same, at);
      }
      return true;
    }
    if (k.key == Key::Char && k.ch == 'h') {
      const int i = list_->selected();
      if (i >= 0 && i < static_cast<int>(results_.size())) {
        const bool on = app_.library->toggle_favorite(results_[static_cast<size_t>(i)]);
        app_.toast->show(on ? "Added to favorites" : "Removed from favorites", Toast::Kind::Info, 1500);
      }
      return true;
    }
    return list_->handle_key(k);
  }

  void tick(uint32_t now) override {
    if (due_ && now >= due_) {
      due_ = 0;
      search();
    }
  }

 private:
  void set_field(bool on) {
    in_field_ = on;
    field_->set_focused(on);
    list_->set_focused(!on);
  }

  void load() {
    // The full lists, once per profile (the source keeps them). Films and shows can be big.
    auto src = app_.source;
    const bool hide = app_.config.hide_adult;
    app_.bulk->run(
        alive_,
        [src, hide] {
          std::vector<iptv::Entry> all;
          std::string err;
          for (iptv::Kind k : {iptv::Kind::Live, iptv::Kind::Movie, iptv::Kind::Series}) {
            auto r = src->all(k);
            if (!r.ok()) {
              err = r.error.message;
              continue;
            }
            std::set<std::string> adult;
            if (hide) {
              auto cats = src->categories(k);
              if (cats.ok())
                for (const auto& c : cats.value) if (iptv::looks_adult(c.name)) adult.insert(c.id);
            }
            for (auto& e : r.value) if (!adult.count(e.category_id)) all.push_back(std::move(e));
          }
          if (all.empty() && !err.empty()) return iptv::Result<std::vector<iptv::Entry>>::fail(iptv::ErrorKind::Network, err);
          return iptv::Result<std::vector<iptv::Entry>>::of(std::move(all));
        },
        [this](iptv::Result<std::vector<iptv::Entry>> r) {
          if (!r.ok()) {
            app_.error(r.error);
            list_->set_empty_text("Could not load the catalogue");
            return;
          }
          catalogue_ = std::move(r.value);
          lowered_.clear();
          lowered_.reserve(catalogue_.size());
          for (const auto& e : catalogue_) lowered_.push_back(iptv::fold(e.name));
          loaded_ = true;
          list_->set_empty_text("Type to search " + std::to_string(catalogue_.size()) + " titles");
          search();
        });
  }

  void search() {
    if (!loaded_) return;
    const std::string q = iptv::fold(field_->text());
    results_.clear();
    std::vector<ListView::Row> rows;
    if (q.size() >= 2) {
      // Titles that start with it first, then the ones that contain it.
      std::vector<size_t> starts, contains;
      for (size_t i = 0; i < lowered_.size(); ++i) {
        const size_t p = lowered_[i].find(q);
        if (p == std::string::npos) continue;
        if (p == 0) starts.push_back(i);
        else contains.push_back(i);
        if (starts.size() >= 150) break;
      }
      for (const auto* v : {&starts, &contains}) {
        for (size_t i : *v) {
          if (results_.size() >= 150) break;
          results_.push_back(catalogue_[i]);
        }
      }
      for (const auto& e : results_) {
        std::string right = kind_tag(e.kind);
        if (e.year > 0) right = std::to_string(e.year) + " \xC2\xB7 " + right;
        rows.push_back({e.name, right, false});
      }
      list_->set_empty_text("Nothing found for \"" + field_->text() + "\"");
    } else {
      list_->set_empty_text("Type to search " + std::to_string(catalogue_.size()) + " titles");
    }
    list_->set_rows(std::move(rows));
  }

  Header header_;
  std::unique_ptr<TextField> field_;
  std::unique_ptr<ListView> list_;
  std::vector<iptv::Entry> catalogue_, results_;
  std::vector<std::string> lowered_;
  bool loaded_ = false;
  bool in_field_ = true;
  uint32_t due_ = 0;
};

// ---------- Settings ----------

class SettingsScreen : public Screen {
 public:
  explicit SettingsScreen(App& app) : Screen(app), header_(root_, app.fonts, "Settings") {
    header_.set_hint("v" SMARTZEROS_VERSION);
    list_ = std::make_unique<ListView>(root_, app.fonts, 2, 20, 316, 150);
    rebuild();
  }

  void on_show() override { rebuild(); }

  void tick(uint32_t now) override {
    if (now - last_check_ > 2000) {
      last_check_ = now;
      if (app_.monitor_connected() != monitor_) rebuild();
    }
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    const bool cycle = k.key == Key::Left || k.key == Key::Right;
    if (!(k.key == Key::Enter || cycle)) return list_->handle_key(k);
    const int dir = k.key == Key::Left ? -1 : 1;
    const int i = list_->selected();
    if (i < 0 || i >= static_cast<int>(rows_.size())) return true;
    auto& c = app_.config;
    switch (rows_[static_cast<size_t>(i)]) {
      case Row::Format: c.live_format = c.live_format == store::LiveFormat::Ts ? store::LiveFormat::Hls : store::LiveFormat::Ts; break;
      case Row::Buffer: c.buffer = static_cast<store::Buffer>((static_cast<int>(c.buffer) + 3 + dir) % 3); break;
      case Row::Decoding: c.processor_only = !c.processor_only; break;
      case Row::Output: {
        static const store::Output order[] = {store::Output::Auto, store::Output::Lcd, store::Output::Hdmi};
        int at = 0;
        for (int j = 0; j < 3; ++j) if (order[j] == c.output) at = j;
        c.output = order[(at + 3 + dir) % 3];
        break;
      }
      case Row::HdmiSound: c.hdmi_sound_on_monitor = !c.hdmi_sound_on_monitor; break;
      case Row::Autoplay: c.autoplay_next = !c.autoplay_next; break;
      case Row::EpgShift:
        c.epg_offset_min = std::clamp(c.epg_offset_min + dir * 30, -720, 720);
        if (app_.source) app_.source->set_epg_offset(c.epg_offset_min);
        break;
      case Row::Clock: c.clock_24h = !c.clock_24h; break;
      case Row::Adult: c.hide_adult = !c.hide_adult; break;
      case Row::Account:
        if (!cycle && app_.source) app_.nav->push(make_account_screen(app_));
        return true;
      case Row::Profiles:
        if (!cycle) app_.leave_profile();
        return true;
      case Row::ClearHistory:
        if (cycle || !app_.library) return true;
        if (app_.now - clear_at_ < 3000) {
          app_.library->clear_history();
          app_.toast->show("History cleared", Toast::Kind::Info);
        } else {
          clear_at_ = app_.now;
          app_.toast->show("Press Enter again to clear the history", Toast::Kind::Warning, 2500);
        }
        return true;
      default: return true;
    }
    app_.save();
    rebuild();
    return true;
  }

 private:
  enum class Row { Format, Buffer, Decoding, Output, HdmiSound, Monitor, Autoplay, EpgShift, Clock, Adult, Account, Profiles, ClearHistory, Logs };

  void rebuild() {
    const auto& c = app_.config;
    static const char* buf[] = {"Small (starts fast)", "Normal", "Large (fewer stalls)"};
    monitor_ = app_.monitor_connected();
    player::HdmiConnector hc;
    const bool found = player::find_connected_hdmi(hc);
    std::string monitor = monitor_ ? "Connected" : "Not connected";
    if (found && !hc.best_mode.empty()) monitor += " (" + hc.best_mode + ")";
    const char* out = c.output == store::Output::Auto ? "Auto (HDMI if plugged in)" : c.output == store::Output::Hdmi ? "HDMI monitor" : "Cardputer screen";
    char shift[32];
    std::snprintf(shift, sizeof(shift), "%+d:%02d h", c.epg_offset_min / 60, std::abs(c.epg_offset_min % 60));
    const std::string arrows_l = "\xE2\x97\x80 ", arrows_r = " \xE2\x96\xB6";
    rows_ = {Row::Format, Row::Buffer, Row::Decoding, Row::Output, Row::HdmiSound, Row::Monitor, Row::Autoplay,
             Row::EpgShift, Row::Clock, Row::Adult, Row::Account, Row::Profiles, Row::ClearHistory, Row::Logs};
    list_->set_rows({{"Live stream format", c.live_format == store::LiveFormat::Hls ? "HLS (.m3u8)" : "MPEG-TS (.ts)", false},
                     {"Buffer", arrows_l + buf[static_cast<int>(c.buffer)] + arrows_r, false},
                     {"HDMI video decoding", c.processor_only ? "Processor only" : "Automatic", false},
                     {"Play videos on", arrows_l + out + arrows_r, false},
                     {"HDMI sound", c.hdmi_sound_on_monitor ? "Monitor speakers" : "Cardputer speaker", false},
                     {"HDMI monitor", monitor, true},
                     {"Play next episode", c.autoplay_next ? "On" : "Off", false},
                     {"TV guide time shift", arrows_l + std::string(shift) + arrows_r, false},
                     {"Clock", c.clock_24h ? "24 hours" : "12 hours", false},
                     {"Adult categories", c.hide_adult ? "Hidden" : "Shown", false},
                     {"Account info", app_.source ? app_.source->profile().name : "", false},
                     {"Switch profile", "", false},
                     {"Clear watch history", "", false},
                     {"Logs", app_.dir, true}},
                    true);
  }

  Header header_;
  std::unique_ptr<ListView> list_;
  std::vector<Row> rows_;
  bool monitor_ = false;
  uint32_t last_check_ = 0;
  uint32_t clear_at_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_favorites_screen(App& app) { return std::make_unique<FavoritesScreen>(app); }
std::unique_ptr<Screen> make_history_screen(App& app) { return std::make_unique<HistoryScreen>(app); }
std::unique_ptr<Screen> make_search_screen(App& app) { return std::make_unique<SearchScreen>(app); }
std::unique_ptr<Screen> make_settings_screen(App& app) { return std::make_unique<SettingsScreen>(app); }

}  // namespace smartzeros::ui
