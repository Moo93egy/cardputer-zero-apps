// Library grid (poster wall), a season's episodes, and an album's tracks.
#include <ctime>
#include <memory>

#include "core/log.h"
#include "platform/platform.h"
#include "ui/app.h"
#include "ui/rows.h"

namespace finch::ui {
namespace {

// Loads a paged list in the background; shared by the grid and the lists below.
class Pager {
 public:
  Pager(App& app, Worker::Alive alive, Loader loader) : app_(app), alive_(std::move(alive)), loader_(std::move(loader)) {}
  std::vector<jf::Item> items;
  int total = -1;
  bool loading = false;
  std::function<void()> on_loaded;
  std::function<void(const jf::Error&)> on_error;

  bool done() const { return total >= 0 && static_cast<int>(items.size()) >= total; }

  void more(int limit = 100) {
    if (loading || done()) return;
    loading = true;
    auto client = app_.client;
    auto loader = loader_;
    const int start = static_cast<int>(items.size());
    app_.api->run(
        alive_, [client, loader, start, limit] { return loader(*client, start, limit); },
        [this, start](jf::Result<jf::ItemPage> r) {
          loading = false;
          if (!r.ok()) {
            if (total < 0) total = 0;
            app_.error(r.error);
            if (on_error) on_error(r.error);
            return;
          }
          if (start != static_cast<int>(items.size())) return;
          total = r.value.total;
          if (r.value.items.empty()) total = static_cast<int>(items.size());
          for (auto& it : r.value.items) items.push_back(std::move(it));
          if (on_loaded) on_loaded();
        });
  }

  void reload() {
    if (loading) return;
    loading = true;
    auto client = app_.client;
    auto loader = loader_;
    const int count = std::max(100, std::min(static_cast<int>(items.size()), 300));
    app_.api->run(
        alive_, [client, loader, count] { return loader(*client, 0, count); },
        [this](jf::Result<jf::ItemPage> r) {
          loading = false;
          if (!r.ok() || r.value.items.empty()) return;
          items = std::move(r.value.items);
          total = r.value.total;
          if (on_loaded) on_loaded();
        });
  }

 private:
  App& app_;
  Worker::Alive alive_;
  Loader loader_;
};

// ---------- Grid ----------

class GridScreen : public Screen {
 public:
  GridScreen(App& app, std::string title, Loader loader, Shape shape)
      : Screen(app), title_(std::move(title)), shape_(shape), pager_(app, alive_, std::move(loader)) {
    cell_w_ = 48;
    cell_h_ = shape == Shape::Square ? 48 : 72;
    const int grid_w = cols_ * cell_w_ + (cols_ - 1) * gap_;
    x0_ = (platform::kScreenW - grid_w) / 2;
    const int pitch = cell_h_ + gap_;
    rows_shown_ = (platform::kScreenH - kGridTop + pitch - 1) / pitch;
    full_rows_ = std::max(1, (platform::kScreenH - kGridTop + gap_) / pitch);

    name_ = make_label(root_, app.fonts.bold, color::kText, title_);
    lv_obj_set_pos(name_, 6, 3);
    lv_obj_set_width(name_, 236);
    lv_label_set_long_mode(name_, LV_LABEL_LONG_MODE_DOTS);
    count_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_align(count_, LV_ALIGN_TOP_RIGHT, -6, 5);
    lib_ = make_label(root_, app.fonts.small, color::kAccent, title_);
    lv_obj_set_pos(lib_, 6, 20);
    info_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(info_, 220);
    lv_label_set_long_mode(info_, LV_LABEL_LONG_MODE_DOTS);

    for (int i = 0; i < cols_ * rows_shown_; ++i) {
      auto c = std::make_unique<Card>(root_, app.fonts, cell_w_, cell_h_, 0);
      cards_.push_back(std::move(c));
    }
    empty_ = make_label(root_, app.fonts.normal, color::kDim, "Loading...");
    lv_obj_align(empty_, LV_ALIGN_CENTER, 0, 16);

    pager_.on_loaded = [this] { redraw(); };
    pager_.on_error = [this](const jf::Error& e) { lv_label_set_text(empty_, ("Could not load this library.\n" + e.message).c_str()); };
    pager_.more();
    redraw();
  }

