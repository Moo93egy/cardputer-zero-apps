// The dashboard: a menu on the left (Live TV, Movies, Series, Catch-up, Favorites, Recent, Search,
// Settings, Profiles) and, on the right, what that part holds for this profile: the channels and
// films last watched, favorites, account days left.
#include <csignal>
#include <cstdlib>
#include <memory>

#include "core/log.h"
#include "platform/platform.h"
#include "ui/app.h"

namespace smartzeros::ui {
namespace {

constexpr int kTop = 22;
constexpr int kRailW = 112;
constexpr int kPanelX = kRailW + 6;
constexpr int kCards = 3;

enum class Item { Live, Movies, Series, Catchup, Favorites, Recent, Search, Settings, Profiles };

struct MenuDef {
  Item item;
  const char* name;
  uint32_t tint;
};

const MenuDef kMenu[] = {
    {Item::Live, "Live TV", 0xE5342A},     {Item::Movies, "Movies", 0xF5A623},   {Item::Series, "Series", 0xD9480F},
    {Item::Catchup, "Catch-up", 0x3FB9A0}, {Item::Favorites, "Favorites", 0xE5534B}, {Item::Recent, "Recent", 0x8B95A3},
    {Item::Search, "Search", 0x6CA0DC},    {Item::Settings, "Settings", 0x8B95A3}, {Item::Profiles, "Profiles", 0x8B95A3},
};
constexpr int kMenuCount = static_cast<int>(sizeof(kMenu) / sizeof(kMenu[0]));

class DashboardScreen : public Screen {
 public:
  explicit DashboardScreen(App& app) : Screen(app) {
    build_top();
    // Menu rail.
    lv_obj_t* rail = lv_obj_create(root_);
    lv_obj_remove_style_all(rail);
    lv_obj_set_size(rail, kRailW, platform::kScreenH - kTop);
    lv_obj_set_pos(rail, 0, kTop);
    lv_obj_set_style_bg_color(rail, lv_color_hex(color::kPanel), 0);
    lv_obj_set_style_bg_opa(rail, LV_OPA_COVER, 0);
    lv_obj_remove_flag(rail, LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < kVisible; ++i) {
      Slot s;
      s.box = lv_obj_create(rail);
      lv_obj_remove_style_all(s.box);
      lv_obj_set_size(s.box, kRailW - 6, 15);
      lv_obj_set_pos(s.box, 3, 2 + i * 16);
      lv_obj_set_style_radius(s.box, 3, 0);
      lv_obj_set_style_bg_opa(s.box, LV_OPA_COVER, 0);
      lv_obj_remove_flag(s.box, LV_OBJ_FLAG_SCROLLABLE);
      s.dot = lv_obj_create(s.box);
      lv_obj_remove_style_all(s.dot);
      lv_obj_set_size(s.dot, 4, 9);
      lv_obj_set_style_radius(s.dot, 2, 0);
      lv_obj_set_style_bg_opa(s.dot, LV_OPA_COVER, 0);
      lv_obj_align(s.dot, LV_ALIGN_LEFT_MID, 4, 0);
      s.label = make_label(s.box, app.fonts.normal, color::kText, "");
      lv_obj_align(s.label, LV_ALIGN_LEFT_MID, 13, 0);
      slots_.push_back(s);
    }

    // Right panel.
    panel_title_ = make_label(root_, app.fonts.title, color::kText, "");
    lv_obj_set_pos(panel_title_, kPanelX, kTop + 2);
    panel_sub_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(panel_sub_, kPanelX, kTop + 24);
    lv_obj_set_width(panel_sub_, platform::kScreenW - kPanelX - 4);
    lv_label_set_long_mode(panel_sub_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(panel_sub_, lv_font_get_line_height(lv_obj_get_style_text_font(panel_sub_, LV_PART_MAIN)));
    row_title_ = make_label(root_, app.fonts.small, color::kAccent, "");
    lv_obj_set_pos(row_title_, kPanelX, kTop + 40);
    for (int i = 0; i < kCards; ++i) {
      auto c = std::make_unique<Card>(root_, app.fonts, 62, 70, 1);
      c->set_pos(kPanelX + i * 67, kTop + 56);
      c->set_visible(false);
      cards_.push_back(std::move(c));
    }
    help_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(help_, platform::kScreenW - kPanelX - 6);
    lv_label_set_long_mode(help_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(help_, kPanelX, kTop + 58);
    redraw();
  }

  void on_show() override { redraw(); }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      if (in_cards_) {
        set_in_cards(false);
        return true;
      }
      if (std::getenv("SMARTZEROS_NO_QUIT")) return true;
      if (app_.now - esc_at_ < 2000) std::raise(SIGTERM);
      esc_at_ = app_.now;
      app_.toast->show("Press Esc again to quit", Toast::Kind::Info, 1800);
      return true;
    }
    if (k.key == Key::Char && k.ch == '/') {
      app_.nav->push(make_search_screen(app_));
      return true;
    }
    if (k.key == Key::Char && k.ch == ' ' && app_.playback->active()) {
      app_.nav->push(make_player_screen(app_));
      return true;
    }
    if (in_cards_) {
      switch (k.key) {
        case Key::Left:
          if (card_sel_ == 0) set_in_cards(false);
          else {
            --card_sel_;
            draw_cards();
          }
          return true;
        case Key::Right:
          if (card_sel_ + 1 < static_cast<int>(shown_.size())) {
            ++card_sel_;
            draw_cards();
          }
          return true;
        case Key::Up:
        case Key::Down: set_in_cards(false); return on_key(k);
        case Key::Enter: open_card(); return true;
        default: return true;
      }
    }
    switch (k.key) {
      case Key::Up: sel_ = (sel_ + kMenuCount - 1) % kMenuCount; redraw(); return true;
      case Key::Down: sel_ = (sel_ + 1) % kMenuCount; redraw(); return true;
      case Key::Right:
        if (!shown_.empty()) set_in_cards(true);
        return true;
      case Key::Enter: open(kMenu[sel_].item); return true;
      default: return true;
    }
  }

