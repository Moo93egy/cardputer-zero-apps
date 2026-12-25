// Movies and Series: the categories, poster walls, a film's page and a show's page (seasons and
// episodes).
#include <algorithm>
#include <cctype>
#include <memory>
#include <numeric>

#include "core/log.h"
#include "platform/platform.h"
#include "ui/app.h"

namespace smartzeros::ui {
namespace {

const char* kFav = "#fav";
const char* kWatching = "#watching";
const char* kRefresh = "#refresh";

const char* kind_title(iptv::Kind k) { return k == iptv::Kind::Movie ? "Movies" : "Series"; }

// ---------- Categories ----------

class CategoriesScreen : public Screen {
 public:
  CategoriesScreen(App& app, iptv::Kind kind) : Screen(app), header_(root_, app.fonts, kind_title(kind)), kind_(kind) {
    list_ = std::make_unique<ListView>(root_, app.fonts, 2, 20, 316, 150);
    list_->set_empty_text("Loading...");
    load();
  }

  void on_show() override {
    if (loaded_ && app_.source->revision(kind_) != revision_) load();  // refreshed on a poster wall
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter || k.key == Key::Right) {
      const int i = list_->selected();
      if (i < 0 || i >= static_cast<int>(ids_.size())) return true;
      const std::string& id = ids_[static_cast<size_t>(i)];
      if (id == kRefresh) {
        refresh();
      } else if (id == kFav) {
        app_.nav->push(make_grid_screen(app_, names_[static_cast<size_t>(i)], app_.library->favorites(kind_)));
      } else if (id == kWatching) {
        app_.nav->push(make_grid_screen(app_, "Continue watching", watching()));
      } else {
        app_.nav->push(make_grid_screen(app_, kind_, names_[static_cast<size_t>(i)], id));
      }
      return true;
    }
    if (list_->handle_key(k)) return true;
    if (k.key == Key::Char && k.ch == 'r') {
      refresh();
      return true;
    }
    if (k.key == Key::Char && std::isalpha(static_cast<unsigned char>(k.ch))) list_->jump_to_letter(k.ch);
    return true;
  }

 private:
  void load() {
    header_.set_hint("r refresh");
    revision_ = app_.source->revision(kind_);
    auto src = app_.source;
    const iptv::Kind kind = kind_;
    app_.api->run(
        alive_, [src, kind] { return src->categories(kind); },
        [this](iptv::Result<std::vector<iptv::Category>> r) {
          if (!r.ok()) {
            app_.error(r.error);
            list_->set_empty_text("Could not load the categories");
          }
          const int at = list_->selected();
          const std::string keep = loaded_ && at >= 0 && at < static_cast<int>(ids_.size()) ? ids_[static_cast<size_t>(at)] : "";
          loaded_ = true;
          ids_ = {iptv::kAllCategory, kFav};
          names_ = {std::string("All ") + (kind_ == iptv::Kind::Movie ? "films" : "shows"), "\xE2\x99\xA5 Favorites"};
          std::vector<ListView::Row> rows = {{names_[0], "", false}, {names_[1], std::to_string(app_.library->favorites(kind_).size()), false}};
          if (has_watching()) {
            ids_.push_back(kWatching);
            names_.push_back("Continue watching");
            rows.push_back({names_.back(), "", false});
          }
          ids_.push_back(kRefresh);
          names_.push_back("\xE2\x86\xBB Refresh the lists");
          rows.push_back({names_.back(), "", false});
          for (const auto& c : r.value) {
            if (app_.hidden_category(c.name)) continue;
            ids_.push_back(c.id);
            names_.push_back(c.name);
            rows.push_back({c.name, c.count > 0 ? std::to_string(c.count) : "", false});
          }
          list_->set_rows(std::move(rows));
          const auto it = std::find(ids_.begin(), ids_.end(), keep);
          if (it != ids_.end()) list_->select(static_cast<int>(it - ids_.begin()));
        });
  }

  void refresh() {
    if (refreshing_ || !loaded_) return;
    refreshing_ = true;
    header_.set_hint("Refreshing...");
    auto src = app_.source;
    const iptv::Kind kind = kind_;
    app_.api->run(
        alive_, [src, kind] { return src->refresh(kind, ""); },
        [this](iptv::Result<bool> r) {
          refreshing_ = false;
          if (!r.ok()) {
            header_.set_hint("r refresh");
            app_.error(r.error);
            return;
          }
          app_.toast->show(std::string(kind_title(kind_)) + " refreshed", Toast::Kind::Info, 1500);
          load();
        });
  }