  void on_show() override {
    if (shown_ && !pager_.items.empty()) pager_.reload();  // watched marks may have changed
    shown_ = true;
  }

  bool on_key(const KeyEvent& k) override {
    const int n = static_cast<int>(pager_.items.size());
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (n == 0) return true;
    int s = sel_;
    switch (k.key) {
      case Key::Left: s = std::max(0, sel_ - 1); break;
      case Key::Right: s = std::min(n - 1, sel_ + 1); break;
      case Key::Up: s = sel_ >= cols_ ? sel_ - cols_ : sel_; break;
      case Key::Down: s = std::min(n - 1, sel_ + cols_); if (sel_ / cols_ == (n - 1) / cols_) s = sel_; break;
      case Key::PageUp: s = std::max(0, sel_ - cols_ * 2); break;
      case Key::PageDown: s = std::min(n - 1, sel_ + cols_ * 2); break;
      case Key::Home: s = 0; break;
      case Key::End: s = n - 1; break;
      case Key::Enter: open_item(app_, pager_.items[static_cast<size_t>(sel_)], pager_.items, sel_); return true;
      case Key::Char:
        if (k.ch != ' ') s = jump(k.ch);
        break;
      default: return false;
    }
    if (s != sel_) {
      sel_ = s;
      redraw();
    }
    if (sel_ >= n - cols_ * 3) pager_.more();
    return true;
  }

  void tick(uint32_t) override {
    if (app_.images->generation() != image_gen_) {
      image_gen_ = app_.images->generation();
      for (auto& c : cards_) c->refresh(*app_.images);
    }
  }

 private:
  static constexpr int kGridTop = 38;

  int jump(char c) {
    const char want = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const int n = static_cast<int>(pager_.items.size());
    for (int step = 1; step <= n; ++step) {
      const int i = (sel_ + step) % n;
      const std::string& t = pager_.items[static_cast<size_t>(i)].name;
      size_t p = 0;
      while (p < t.size() && !std::isalnum(static_cast<unsigned char>(t[p]))) ++p;
      if (p < t.size() && std::tolower(static_cast<unsigned char>(t[p])) == want) return i;
    }
    return sel_;
  }