  void tick(uint32_t now) override {
    if (app_.images->generation() != image_gen_) {
      image_gen_ = app_.images->generation();
      for (auto& c : cards_) c->refresh(*app_.images);
    }
    if (now - last_clock_ > 1000) {
      last_clock_ = now;
      lv_label_set_text(clock_, app_.clock(std::time(nullptr)).c_str());
    }
  }

 private:
  static constexpr int kVisible = 9;

  struct Slot {
    lv_obj_t* box;
    lv_obj_t* dot;
    lv_obj_t* label;
  };

  void build_top() {
    lv_obj_t* bar = lv_obj_create(root_);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, platform::kScreenW, kTop);
    lv_obj_set_style_bg_color(bar, lv_color_hex(color::kBg), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* line = lv_obj_create(bar);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, platform::kScreenW, 2);
    lv_obj_align(line, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    style_gradient(line, true);
    lv_obj_t* badge = make_badge(bar, app_.fonts, 16);
    lv_obj_set_pos(badge, 5, 2);
    lv_obj_t* name = make_label(bar, app_.fonts.bold, color::kText, "SmartZeros");
    lv_obj_set_pos(name, 25, 2);
    std::string who = app_.source ? app_.source->profile().name : "";
    lv_obj_t* prof = make_label(bar, app_.fonts.small, color::kDim, who);
    lv_obj_update_layout(name);
    const int32_t prof_x = 25 + lv_obj_get_width(name) + 6;
    lv_obj_set_width(prof, 204 - prof_x);
    lv_label_set_long_mode(prof, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(prof, lv_font_get_line_height(lv_obj_get_style_text_font(prof, LV_PART_MAIN)));
    lv_obj_set_pos(prof, prof_x, 4);
    clock_ = make_label(bar, app_.fonts.bold, color::kText, app_.clock(std::time(nullptr)));
    lv_obj_align(clock_, LV_ALIGN_TOP_RIGHT, -5, 2);
    std::string days;
    if (app_.account.expires > 0) {
      const long d = static_cast<long>((app_.account.expires - std::time(nullptr)) / 86400);
      days = d >= 0 ? std::to_string(d) + "d left" : "expired";
    }
    lv_obj_t* exp = make_label(bar, app_.fonts.small, color::kDim, days);
    lv_obj_align(exp, LV_ALIGN_TOP_RIGHT, -48, 4);
  }

  void redraw() {
    const int first = std::clamp(sel_ - kVisible + 1, 0, std::max(0, kMenuCount - kVisible));
    for (int i = 0; i < kVisible; ++i) {
      Slot& s = slots_[static_cast<size_t>(i)];
      const int idx = first + i;
      if (idx >= kMenuCount) {
        lv_obj_add_flag(s.box, LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      lv_obj_remove_flag(s.box, LV_OBJ_FLAG_HIDDEN);
      const bool on = idx == sel_;
      lv_label_set_text(s.label, kMenu[idx].name);
      lv_obj_set_style_text_font(s.label, on ? app_.fonts.bold : app_.fonts.normal, 0);
      lv_obj_set_style_text_color(s.label, lv_color_hex(on && !in_cards_ ? 0x1A1208 : color::kText), 0);
      if (on && !in_cards_) style_gradient(s.box, true);
      else {
        lv_obj_set_style_bg_grad_dir(s.box, LV_GRAD_DIR_NONE, 0);
        lv_obj_set_style_bg_color(s.box, lv_color_hex(on ? color::kSelect : color::kPanel), 0);
      }
      lv_obj_set_style_bg_color(s.dot, lv_color_hex(on && !in_cards_ ? 0x1A1208 : kMenu[idx].tint), 0);
    }
    fill_panel();
  }

  void fill_panel() {
    const Item it = kMenu[sel_].item;
    shown_.clear();
    std::string title = kMenu[sel_].name, sub, row, help;
    const auto& hist = app_.library ? app_.library->history() : std::vector<store::HistoryItem>{};
    auto from_history = [&](iptv::Kind kind, size_t max) {
      for (const auto& h : hist) {
        if (h.entry.kind == kind && shown_.size() < max) shown_.push_back({h.entry, h.percent()});
      }
    };
    auto from_favorites = [&](iptv::Kind kind) {
      if (!app_.library) return;
      for (auto& e : app_.library->favorites(kind)) {
        if (shown_.size() < kCards) shown_.push_back({e, 0});
      }
    };
    const iptv::Account& a = app_.account;
    switch (it) {
      case Item::Live:
        sub = a.live_count > 0 ? std::to_string(a.live_count) + " channels with the TV guide" : "Channels by category, with the TV guide";
        from_history(iptv::Kind::Live, kCards);
        row = "Last watched";
        if (shown_.empty()) {
          from_favorites(iptv::Kind::Live);
          row = "Favorites";
        }
        help = "Pick a category, then a channel. Up/Down in the player changes channel; g opens the guide.";
        break;
      case Item::Movies:
        sub = a.movie_count > 0 ? std::to_string(a.movie_count) + " films" : "Films by category, with posters";
        from_history(iptv::Kind::Movie, kCards);
        row = "Continue watching";
        if (shown_.empty()) {
          from_favorites(iptv::Kind::Movie);
          row = "Favorites";
        }
        help = "Browse by category, see the details and resume where you stopped.";
        break;
      case Item::Series:
        sub = a.series_count > 0 ? std::to_string(a.series_count) + " shows" : "Shows, seasons and episodes";
        // The shows of the episodes watched last.
        for (const auto& h : hist) {
          if (h.entry.kind != iptv::Kind::Episode || shown_.size() >= kCards) continue;
          bool dup = false;
          for (const auto& s : shown_) dup = dup || s.entry.series_id == h.entry.series_id;
          if (!dup) shown_.push_back({h.entry, h.percent()});
        }
        row = "Continue watching";
        if (shown_.empty()) {
          from_favorites(iptv::Kind::Series);
          row = "Favorites";
        }
        help = "Pick a show, then a season. Episodes play on into the next one.";
        break;
      case Item::Catchup:
        sub = "Programmes from the last days";
        help = app_.source && app_.source->is_xtream()
                   ? "Channels with an archive are listed. Pick a day and a programme to watch it now."
                   : "Works with playlists that mark channels with catchup=... and have a TV guide.";
        break;
      case Item::Favorites: {
        const size_t n = app_.library ? app_.library->favorites(iptv::Kind::Live).size() + app_.library->favorites(iptv::Kind::Movie).size() +
                                            app_.library->favorites(iptv::Kind::Series).size()
                                      : 0;
        sub = std::to_string(n) + " saved";
        from_favorites(iptv::Kind::Live);
        from_favorites(iptv::Kind::Movie);
        from_favorites(iptv::Kind::Series);
        row = "Saved";
        help = "Press f on a channel, film or show to save it here.";
        break;
      }
      case Item::Recent:
        sub = std::to_string(hist.size()) + " watched";
        for (const auto& h : hist) if (shown_.size() < kCards) shown_.push_back({h.entry, h.percent()});
        row = "Watched last";
        help = "Everything you played, newest first.";
        break;
      case Item::Search:
        sub = "Channels, films and shows";
        help = "Type a name. Press / anywhere on this page to search.";
        break;
      case Item::Settings:
        sub = std::string("Live streams as ") + (app_.config.live_format == store::LiveFormat::Hls ? "HLS" : "MPEG-TS") +
              (app_.config.hide_adult ? ", adult hidden" : "");
        help = "Player, HDMI output, guide time shift, parental filter, history.";
        break;
      case Item::Profiles:
        sub = app_.source ? app_.source->profile().name : "";
        help = "Switch to another provider or add one. Enter here shows this account first.";
        break;
    }
    lv_label_set_text(panel_title_, title.c_str());
    lv_label_set_text(panel_sub_, sub.c_str());
    lv_label_set_text(row_title_, shown_.empty() ? "" : row.c_str());
    lv_label_set_text(help_, shown_.empty() ? help.c_str() : "");
    card_sel_ = std::clamp(card_sel_, 0, std::max(0, static_cast<int>(shown_.size()) - 1));
    draw_cards();
  }

  void draw_cards() {
    for (int i = 0; i < kCards; ++i) {
      Card& c = *cards_[static_cast<size_t>(i)];
      if (i >= static_cast<int>(shown_.size())) {
        c.set_visible(false);
        continue;
      }
      const Shown& s = shown_[static_cast<size_t>(i)];
      std::string cap = s.entry.kind == iptv::Kind::Episode ? s.entry.series_name : s.entry.name;
      if (s.entry.kind == iptv::Kind::Episode) cap += " " + iptv::episode_label(s.entry).substr(0, iptv::episode_label(s.entry).find(" \xC2\xB7"));
      c.set(s.entry.kind == iptv::Kind::Episode ? s.entry.series_name : s.entry.name, image_of(s.entry), cap, "", s.progress,
            s.entry.kind == iptv::Kind::Live ? "LIVE" : "");
      c.set_selected(in_cards_ && i == card_sel_);
      c.set_visible(true);
      c.refresh(*app_.images);
    }
  }

  void set_in_cards(bool on) {
    in_cards_ = on;
    if (on) card_sel_ = 0;
    redraw();
  }

  void open_card() {
    if (card_sel_ >= static_cast<int>(shown_.size())) return;
    const iptv::Entry e = shown_[static_cast<size_t>(card_sel_)].entry;
    if (e.kind == iptv::Kind::Movie) {
      app_.nav->push(make_movie_screen(app_, e));
    } else if (e.kind == iptv::Kind::Episode) {
      // Back into the show, where the season and the next episode are.
      iptv::Entry show;
      show.kind = iptv::Kind::Series;
      show.id = e.series_id;
      show.name = e.series_name;
      show.image = e.image;
      show.category_id = e.category_id;
      app_.nav->push(make_series_screen(app_, show));
    } else {
      std::vector<iptv::Entry> list;
      for (const auto& s : shown_) list.push_back(s.entry);
      open_entry(app_, e, list, card_sel_);
    }
  }

  void open(Item it) {
    switch (it) {
      case Item::Live: app_.nav->push(make_live_screen(app_)); break;
      case Item::Movies: app_.nav->push(make_categories_screen(app_, iptv::Kind::Movie)); break;
      case Item::Series: app_.nav->push(make_categories_screen(app_, iptv::Kind::Series)); break;
      case Item::Catchup: app_.nav->push(make_catchup_screen(app_)); break;
      case Item::Favorites: app_.nav->push(make_favorites_screen(app_)); break;
      case Item::Recent: app_.nav->push(make_history_screen(app_)); break;
      case Item::Search: app_.nav->push(make_search_screen(app_)); break;
      case Item::Settings: app_.nav->push(make_settings_screen(app_)); break;
      case Item::Profiles: app_.leave_profile(); break;
    }
  }

  struct Shown {
    iptv::Entry entry;
    int progress = 0;
  };

  std::vector<Slot> slots_;
  std::vector<std::unique_ptr<Card>> cards_;
  std::vector<Shown> shown_;
  lv_obj_t* clock_ = nullptr;
  lv_obj_t* panel_title_;
  lv_obj_t* panel_sub_;
  lv_obj_t* row_title_;
  lv_obj_t* help_;
  int sel_ = 0;
  int card_sel_ = 0;
  bool in_cards_ = false;
  uint32_t image_gen_ = 0;
  uint32_t last_clock_ = 0;
  uint32_t esc_at_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_dashboard_screen(App& app) { return std::make_unique<DashboardScreen>(app); }

}  // namespace smartzeros::ui
