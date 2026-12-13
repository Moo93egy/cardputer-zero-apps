// Home, Jellyfin style: a toolbar, then rows of cards (My Media, Continue Watching, Next Up,
// Latest Movies / Shows / Music). The focused row sits at the top; Up from the first row reaches
// the toolbar (Search, Favorites, Settings).
#include <csignal>
#include <cstdlib>
#include <memory>

#include "core/log.h"
#include "platform/platform.h"
#include "core/arabic_keys.h"
#include "ui/app.h"
#include "ui/rows.h"

namespace finch::ui {
namespace {

constexpr int kTop = 24;  // rows start under the toolbar

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app) : Screen(app) {
    build_toolbar();
    rows_box_ = lv_obj_create(root_);
    lv_obj_remove_style_all(rows_box_);
    lv_obj_set_size(rows_box_, platform::kScreenW, platform::kScreenH - kTop);
    lv_obj_set_pos(rows_box_, 0, kTop);
    lv_obj_remove_flag(rows_box_, LV_OBJ_FLAG_SCROLLABLE);

    status_ = make_label(root_, app.fonts.normal, color::kDim, "Loading your media...");
    lv_obj_set_width(status_, 280);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(status_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(status_, LV_ALIGN_CENTER, 0, 10);

    build_mini_player();
  }

  void on_show() override { load(); }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      if (std::getenv("FINCH_NO_QUIT")) return true;  // stress tests: stay in the app
      if (app_.now - esc_at_ < 2000) {
        std::raise(SIGTERM);  // the main loop quits cleanly (saves, reports the stop)
      } else {
        esc_at_ = app_.now;
        app_.toast->show("Press Esc again to quit", Toast::Kind::Info, 1800);
      }
      return true;
    }
    if (k.key == Key::Char && k.ch == '/') {
      app_.nav->push(make_search_screen(app_));
      return true;
    }
    if (k.key == Key::Char && k.ch == ' ' && app_.playback->active() && !app_.playback->is_video()) {
      app_.nav->push(make_player_screen(app_));
      return true;
    }
    if (failed_ && k.key == Key::Enter && !in_toolbar_) {
      load();
      return true;
    }
    if (in_toolbar_) return toolbar_key(k);
    if (rows_.empty()) {
      if (k.key == Key::Up) set_toolbar(true);
      return true;
    }
    CardRow& row = *rows_[static_cast<size_t>(focus_)];
    switch (k.key) {
      case Key::Up:
        if (focus_ == 0) set_toolbar(true);
        else focus_row(focus_ - 1);
        return true;
      case Key::Down:
        if (focus_ + 1 < static_cast<int>(rows_.size())) focus_row(focus_ + 1);
        return true;
      case Key::Enter:
        if (const jf::Item* it = row.current()) open_item(app_, *it, row.items(), row.selected());
        return true;
      default: {
        const bool used = row.handle_key(k);
        if (used) row.refresh(*app_.images);
        return used;
      }
    }
  }

  void tick(uint32_t now) override {
    if (app_.images->generation() != image_gen_) {
      image_gen_ = app_.images->generation();
      for (auto& r : rows_) r->refresh(*app_.images);
    }
    if (now - last_np_ > 500) {
      last_np_ = now;
      update_mini_player();
    }
  }

 private:
  enum class RowKind { Libraries, Resume, NextUp, Latest };

  // ---- toolbar ----
  void build_toolbar() {
    lv_obj_t* badge = make_badge(root_, app_.fonts, 16);
    lv_obj_set_pos(badge, 8, 4);
    lv_obj_t* name = make_label(root_, app_.fonts.bold, color::kText, "Finch");
    lv_obj_set_pos(name, 29, 4);
    lv_obj_t* server = make_label(root_, app_.fonts.small, color::kDim, app_.config.server_name.c_str());
    lv_obj_set_width(server, 120);
    lv_label_set_long_mode(server, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(server, 72, 6);

    struct Def {
      const char* text;
      bool avatar;
    };
    std::string initial = app_.config.user_name.empty() ? "?" : cz::arabic::first_char(app_.config.user_name);
    if (!initial.empty() && initial[0] >= 'a' && initial[0] <= 'z') initial[0] = static_cast<char>(initial[0] - 32);
    const Def defs[] = {{"/", false}, {"\xE2\x99\xA5", false}, {initial.c_str(), true}};  // search, heart, avatar
    int x = platform::kScreenW - 3 * 22 - 4;
    for (const auto& d : defs) {
      lv_obj_t* b = lv_obj_create(root_);
      lv_obj_remove_style_all(b);
      lv_obj_set_size(b, 18, 18);
      lv_obj_set_pos(b, x, 3);
      lv_obj_set_style_radius(b, 9, 0);
      lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
      if (d.avatar) style_gradient(b);
      else lv_obj_set_style_bg_color(b, lv_color_hex(0x303030), 0);
      lv_obj_set_style_outline_color(b, lv_color_hex(0xFFFFFF), 0);
      lv_obj_set_style_outline_pad(b, 1, 0);
      lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_t* l = make_label(b, app_.fonts.bold, 0xFFFFFF, d.text);
      lv_obj_center(l);
      tools_.push_back(b);
      x += 22;
    }
    // The search glyph: a small ring with a handle drawn from two objects (no icon font needed).
    lv_obj_t* lbl = lv_obj_get_child(tools_[0], 0);
    lv_obj_add_flag(lbl, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t* ring = lv_obj_create(tools_[0]);
    lv_obj_remove_style_all(ring);
    lv_obj_set_size(ring, 8, 8);
    lv_obj_set_style_radius(ring, 4, 0);
    lv_obj_set_style_border_width(ring, 2, 0);
    lv_obj_set_style_border_color(ring, lv_color_white(), 0);
    lv_obj_set_pos(ring, 3, 3);
    lv_obj_t* handle = lv_obj_create(tools_[0]);
    lv_obj_remove_style_all(handle);
    lv_obj_set_size(handle, 4, 4);
    lv_obj_set_style_bg_color(handle, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(handle, 1, 0);
    lv_obj_set_pos(handle, 10, 10);

    tool_label_ = make_label(root_, app_.fonts.small, color::kAccent, "");
    lv_obj_align(tool_label_, LV_ALIGN_TOP_RIGHT, -76, 6);
    lv_obj_add_flag(tool_label_, LV_OBJ_FLAG_HIDDEN);
  }

  void set_toolbar(bool on) {
    in_toolbar_ = on;
    if (!rows_.empty()) rows_[static_cast<size_t>(focus_)]->set_focused(!on);
    draw_toolbar();
  }

  void draw_toolbar() {
    static const char* names[] = {"Search", "Favorites", "Settings"};
    for (int i = 0; i < static_cast<int>(tools_.size()); ++i) {
      const bool sel = in_toolbar_ && i == tool_sel_;
      lv_obj_set_style_outline_width(tools_[static_cast<size_t>(i)], sel ? 2 : 0, 0);
      if (i < 2) lv_obj_set_style_bg_color(tools_[static_cast<size_t>(i)], lv_color_hex(sel ? color::kAccent : 0x303030), 0);
    }
    if (in_toolbar_) {
      lv_label_set_text(tool_label_, names[tool_sel_]);
      lv_obj_remove_flag(tool_label_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(tool_label_, LV_OBJ_FLAG_HIDDEN);
    }
  }

  bool toolbar_key(const KeyEvent& k) {
    switch (k.key) {
      case Key::Left: tool_sel_ = std::max(0, tool_sel_ - 1); draw_toolbar(); return true;
      case Key::Right: tool_sel_ = std::min(2, tool_sel_ + 1); draw_toolbar(); return true;
      case Key::Down: set_toolbar(false); return true;
      case Key::Enter:
        if (tool_sel_ == 0) app_.nav->push(make_search_screen(app_));
        else if (tool_sel_ == 1) open_favorites();
        else app_.nav->push(make_settings_screen(app_));
        return true;
      default: return true;
    }
  }

  void open_favorites() {
    jf::ItemQuery q;
    q.recursive = true;
    q.filters = "IsFavorite";
    q.include_types = "Movie,Series,Episode,MusicAlbum,MusicArtist,BoxSet";
    app_.nav->push(make_grid_screen(app_, "Favorites", [q](jf::Client& c, int start, int limit) {
      jf::ItemQuery x = q;
      x.start = start;
      x.limit = limit;
      return c.items(x);
    }, Shape::Portrait));
  }

  // ---- mini player (music keeps playing while browsing) ----
  void build_mini_player() {
    mini_ = lv_obj_create(root_);
    lv_obj_remove_style_all(mini_);
    lv_obj_set_size(mini_, platform::kScreenW, 20);
    lv_obj_set_pos(mini_, 0, platform::kScreenH - 20);
    lv_obj_set_style_bg_color(mini_, lv_color_hex(0x202020), 0);
    lv_obj_set_style_bg_opa(mini_, LV_OPA_COVER, 0);
    lv_obj_remove_flag(mini_, LV_OBJ_FLAG_SCROLLABLE);
    mini_bar_ = lv_obj_create(mini_);
    lv_obj_remove_style_all(mini_bar_);
    lv_obj_set_height(mini_bar_, 2);
    lv_obj_set_pos(mini_bar_, 0, 0);
    style_gradient(mini_bar_, true);
    mini_text_ = make_label(mini_, app_.fonts.small, color::kText, "");
    lv_obj_set_width(mini_text_, 250);
    lv_label_set_long_mode(mini_text_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(mini_text_, LV_ALIGN_LEFT_MID, 8, 1);
    lv_obj_t* hint = make_label(mini_, app_.fonts.small, color::kDim, "Space");
    lv_obj_align(hint, LV_ALIGN_RIGHT_MID, -8, 1);
    lv_obj_add_flag(mini_, LV_OBJ_FLAG_HIDDEN);
  }

  void update_mini_player() {
    Playback& pb = *app_.playback;
    const bool show = pb.active() && !pb.is_video();
    if (!show) {
      lv_obj_add_flag(mini_, LV_OBJ_FLAG_HIDDEN);
      return;
    }
    const jf::Item& it = pb.current();
    std::string t = std::string(pb.state().paused ? LV_SYMBOL_PAUSE "  " : LV_SYMBOL_PLAY "  ") + it.name;
    const std::string artist = it.artists.empty() ? it.album_artist : it.artists.front();
    if (!artist.empty()) t += "  \xC2\xB7  " + artist;
    lv_label_set_text(mini_text_, t.c_str());
    const double dur = pb.state().duration_s > 0 ? pb.state().duration_s : it.runtime_ticks / 1e7;
    const int w = dur > 0 ? static_cast<int>(platform::kScreenW * std::min(1.0, pb.state().position_s / dur)) : 0;
    lv_obj_set_width(mini_bar_, std::max(1, w));
    lv_obj_remove_flag(mini_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(mini_);
  }

  // ---- data ----
  void load() {
    if (loading_) return;
    loading_ = true;
    auto client = app_.client;
    struct Latest {
      std::string title;
      Shape shape;
      jf::Result<jf::ItemPage> page;
    };
    struct Home {
      jf::Result<jf::ItemPage> views, resume, next;
      std::vector<Latest> latest;
    };
    app_.api->run(
        alive_,
        [client] {
          Home h;
          h.views = client->views();
          if (!h.views.ok()) return h;
          h.resume = client->resume(16);
          h.next = client->next_up(16);
          int n = 0;
          for (const auto& v : h.views.value.items) {
            if (n >= 4) break;
            Shape shape = Shape::Portrait;
            if (v.collection_type == "music") shape = Shape::Square;
            else if (v.collection_type != "movies" && v.collection_type != "tvshows") continue;
            Latest l{"Latest " + v.name, shape, client->latest(v.id, 16)};
            if (l.page.ok() && !l.page.value.items.empty()) h.latest.push_back(std::move(l));
            ++n;
          }
          return h;
        },
        [this](Home h) {
          loading_ = false;
          if (!h.views.ok()) {
            failed_ = true;
            lv_label_set_text(status_, ("Could not reach the server.\n" + h.views.error.message + "\nEnter: try again").c_str());
            lv_obj_remove_flag(status_, LV_OBJ_FLAG_HIDDEN);
            app_.error(h.views.error);
            return;
          }
          failed_ = false;
          // Keep the focus on the same kind of row after a refresh (coming back from the player).
          const RowKind old_kind = kinds_.empty() ? RowKind::Libraries : kinds_[static_cast<size_t>(focus_)];
          std::vector<int> old_sel;
          for (auto& r : rows_) old_sel.push_back(r->selected());
          rows_.clear();
          kinds_.clear();
          add_row(RowKind::Libraries, "My Media", Shape::Landscape, 1, h.views.value.items);
          if (h.resume.ok() && !h.resume.value.items.empty()) {
            add_row(RowKind::Resume, "Continue Watching", Shape::Landscape, 2, h.resume.value.items);
          }
          if (h.next.ok() && !h.next.value.items.empty()) {
            add_row(RowKind::NextUp, "Next Up", Shape::Landscape, 2, h.next.value.items);
          }
          for (auto& l : h.latest) add_row(RowKind::Latest, l.title, l.shape, 2, l.page.value.items);
          // Default focus: Continue Watching when there is something to resume (the usual reason to open the app).
          int want = 0;
          for (int i = 0; i < static_cast<int>(kinds_.size()); ++i) {
            if (kinds_[static_cast<size_t>(i)] == (shown_once_ ? old_kind : RowKind::Resume)) {
              want = i;
              break;
            }
          }
          if (shown_once_ && want < static_cast<int>(old_sel.size()) && kinds_[static_cast<size_t>(want)] == old_kind) {
            rows_[static_cast<size_t>(want)]->select(old_sel[static_cast<size_t>(want)]);
          }
          shown_once_ = true;
          lv_obj_add_flag(status_, LV_OBJ_FLAG_HIDDEN);
          focus_row(want);
        });
  }

  void add_row(RowKind kind, const std::string& title, Shape shape, int lines, std::vector<jf::Item> items) {
    int w = 54, h = 81;
    if (shape == Shape::Landscape) w = 96, h = 54;
    if (shape == Shape::Square) w = 72, h = 72;
    auto row = std::make_unique<CardRow>(rows_box_, app_.fonts, title, shape, lines, w, h);
    if (kind == RowKind::Libraries) {
      row->captions = [](const jf::Item& it) { return std::make_pair(it.name, std::string()); };
    }
    row->set_items(std::move(items));
    rows_.push_back(std::move(row));
    kinds_.push_back(kind);
  }

  void focus_row(int i) {
    if (rows_.empty()) return;
    i = std::clamp(i, 0, static_cast<int>(rows_.size()) - 1);
    if (focus_ < static_cast<int>(rows_.size())) rows_[static_cast<size_t>(focus_)]->set_focused(false);
    focus_ = i;
    in_toolbar_ = false;
    draw_toolbar();
    int y = 0;
    for (int r = 0; r < static_cast<int>(rows_.size()); ++r) {
      CardRow& row = *rows_[static_cast<size_t>(r)];
      if (r < focus_ || y >= platform::kScreenH - kTop) {
        row.set_visible(false);
        continue;
      }
      row.set_y(y);
      row.set_visible(true);
      y += row.height();
    }
    rows_[static_cast<size_t>(focus_)]->set_focused(true);
    for (auto& r : rows_) r->refresh(*app_.images);
  }

  lv_obj_t* rows_box_;
  lv_obj_t* status_;
  lv_obj_t* tool_label_ = nullptr;
  std::vector<lv_obj_t*> tools_;
  lv_obj_t* mini_ = nullptr;
  lv_obj_t* mini_bar_ = nullptr;
  lv_obj_t* mini_text_ = nullptr;
  std::vector<std::unique_ptr<CardRow>> rows_;
  std::vector<RowKind> kinds_;
  int focus_ = 0;
  int tool_sel_ = 0;
  bool in_toolbar_ = false;
  bool loading_ = false;
  bool failed_ = false;
  bool shown_once_ = false;
  uint32_t image_gen_ = 0;
  uint32_t last_np_ = 0;
  uint32_t esc_at_ = 0x80000000u;
};

}  // namespace

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }

}  // namespace finch::ui