  void redraw() {
    const int n = static_cast<int>(pager_.items.size());
    sel_ = std::clamp(sel_, 0, std::max(0, n - 1));
    const int row = sel_ / cols_;
    if (row < top_row_) top_row_ = row;
    if (row > top_row_ + full_rows_ - 1) top_row_ = row - full_rows_ + 1;
    for (int i = 0; i < static_cast<int>(cards_.size()); ++i) {
      Card& c = *cards_[static_cast<size_t>(i)];
      const int idx = top_row_ * cols_ + i;
      if (idx >= n) {
        c.set_visible(false);
        continue;
      }
      const int r = i / cols_, col = i % cols_;
      c.set_pos(x0_ + col * (cell_w_ + gap_), kGridTop + r * (cell_h_ + gap_));
      const jf::Item& it = pager_.items[static_cast<size_t>(idx)];
      c.set(it, card_ref(it, shape_), "", "");
      c.set_selected(idx == sel_);
      c.set_visible(true);
      c.refresh(*app_.images);
    }
    if (n == 0) {
      if (pager_.done()) lv_label_set_text(empty_, "Nothing here yet.");
      lv_obj_remove_flag(empty_, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(count_, "");
      lv_label_set_text(info_, "");
      return;
    }
    lv_obj_add_flag(empty_, LV_OBJ_FLAG_HIDDEN);
    const jf::Item& cur = pager_.items[static_cast<size_t>(sel_)];
    lv_label_set_text(name_, cur.name.c_str());
    lv_label_set_text(count_, (std::to_string(sel_ + 1) + " / " + std::to_string(std::max(pager_.total, n))).c_str());
    std::string info = jf::info_line(cur);
    if (cur.type == "Series" && cur.user.unplayed_count > 0) {
      info += (info.empty() ? "" : " \xC2\xB7 ") + std::to_string(cur.user.unplayed_count) + " unwatched";
    }
    lv_label_set_text(info_, info.c_str());
    lv_obj_update_layout(lib_);
    lv_obj_set_pos(info_, 6 + lv_obj_get_width(lib_) + 8, 20);
  }

  std::string title_;
  Shape shape_;
  Pager pager_;
  lv_obj_t* name_;
  lv_obj_t* count_;
  lv_obj_t* lib_;
  lv_obj_t* info_;
  lv_obj_t* empty_;
  std::vector<std::unique_ptr<Card>> cards_;
  int cols_ = 6, gap_ = 5, cell_w_ = 48, cell_h_ = 72, x0_ = 3;
  int rows_shown_ = 2, full_rows_ = 1;
  int sel_ = 0, top_row_ = 0;
  bool shown_ = false;
  uint32_t image_gen_ = 0;
};

// ---------- Episodes of a season ----------

class EpisodesScreen : public Screen {
 public:
  EpisodesScreen(App& app, jf::Item season)
      : Screen(app),
        header_(root_, app.fonts, (season.series_name.empty() ? "" : season.series_name + "  \xC2\xB7  ") + season.name),
        season_(std::move(season)),
        pager_(app, alive_, loader_for(season_.id)) {
    for (int i = 0; i < kSlots; ++i) {
      Slot s;
      const int y = 20 + i * kRowH;
      s.box = lv_obj_create(root_);
      lv_obj_remove_style_all(s.box);
      lv_obj_set_size(s.box, 312, kRowH - 2);
      lv_obj_set_pos(s.box, 4, y);
      lv_obj_set_style_radius(s.box, 4, 0);
      lv_obj_set_style_bg_color(s.box, lv_color_hex(0x203040), 0);
      lv_obj_remove_flag(s.box, LV_OBJ_FLAG_SCROLLABLE);
      s.card = std::make_unique<Card>(s.box, app.fonts, 80, 45, 0);
      s.card->set_pos(3, 2);
      s.title = make_label(s.box, app.fonts.bold, color::kText, "");
      lv_obj_set_pos(s.title, 90, 3);
      lv_obj_set_width(s.title, 216);
      lv_label_set_long_mode(s.title, LV_LABEL_LONG_MODE_DOTS);
      s.sub = make_label(s.box, app.fonts.small, color::kDim, "");
      lv_obj_set_pos(s.sub, 90, 19);
      lv_obj_set_width(s.sub, 216);
      lv_label_set_long_mode(s.sub, LV_LABEL_LONG_MODE_DOTS);
      s.over = make_label(s.box, app.fonts.small, 0x7A7A7A, "");
      lv_obj_set_pos(s.over, 90, 33);
      lv_obj_set_width(s.over, 216);
      lv_label_set_long_mode(s.over, LV_LABEL_LONG_MODE_DOTS);
      slots_.push_back(std::move(s));
    }
    empty_ = make_label(root_, app.fonts.normal, color::kDim, "Loading...");
    lv_obj_align(empty_, LV_ALIGN_CENTER, 0, 8);
    pager_.on_loaded = [this] {
      if (!pager_.done()) pager_.more();
      // Start on the first episode not watched yet, as Jellyfin does.
      if (!placed_) {
        placed_ = true;
        for (int i = 0; i < static_cast<int>(pager_.items.size()); ++i) {
          if (!pager_.items[static_cast<size_t>(i)].user.played) {
            sel_ = i;
            break;
          }
        }
      }
      redraw();
    };
    pager_.more();
    redraw();
  }

  void on_show() override {
    if (shown_ && !pager_.items.empty()) pager_.reload();
    shown_ = true;
  }