  bool has_watching() const { return !watching().empty(); }

  std::vector<iptv::Entry> watching() const {
    std::vector<iptv::Entry> out;
    for (const auto& h : app_.library->history()) {
      if (kind_ == iptv::Kind::Movie && h.entry.kind == iptv::Kind::Movie && !h.finished()) out.push_back(h.entry);
      if (kind_ == iptv::Kind::Series && h.entry.kind == iptv::Kind::Episode) {
        bool dup = false;
        for (const auto& e : out) dup = dup || e.id == h.entry.series_id;
        if (dup) continue;
        iptv::Entry show;
        show.kind = iptv::Kind::Series;
        show.id = h.entry.series_id;
        show.name = h.entry.series_name;
        show.image = h.entry.image;
        show.category_id = h.entry.category_id;
        out.push_back(show);
      }
    }
    return out;
  }

  Header header_;
  iptv::Kind kind_;
  std::unique_ptr<ListView> list_;
  std::vector<std::string> ids_, names_;
  int revision_ = 0;
  bool loaded_ = false;
  bool refreshing_ = false;
};

// ---------- Poster wall ----------

class GridScreen : public Screen {
 public:
  GridScreen(App& app, iptv::Kind kind, std::string title, std::string category, std::vector<iptv::Entry> fixed, bool use_fixed)
      : Screen(app), kind_(kind), title_(std::move(title)), category_(use_fixed ? "" : std::move(category)) {
    const int grid_w = kCols * kCellW + (kCols - 1) * kGap;
    x0_ = (platform::kScreenW - grid_w) / 2;
    name_ = make_label(root_, app.fonts.bold, color::kText, title_);
    lv_obj_set_pos(name_, 6, 3);
    lv_obj_set_width(name_, 240);
    lv_label_set_long_mode(name_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(name_, lv_font_get_line_height(lv_obj_get_style_text_font(name_, LV_PART_MAIN)));
    count_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_align(count_, LV_ALIGN_TOP_RIGHT, -6, 5);
    info_ = make_label(root_, app.fonts.small, color::kAccent, title_);
    lv_obj_set_pos(info_, 6, 20);
    lv_obj_set_width(info_, kInfoW);
    hint_ = make_label(root_, app.fonts.small, color::kDim, "");
    show_hint();
    lv_label_set_long_mode(info_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(info_, lv_font_get_line_height(lv_obj_get_style_text_font(info_, LV_PART_MAIN)));
    for (int i = 0; i < kCols * 2; ++i) cards_.push_back(std::make_unique<Card>(root_, app.fonts, kCellW, kCellH, 0));
    empty_ = make_label(root_, app.fonts.normal, color::kDim, "Loading...");
    lv_obj_align(empty_, LV_ALIGN_CENTER, 0, 16);
    // Over the title while searching. Its own label stays above the edge of the screen.
    field_ = std::make_unique<TextField>(root_, app.fonts, 4, -15, 244, "");
    field_->set_visible(false);
    if (use_fixed) {
      original_ = std::move(fixed);
      loaded_ = true;
    } else {
      auto src = app.source;
      const std::string cat = category_;
      app.api->run(
          alive_, [src, kind, cat] { return src->entries(kind, cat); },
          [this](iptv::Result<std::vector<iptv::Entry>> r) {
            loaded_ = true;
            if (!r.ok()) {
              app_.error(r.error);
              lv_label_set_text(empty_, "Could not load this list");
              return;
            }
            original_ = std::move(r.value);
            all_ = original_;
            filter();
          });
    }
    all_ = original_;
    filter();
  }

  bool wants_text() const override { return in_field_; }

  void on_show() override { redraw(); }

  bool on_key(const KeyEvent& k) override {
    const int n = static_cast<int>(shown_.size());
    if (k.key == Key::Esc) {
      if (searching_) close_search();
      else app_.nav->pop();
      return true;
    }
    if (in_field_) {
      if (k.key == Key::Down || k.key == Key::Enter || k.key == Key::Tab) {
        if (n > 0) set_field(false);
      } else if (field_->handle_key(k)) {
        sel_ = top_row_ = 0;
        filter();
      }
      return true;
    }
    if (k.key == Key::Tab || (k.key == Key::Char && k.ch == '/')) {
      open_search();
      return true;
    }
    if (k.key == Key::Char && k.ch == 'r') {
      refresh();
      return true;
    }
    if (n == 0) return true;
    int s = sel_;
    switch (k.key) {
      case Key::Left: s = std::max(0, sel_ - 1); break;
      case Key::Right: s = std::min(n - 1, sel_ + 1); break;
      case Key::Up: s = sel_ >= kCols ? sel_ - kCols : sel_; break;
      case Key::Down: s = sel_ / kCols == (n - 1) / kCols ? sel_ : std::min(n - 1, sel_ + kCols); break;
      case Key::PageUp: s = std::max(0, sel_ - kCols * 2); break;
      case Key::PageDown: s = std::min(n - 1, sel_ + kCols * 2); break;
      case Key::Home: s = 0; break;
      case Key::End: s = n - 1; break;
      case Key::Enter: open_entry(app_, item(sel_), all_, shown_[static_cast<size_t>(sel_)]); return true;
      case Key::Char:
        if (k.ch == 'h') {
          const bool on = app_.library->toggle_favorite(item(sel_));
          app_.toast->show(on ? "Added to favorites" : "Removed from favorites", Toast::Kind::Info, 1500);
          redraw();
          return true;
        }
        if (k.ch == 's') {
          cycle_sort();
          return true;
        }
        if (std::isalnum(static_cast<unsigned char>(k.ch))) s = jump(k.ch);
        break;
      default: return false;
    }
    if (s != sel_) {
      sel_ = s;
      redraw();
    }
    return true;
  }

  void tick(uint32_t) override {
    if (app_.images->generation() != image_gen_) {
      image_gen_ = app_.images->generation();
      for (auto& c : cards_) c->refresh(*app_.images);
    }
  }

 private:
  static constexpr int kCols = 6;
  static constexpr int kCellW = 48;
  static constexpr int kCellH = 62;
  static constexpr int kGap = 5;
  static constexpr int kGridTop = 36;
  static constexpr int kInfoW = 190;  // beside the keys

  const iptv::Entry& item(int i) const { return all_[static_cast<size_t>(shown_[static_cast<size_t>(i)])]; }

  void show_hint() {
    lv_label_set_text(hint_, refreshing_          ? "Refreshing..."
                             : category_.empty() ? "/ search \xC2\xB7 h \xE2\x99\xA5"
                                                 : "/ search \xC2\xB7 h \xE2\x99\xA5 \xC2\xB7 r \xE2\x86\xBB");
    lv_obj_align(hint_, LV_ALIGN_TOP_RIGHT, -6, 20);
  }

  // The list from the server again; the title, the order and a search stay.
  void refresh() {
    if (refreshing_ || !loaded_) return;
    if (category_.empty()) {  // favorites, continue watching
      app_.toast->show("This list is always up to date", Toast::Kind::Info, 1500);
      return;
    }
    refreshing_ = true;
    show_hint();
    auto src = app_.source;
    const iptv::Kind kind = kind_;
    const std::string cat = category_;
    app_.api->run(
        alive_,
        [src, kind, cat] {
          const auto r = src->refresh(kind, cat);
          return r.ok() ? src->entries(kind, cat) : iptv::Result<std::vector<iptv::Entry>>::fail(r.error.kind, r.error.message, r.error.status);
        },
        [this](iptv::Result<std::vector<iptv::Entry>> r) {
          refreshing_ = false;
          show_hint();
          if (!r.ok()) {
            app_.error(r.error);
            return;
          }
          const std::string key = shown_.empty() ? "" : item(sel_).key();
          original_ = std::move(r.value);
          sort();
          filter();
          for (size_t i = 0; i < shown_.size(); ++i) {
            if (item(static_cast<int>(i)).key() != key) continue;
            sel_ = static_cast<int>(i);
            break;
          }
          redraw();
          app_.toast->show("Refreshed: " + std::to_string(all_.size()) + (kind_ == iptv::Kind::Movie ? " films" : " shows"), Toast::Kind::Info, 1500);
        });
  }

  void set_field(bool on) {
    in_field_ = on;
    field_->set_focused(on);
    redraw();
  }

  void open_search() {
    if (!loaded_ || all_.empty()) return;
    if (!searching_) {
      searching_ = true;
      lv_obj_add_flag(name_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_y(info_, 21);
      lv_obj_add_flag(hint_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_width(info_, 308);
      field_->set_visible(true);
    }
    set_field(true);
  }

  // The whole category again, on the title that was found.
  void close_search() {
    const int at = shown_.empty() ? 0 : shown_[static_cast<size_t>(sel_)];
    searching_ = in_field_ = false;
    field_->set_text("");
    field_->set_focused(false);
    field_->set_visible(false);
    lv_obj_remove_flag(name_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_y(info_, 20);
    lv_obj_remove_flag(hint_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(info_, kInfoW);
    sel_ = at;
    filter();
  }

  void filter() {
    if (searching_ && folded_.size() != all_.size()) {
      folded_.clear();
      folded_.reserve(all_.size());
      for (const auto& e : all_) folded_.push_back(iptv::fold(e.kind == iptv::Kind::Episode ? e.series_name + " " + e.name : e.name));
    }
    if (searching_) {
      shown_ = iptv::search_titles(folded_, field_->text());
    } else {
      shown_.resize(all_.size());
      std::iota(shown_.begin(), shown_.end(), 0);
    }
    redraw();
  }

  void cycle_sort() {
    static const char* names[] = {"Server order", "A to Z", "Newest added", "Best rated", "Year"};
    sort_ = (sort_ + 1) % 5;
    sort();
    sel_ = top_row_ = 0;
    app_.toast->show(std::string("Sorted: ") + names[sort_], Toast::Kind::Info, 1200);
    filter();
  }

  void sort() {
    all_ = original_;
    folded_.clear();
    auto by = [this](auto cmp) { std::stable_sort(all_.begin(), all_.end(), cmp); };
    switch (sort_) {
      case 1: by([](const iptv::Entry& a, const iptv::Entry& b) { return iptv::lower(a.name) < iptv::lower(b.name); }); break;
      case 2: by([](const iptv::Entry& a, const iptv::Entry& b) { return std::atoll(a.added.c_str()) > std::atoll(b.added.c_str()); }); break;
      case 3: by([](const iptv::Entry& a, const iptv::Entry& b) { return a.rating > b.rating; }); break;
      case 4: by([](const iptv::Entry& a, const iptv::Entry& b) { return a.year > b.year; }); break;
      default: break;
    }
  }

  int jump(char c) {
    const char want = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const int n = static_cast<int>(shown_.size());
    for (int step = 1; step <= n; ++step) {
      const int i = (sel_ + step) % n;
      const std::string& t = item(i).name;
      size_t p = 0;
      while (p < t.size() && !std::isalnum(static_cast<unsigned char>(t[p]))) ++p;
      if (p < t.size() && std::tolower(static_cast<unsigned char>(t[p])) == want) return i;
    }
    return sel_;
  }

  void redraw() {
    const int n = static_cast<int>(shown_.size());
    sel_ = std::clamp(sel_, 0, std::max(0, n - 1));
    const int row = sel_ / kCols;
    if (row < top_row_) top_row_ = row;
    if (row > top_row_ + 1) top_row_ = row - 1;
    for (int i = 0; i < static_cast<int>(cards_.size()); ++i) {
      Card& c = *cards_[static_cast<size_t>(i)];
      const int idx = top_row_ * kCols + i;
      if (idx >= n) {
        c.set_visible(false);
        continue;
      }
      const int r = i / kCols, col = i % kCols;
      c.set_pos(x0_ + col * (kCellW + kGap), kGridTop + r * (kCellH + kGap));
      const iptv::Entry& e = item(idx);
      int pct = 0;
      if (e.is_video_on_demand()) {
        if (const store::HistoryItem* h = app_.library->find(e.key())) pct = h->finished() ? 0 : h->percent();
      }
      c.set(e.kind == iptv::Kind::Episode ? e.series_name : e.name, image_of(e), "", "", pct,
            app_.library->is_favorite(e) ? "\xE2\x99\xA5" : "");
      c.set_selected(idx == sel_ && !in_field_);
      c.set_visible(true);
      c.refresh(*app_.images);
    }
    lv_label_set_text(count_, in_field_ ? (std::to_string(n) + " found").c_str()
                              : n > 0   ? (std::to_string(sel_ + 1) + " / " + std::to_string(n)).c_str()
                                        : "");
    if (n == 0) {
      lv_label_set_text(empty_, searching_ ? "Nothing found" : loaded_ ? "Nothing here yet" : "Loading...");
      lv_obj_remove_flag(empty_, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(info_, (searching_ ? "Search in " + title_ : title_).c_str());
      return;
    }
    lv_obj_add_flag(empty_, LV_OBJ_FLAG_HIDDEN);
    const iptv::Entry& cur = item(sel_);
    lv_label_set_text(name_, (cur.kind == iptv::Kind::Episode ? cur.series_name + " " + iptv::episode_label(cur) : cur.name).c_str());
    std::string info = iptv::info_line(cur);
    if (in_field_) info = "Search in " + title_ + " \xC2\xB7 Enter: to the results \xC2\xB7 Esc: close";
    else if (searching_) info = cur.name + (info.empty() ? "" : " \xC2\xB7 " + info);  // the field covers the name
    else if (info.empty()) info = title_;
    lv_label_set_text(info_, info.c_str());
  }

  iptv::Kind kind_;
  std::string title_;
  std::string category_;  // empty: a list kept on the Zero (favorites, continue watching)
  bool refreshing_ = false;
  std::vector<iptv::Entry> original_, all_;  // as the server sends them; sorted
  std::vector<int> shown_;                   // the ones on the wall, places in all_
  std::vector<std::string> folded_;          // titles of all_ for the search, made when it opens
  std::unique_ptr<TextField> field_;
  bool searching_ = false;
  bool in_field_ = false;
  std::vector<std::unique_ptr<Card>> cards_;
  lv_obj_t* name_;
  lv_obj_t* count_;
  lv_obj_t* info_;
  lv_obj_t* hint_;
  lv_obj_t* empty_;
  int x0_ = 0;
  int sel_ = 0;
  int top_row_ = 0;
  int sort_ = 0;
  bool loaded_ = false;
  uint32_t image_gen_ = 0;
};

// ---------- A film ----------

// Round-cornered buttons in a row; the focused one in the accent gradient.
class ButtonRow {
 public:
  ButtonRow(lv_obj_t* parent, const Fonts& f, int x, int y) : f_(f), parent_(parent), x_(x), y_(y) {}
  void set(const std::vector<std::string>& labels) {
    for (auto* b : boxes_) lv_obj_delete(b);
    boxes_.clear();
    int x = x_;
    for (const auto& l : labels) {
      lv_obj_t* b = lv_obj_create(parent_);
      lv_obj_remove_style_all(b);
      lv_obj_set_height(b, 20);
      lv_obj_set_width(b, LV_SIZE_CONTENT);
      lv_obj_set_style_pad_hor(b, 8, 0);
      lv_obj_set_style_radius(b, 10, 0);
      lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
      lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_t* t = make_label(b, f_.bold, color::kText, l);
      lv_obj_center(t);
      lv_obj_set_pos(b, x, y_);
      lv_obj_update_layout(b);
      x += lv_obj_get_width(b) + 5;
      boxes_.push_back(b);
    }
    sel_ = std::clamp(sel_, 0, std::max(0, static_cast<int>(boxes_.size()) - 1));
    draw();
  }
  int selected() const { return sel_; }
  void select(int i) {
    sel_ = std::clamp(i, 0, std::max(0, static_cast<int>(boxes_.size()) - 1));
    draw();
  }
  void set_focused(bool f) {
    focused_ = f;
    draw();
  }

 private:
  void draw() {
    for (int i = 0; i < static_cast<int>(boxes_.size()); ++i) {
      lv_obj_t* b = boxes_[static_cast<size_t>(i)];
      const bool on = focused_ && i == sel_;
      if (on) style_gradient(b, true);
      else {
        lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_NONE, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x2C3440), 0);
      }
      lv_obj_set_style_text_color(lv_obj_get_child(b, 0), lv_color_hex(on ? 0x1A1208 : color::kText), 0);
    }
  }
  const Fonts& f_;
  lv_obj_t* parent_;
  int x_, y_;
  std::vector<lv_obj_t*> boxes_;
  int sel_ = 0;
  bool focused_ = true;
};

class MovieScreen : public Screen {
 public:
  MovieScreen(App& app, iptv::Entry movie) : Screen(app), movie_(std::move(movie)) {
    poster_ = std::make_unique<Card>(root_, app.fonts, 72, 108, 0);
    poster_->set_pos(6, 6);
    title_ = make_label(root_, app.fonts.title, color::kText, "");
    lv_obj_set_width(title_, 230);
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(title_, lv_font_get_line_height(lv_obj_get_style_text_font(title_, LV_PART_MAIN)));
    lv_obj_set_pos(title_, 84, 4);
    info_ = make_label(root_, app.fonts.small, color::kAccent, "");
    lv_obj_set_width(info_, 230);
    lv_label_set_long_mode(info_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(info_, lv_font_get_line_height(lv_obj_get_style_text_font(info_, LV_PART_MAIN)));
    lv_obj_set_pos(info_, 84, 26);
    people_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(people_, 230);
    lv_label_set_long_mode(people_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(people_, lv_font_get_line_height(lv_obj_get_style_text_font(people_, LV_PART_MAIN)));
    lv_obj_set_pos(people_, 84, 41);
    plot_box_ = lv_obj_create(root_);
    lv_obj_remove_style_all(plot_box_);
    lv_obj_set_size(plot_box_, 230, 64);
    lv_obj_set_pos(plot_box_, 84, 58);
    lv_obj_set_scrollbar_mode(plot_box_, LV_SCROLLBAR_MODE_OFF);
    plot_ = make_label(plot_box_, app.fonts.small, color::kText, "");
    lv_obj_set_width(plot_, 228);
    lv_label_set_long_mode(plot_, LV_LABEL_LONG_MODE_WRAP);
    buttons_ = std::make_unique<ButtonRow>(root_, app.fonts, 6, 144);
    show();
    auto src = app.source;
    const iptv::Entry m = movie_;
    app.api->run(
        alive_, [src, m] { return src->movie_info(m); },
        [this](iptv::Result<iptv::Entry> r) {
          if (!r.ok()) return;
          movie_ = r.value;
          show();
        });
  }

  void on_show() override { show(); }

  bool on_key(const KeyEvent& k) override {
    switch (k.key) {
      case Key::Esc: app_.nav->pop(); return true;
      case Key::Left: buttons_->select(buttons_->selected() - 1); return true;
      case Key::Right: buttons_->select(buttons_->selected() + 1); return true;
      case Key::Up: lv_obj_scroll_by_bounded(plot_box_, 0, 28, LV_ANIM_OFF); return true;
      case Key::Down: lv_obj_scroll_by_bounded(plot_box_, 0, -28, LV_ANIM_OFF); return true;
      case Key::Enter: press(actions_[static_cast<size_t>(buttons_->selected())]); return true;
      case Key::Char:
        if (k.ch == 'h') press(Action::Favorite);
        else if (k.ch == ' ') press(actions_.front());
        return true;
      default: return false;
    }
  }

  void tick(uint32_t) override {
    if (app_.images->generation() != image_gen_) {
      image_gen_ = app_.images->generation();
      poster_->refresh(*app_.images);
    }
  }

 private:
  enum class Action { Resume, Play, Favorite };

  void show() {
    poster_->set(movie_.name, image_of(movie_), "", "");
    poster_->refresh(*app_.images);
    lv_label_set_text(title_, movie_.name.c_str());
    lv_label_set_text(info_, iptv::info_line(movie_).c_str());
    std::string people;
    if (!movie_.director.empty()) people = "Dir. " + movie_.director;
    if (!movie_.cast.empty()) people += (people.empty() ? "" : "  \xC2\xB7  ") + movie_.cast;
    lv_label_set_text(people_, people.c_str());
    lv_label_set_text(plot_, movie_.plot.empty() ? "No description." : movie_.plot.c_str());
    actions_.clear();
    std::vector<std::string> labels;
    const store::HistoryItem* h = app_.library->find(movie_.key());
    resume_ = 0;
    if (h && !h->finished() && h->position_s > 30) {
      resume_ = h->position_s - 5;
      actions_.push_back(Action::Resume);
      labels.push_back("\xE2\x96\xB6 Resume " + iptv::format_time(h->position_s));
      actions_.push_back(Action::Play);
      labels.push_back("From start");
    } else {
      actions_.push_back(Action::Play);
      labels.push_back("\xE2\x96\xB6 Play");
    }
    actions_.push_back(Action::Favorite);
    labels.push_back(app_.library->is_favorite(movie_) ? "\xE2\x99\xA5 Saved" : "\xE2\x99\xA1 Favorite");
    buttons_->set(labels);
  }

  void press(Action a) {
    switch (a) {
      case Action::Resume:
      case Action::Play:
        app_.playback->play({movie_}, 0, a == Action::Resume ? resume_ : 0);
        app_.nav->push(make_player_screen(app_));
        return;
      case Action::Favorite: {
        const bool on = app_.library->toggle_favorite(movie_);
        app_.toast->show(on ? "Added to favorites" : "Removed from favorites", Toast::Kind::Info, 1500);
        const int s = buttons_->selected();
        show();
        buttons_->select(s);
        return;
      }
    }
  }

  iptv::Entry movie_;
  std::unique_ptr<Card> poster_;
  lv_obj_t* title_;
  lv_obj_t* info_;
  lv_obj_t* people_;
  lv_obj_t* plot_box_;
  lv_obj_t* plot_;
  std::unique_ptr<ButtonRow> buttons_;
  std::vector<Action> actions_;
  double resume_ = 0;
  uint32_t image_gen_ = 0;
};

// ---------- A show ----------

class SeriesScreen : public Screen {
 public:
  SeriesScreen(App& app, iptv::Entry show) : Screen(app), show_(std::move(show)) {
    poster_ = std::make_unique<Card>(root_, app.fonts, 46, 69, 0);
    poster_->set_pos(6, 5);
    title_ = make_label(root_, app.fonts.title, color::kText, show_.name);
    lv_obj_set_width(title_, 258);
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(title_, lv_font_get_line_height(lv_obj_get_style_text_font(title_, LV_PART_MAIN)));
    lv_obj_set_pos(title_, 58, 2);
    info_ = make_label(root_, app.fonts.small, color::kAccent, "");
    lv_obj_set_width(info_, 258);
    lv_label_set_long_mode(info_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(info_, lv_font_get_line_height(lv_obj_get_style_text_font(info_, LV_PART_MAIN)));
    lv_obj_set_pos(info_, 58, 23);
    plot_ = make_label(root_, app.fonts.small, color::kDim, "Loading...");
    lv_obj_set_width(plot_, 256);
    lv_label_set_long_mode(plot_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_max_height(plot_, 42, 0);
    lv_obj_set_pos(plot_, 58, 38);
    season_ = make_label(root_, app.fonts.bold, color::kText, "");
    lv_obj_set_pos(season_, 6, 78);
    fav_ = make_label(root_, app.fonts.small, color::kAccent, "");
    lv_obj_align(fav_, LV_ALIGN_TOP_RIGHT, -6, 80);
    episodes_ = std::make_unique<ListView>(root_, app.fonts, 0, 95, platform::kScreenW, 75);
    episodes_->set_empty_text("Loading episodes...");
    show_info();
    auto src = app.source;
    const iptv::Entry s = show_;
    app.api->run(
        alive_, [src, s] { return src->series_info(s); },
        [this](iptv::Result<iptv::SeriesInfo> r) {
          if (!r.ok()) {
            app_.error(r.error);
            episodes_->set_empty_text("Could not load the episodes");
            lv_label_set_text(plot_, "");
            return;
          }
          const std::string keep_image = show_.image;
          info_data_ = std::move(r.value);
          show_ = info_data_.show;
          if (show_.image.empty()) show_.image = keep_image;
          pick_start();
          show_info();
          fill();
        });
  }

  void on_show() override {
    if (!info_data_.seasons.empty()) fill(true);
  }

  bool on_key(const KeyEvent& k) override {
    switch (k.key) {
      case Key::Esc: app_.nav->pop(); return true;
      case Key::Left:
        if (season_idx_ > 0) {
          --season_idx_;
          fill();
        }
        return true;
      case Key::Right:
        if (season_idx_ + 1 < static_cast<int>(info_data_.seasons.size())) {
          ++season_idx_;
          fill();
        }
        return true;
      case Key::Enter: play(); return true;
      case Key::Char:
        if (k.ch == 'h') {
          const bool on = app_.library->toggle_favorite(show_);
          app_.toast->show(on ? "Added to favorites" : "Removed from favorites", Toast::Kind::Info, 1500);
          show_info();
          return true;
        }
        if (k.ch == ' ') {
          play();
          return true;
        }
        return episodes_->handle_key(k);
      default: return episodes_->handle_key(k);
    }
  }

  void tick(uint32_t) override {
    if (app_.images->generation() != image_gen_) {
      image_gen_ = app_.images->generation();
      poster_->refresh(*app_.images);
    }
  }

 private:
  void show_info() {
    poster_->set(show_.name, image_of(show_), "", "");
    poster_->refresh(*app_.images);
    lv_label_set_text(title_, show_.name.c_str());
    lv_label_set_text(info_, iptv::info_line(show_).c_str());
    if (!info_data_.seasons.empty() || !show_.plot.empty()) lv_label_set_text(plot_, show_.plot.empty() ? "" : show_.plot.c_str());
    lv_label_set_text(fav_, app_.library->is_favorite(show_) ? "\xE2\x99\xA5 favorite" : "h: favorite");
  }

  // Opens at the episode watched last (or the one after it when it was finished).
  void pick_start() {
    const store::HistoryItem* h = app_.library->last_episode(show_.id);
    if (!h) return;
    for (int s = 0; s < static_cast<int>(info_data_.seasons.size()); ++s) {
      const auto& eps = info_data_.seasons[static_cast<size_t>(s)].episodes;
      for (int e = 0; e < static_cast<int>(eps.size()); ++e) {
        if (eps[static_cast<size_t>(e)].id != h->entry.id) continue;
        season_idx_ = s;
        episode_start_ = e;
        if (h->finished()) {
          if (e + 1 < static_cast<int>(eps.size())) episode_start_ = e + 1;
          else if (s + 1 < static_cast<int>(info_data_.seasons.size())) {
            season_idx_ = s + 1;
            episode_start_ = 0;
          }
        }
        return;
      }
    }
  }

  void fill(bool keep = false) {
    if (info_data_.seasons.empty()) {
      episodes_->set_empty_text("No episodes");
      episodes_->set_rows({});
      lv_label_set_text(season_, "");
      return;
    }
    season_idx_ = std::clamp(season_idx_, 0, static_cast<int>(info_data_.seasons.size()) - 1);
    const iptv::Season& s = info_data_.seasons[static_cast<size_t>(season_idx_)];
    const bool many = info_data_.seasons.size() > 1;
    lv_label_set_text(season_, ((many && season_idx_ > 0 ? "\xE2\x97\x80 " : "") + s.name + " \xC2\xB7 " +
                                std::to_string(s.episodes.size()) + " episodes" +
                                (many && season_idx_ + 1 < static_cast<int>(info_data_.seasons.size()) ? " \xE2\x96\xB6" : ""))
                                   .c_str());
    std::vector<ListView::Row> rows;
    for (const auto& e : s.episodes) {
      std::string right = iptv::duration_text(e.duration_s);
      if (const store::HistoryItem* h = app_.library->find(e.key())) {
        right = h->finished() ? "\xE2\x9C\x93" : std::to_string(h->percent()) + "%";
      }
      std::string label = (e.episode >= 0 ? std::to_string(e.episode) + ". " : "") + (e.name.empty() ? "Episode" : e.name);
      rows.push_back({label, right, false});
    }
    episodes_->set_rows(std::move(rows), keep);
    if (!keep && episode_start_ >= 0) {
      episodes_->select(episode_start_);
      episode_start_ = -1;
    }
  }

  void play() {
    if (info_data_.seasons.empty()) return;
    const iptv::Season& s = info_data_.seasons[static_cast<size_t>(season_idx_)];
    const int i = episodes_->selected();
    if (i < 0 || i >= static_cast<int>(s.episodes.size())) return;
    // The rest of the show plays on: this season, then the next ones.
    std::vector<iptv::Entry> queue;
    for (int si = season_idx_; si < static_cast<int>(info_data_.seasons.size()); ++si) {
      for (const auto& e : info_data_.seasons[static_cast<size_t>(si)].episodes) queue.push_back(e);
    }
    open_entry(app_, s.episodes[static_cast<size_t>(i)], queue, i);
  }

  iptv::Entry show_;
  iptv::SeriesInfo info_data_;
  std::unique_ptr<Card> poster_;
  lv_obj_t* title_;
  lv_obj_t* info_;
  lv_obj_t* plot_;
  lv_obj_t* season_;
  lv_obj_t* fav_;
  std::unique_ptr<ListView> episodes_;
  int season_idx_ = 0;
  int episode_start_ = -1;
  uint32_t image_gen_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_categories_screen(App& app, iptv::Kind kind) { return std::make_unique<CategoriesScreen>(app, kind); }
std::unique_ptr<Screen> make_grid_screen(App& app, iptv::Kind kind, const std::string& title, const std::string& category_id) {
  return std::make_unique<GridScreen>(app, kind, title, category_id, std::vector<iptv::Entry>{}, false);
}
std::unique_ptr<Screen> make_grid_screen(App& app, const std::string& title, std::vector<iptv::Entry> items) {
  const iptv::Kind kind = items.empty() ? iptv::Kind::Movie : items.front().kind;
  return std::make_unique<GridScreen>(app, kind, title, "", std::move(items), true);
}
std::unique_ptr<Screen> make_movie_screen(App& app, const iptv::Entry& movie) { return std::make_unique<MovieScreen>(app, movie); }
std::unique_ptr<Screen> make_series_screen(App& app, const iptv::Entry& show) { return std::make_unique<SeriesScreen>(app, show); }

}  // namespace smartzeros::ui