  bool on_key(const KeyEvent& k) override {
    const int n = static_cast<int>(pager_.items.size());
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (n == 0) return true;
    int s = sel_;
    switch (k.key) {
      case Key::Up: s = sel_ == 0 && !k.repeat ? n - 1 : std::max(0, sel_ - 1); break;
      case Key::Down: s = sel_ == n - 1 && !k.repeat ? 0 : std::min(n - 1, sel_ + 1); break;
      case Key::Left:
      case Key::PageUp: s = std::max(0, sel_ - kSlots); break;
      case Key::Right:
      case Key::PageDown: s = std::min(n - 1, sel_ + kSlots); break;
      case Key::Home: s = 0; break;
      case Key::End: s = n - 1; break;
      case Key::Enter: app_.nav->push(make_detail_screen(app_, pager_.items[static_cast<size_t>(sel_)])); return true;
      default: return false;
    }
    sel_ = s;
    redraw();
    return true;
  }

  void tick(uint32_t) override {
    if (app_.images->generation() != image_gen_) {
      image_gen_ = app_.images->generation();
      for (auto& s : slots_) s.card->refresh(*app_.images);
    }
  }

 private:
  static constexpr int kSlots = 3;
  static constexpr int kRowH = 50;

  static Loader loader_for(const std::string& season_id) {
    return [season_id](jf::Client& c, int start, int limit) {
      jf::ItemQuery q;
      q.parent_id = season_id;
      q.sort_by = "ParentIndexNumber,IndexNumber,SortName";
      q.start = start;
      q.limit = limit;
      return c.items(q);
    };
  }

  void redraw() {
    const int n = static_cast<int>(pager_.items.size());
    sel_ = std::clamp(sel_, 0, std::max(0, n - 1));
    if (sel_ < top_) top_ = sel_;
    if (sel_ >= top_ + kSlots) top_ = sel_ - kSlots + 1;
    for (int i = 0; i < kSlots; ++i) {
      Slot& s = slots_[static_cast<size_t>(i)];
      const int idx = top_ + i;
      if (idx >= n) {
        lv_obj_add_flag(s.box, LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      lv_obj_remove_flag(s.box, LV_OBJ_FLAG_HIDDEN);
      const jf::Item& it = pager_.items[static_cast<size_t>(idx)];
      s.card->set(it, jf::landscape_ref(it), "", "");
      s.card->refresh(*app_.images);
      lv_label_set_text(s.title, jf::list_label(it).c_str());
      std::string sub = jf::runtime_text(it.runtime_ticks);
      if (it.user.played) sub += (sub.empty() ? "" : "  \xC2\xB7  ") + std::string("Watched");
      else if (it.user.position_ticks > 0) sub += (sub.empty() ? "" : "  \xC2\xB7  ") + std::string("Resume at ") + jf::format_ticks(it.user.position_ticks);
      if (it.community_rating > 0) {
        char buf[24];
        std::snprintf(buf, sizeof(buf), "  \xC2\xB7  \xE2\x98\x85 %.1f", it.community_rating);
        sub += buf;
      }
      lv_label_set_text(s.sub, sub.c_str());
      lv_label_set_text(s.over, it.overview.c_str());
      lv_obj_set_style_bg_opa(s.box, idx == sel_ ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    if (n == 0) {
      if (pager_.done()) lv_label_set_text(empty_, "No episodes.");
      lv_obj_remove_flag(empty_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(empty_, LV_OBJ_FLAG_HIDDEN);
      header_.set_hint(std::to_string(sel_ + 1) + "/" + std::to_string(n));
    }
  }

  struct Slot {
    lv_obj_t* box = nullptr;
    std::unique_ptr<Card> card;
    lv_obj_t* title = nullptr;
    lv_obj_t* sub = nullptr;
    lv_obj_t* over = nullptr;
  };
  Header header_;
  jf::Item season_;
  Pager pager_;
  std::vector<Slot> slots_;
  lv_obj_t* empty_;
  int sel_ = 0, top_ = 0;
  bool placed_ = false;
  bool shown_ = false;
  uint32_t image_gen_ = 0;
};

// ---------- Album ----------

class AlbumScreen : public Screen {
 public:
  AlbumScreen(App& app, jf::Item album) : Screen(app), album_(std::move(album)), pager_(app, alive_, loader_for(album_.id)) {
    art_ = std::make_unique<Card>(root_, app.fonts, 96, 96, 0);
    art_->set_pos(8, 8);
    art_->set(album_, jf::poster_ref(album_), "", "");
    art_->refresh(*app.images);

    lv_obj_t* title = make_label(root_, app.fonts.bold, color::kText, album_.name);
    lv_obj_set_pos(title, 8, 108);
    lv_obj_set_width(title, 98);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_max_height(title, 32, 0);
    lv_obj_t* artist = make_label(root_, app.fonts.small, color::kAccent, album_.album_artist);
    lv_obj_set_pos(artist, 8, 140);
    lv_obj_set_width(artist, 98);
    lv_label_set_long_mode(artist, LV_LABEL_LONG_MODE_DOTS);
    meta_ = make_label(root_, app.fonts.small, color::kDim, album_.year > 0 ? std::to_string(album_.year) : "");
    lv_obj_set_pos(meta_, 8, 154);

    list_ = std::make_unique<ListView>(root_, app.fonts, 110, 4, 208, 164);
    list_->set_empty_text("Loading...");
    pager_.on_loaded = [this] {
      if (!pager_.done()) pager_.more();
      std::vector<ListView::Row> rows;
      int64_t total = 0;
      for (const auto& it : pager_.items) {
        rows.push_back({jf::list_label(it), it.runtime_ticks > 0 ? jf::format_ticks(it.runtime_ticks) : "", false});
        total += it.runtime_ticks;
      }
      list_->set_rows(std::move(rows), true);
      if (pager_.items.empty()) list_->set_empty_text("No tracks.");
      std::string meta = album_.year > 0 ? std::to_string(album_.year) + "  \xC2\xB7  " : "";
      meta += std::to_string(pager_.items.size()) + " tracks";
      if (total > 0) meta += "  \xC2\xB7  " + jf::runtime_text(total);
      lv_label_set_text(meta_, meta.c_str());
    };
    pager_.more();
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter && !pager_.items.empty()) {
      const int i = list_->selected();
      open_item(app_, pager_.items[static_cast<size_t>(i)], pager_.items, i);
      return true;
    }
    if (k.key == Key::Char && k.ch == ' ' && app_.playback->active() && !app_.playback->is_video()) {
      app_.nav->push(make_player_screen(app_));
      return true;
    }
    return list_->handle_key(k);
  }

  void tick(uint32_t) override {
    if (app_.images->generation() != image_gen_) {
      image_gen_ = app_.images->generation();
      art_->refresh(*app_.images);
    }
  }

 private:
  static Loader loader_for(const std::string& id) {
    return [id](jf::Client& c, int start, int limit) {
      jf::ItemQuery q;
      q.parent_id = id;
      q.sort_by = "ParentIndexNumber,IndexNumber,SortName";
      q.start = start;
      q.limit = limit;
      return c.items(q);
    };
  }

  jf::Item album_;
  Pager pager_;
  std::unique_ptr<Card> art_;
  std::unique_ptr<ListView> list_;
  lv_obj_t* meta_;
  uint32_t image_gen_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_grid_screen(App& app, const std::string& title, Loader loader, Shape shape) {
  return std::make_unique<GridScreen>(app, title, std::move(loader), shape);
}
std::unique_ptr<Screen> make_episodes_screen(App& app, const jf::Item& season) {
  return std::make_unique<EpisodesScreen>(app, season);
}
std::unique_ptr<Screen> make_album_screen(App& app, const jf::Item& album) {
  return std::make_unique<AlbumScreen>(app, album);
}

}  // namespace finch::ui
