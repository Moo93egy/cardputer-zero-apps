#include "ui/tabs.h"

#include <algorithm>
#include <ctime>

#include "platform/platform.h"

namespace zerostream::ui {

lv_obj_t* make_line(lv_obj_t* parent, const lv_font_t* font, uint32_t c, int x, int y, int w) {
  lv_obj_t* l = make_label(parent, font, c, "");
  lv_obj_set_pos(l, x, y);
  lv_obj_set_width(l, w);
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_height(l, lv_font_get_line_height(font));
  return l;
}

// ---------- TabBar ----------

TabBar::TabBar(lv_obj_t* parent, const Fonts& f, Tab active) : active_(static_cast<int>(active)), at_(active_) {
  lv_obj_t* bar = lv_obj_create(parent);
  lv_obj_remove_style_all(bar);
  lv_obj_set_size(bar, platform::kScreenW, 18);
  lv_obj_set_style_bg_color(bar, lv_color_hex(color::kPanel), 0);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
  int x = 3;
  for (const char* name : {"Home", "Search", "Library", "Extensions", "Settings"}) {
    lv_obj_t* box = lv_obj_create(bar);
    lv_obj_remove_style_all(box);
    lv_obj_set_style_radius(box, 7, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* l = make_label(box, f.small, color::kDim, name);
    lv_obj_update_layout(l);
    const int w = lv_obj_get_width(l) + 10;
    lv_obj_set_size(box, w, 15);
    lv_obj_set_pos(box, x, 1);
    lv_obj_center(l);
    x += w + 1;
    boxes_.push_back(box);
    labels_.push_back(l);
  }
  clock_ = make_label(bar, f.small, color::kDim, "");
  lv_obj_align(clock_, LV_ALIGN_RIGHT_MID, -5, 0);
  redraw();
}

void TabBar::set_focused(bool on) {
  focused_ = on;
  at_ = active_;
  redraw();
}

void TabBar::move(int delta) {
  const int n = static_cast<int>(boxes_.size());
  at_ = (at_ + delta + n) % n;
  redraw();
}

void TabBar::set_clock(const std::string& t) { lv_label_set_text(clock_, t.c_str()); }

void TabBar::redraw() {
  for (int i = 0; i < static_cast<int>(boxes_.size()); ++i) {
    lv_obj_t* box = boxes_[static_cast<size_t>(i)];
    const bool lit = focused_ ? i == at_ : i == active_;
    if (lit && focused_) style_gradient(box, true);
    else {
      lv_obj_set_style_bg_grad_dir(box, LV_GRAD_DIR_NONE, 0);
      lv_obj_set_style_bg_color(box, lv_color_hex(color::kSelect), 0);
      lv_obj_set_style_bg_opa(box, lit ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    lv_obj_set_style_text_color(labels_[static_cast<size_t>(i)], lv_color_hex(lit ? 0xFFFFFF : color::kDim), 0);
  }
}

// ---------- TabScreen ----------

TabScreen::TabScreen(App& app, Tab tab) : Screen(app), tab_(tab), bar_(root_, app.fonts, tab) {}

void TabScreen::focus_bar(bool on) {
  bar_.set_focused(on);
  on_focus(!on);
}

void TabScreen::go(Tab t) {
  if (t == tab_) focus_bar(false);
  else app_.nav->reset(make_tab_screen(app_, t));
}

bool TabScreen::on_key(const KeyEvent& k) {
  if (bar_.focused()) {
    switch (k.key) {
      case Key::Left: bar_.move(-1); return true;
      case Key::Right:
      case Key::Tab: bar_.move(1); return true;
      case Key::Enter: go(bar_.selected()); return true;
      case Key::Down:
      case Key::Esc: focus_bar(false); return true;
      default: break;
    }
  } else if (page_key(k)) {
    return true;
  }
  if (k.key == Key::Up || k.key == Key::Tab) {
    focus_bar(true);
  } else if (k.key == Key::Esc) {
    if (tab_ == Tab::Home) focus_bar(true);
    else go(Tab::Home);
  } else if (k.key == Key::Char && k.ch >= '1' && k.ch <= '5') {
    go(static_cast<Tab>(k.ch - '1'));
  } else if (k.key == Key::Char && k.ch == '/') {
    go(Tab::Search);
  } else {
    return false;
  }
  return true;
}

void TabScreen::tick(uint32_t now) {
  if (clock_at_ != 0 && now - clock_at_ < 5000) return;
  clock_at_ = now;
  bar_.set_clock(app_.clock(std::time(nullptr)));
}

// ---------- RowsView ----------

RowsView::RowsView(App& app, lv_obj_t* parent, int y) : app_(app), y_(y) {
  title_ = make_line(parent, app.fonts.bold, color::kText, 7, y, 306);
  info_ = make_line(parent, app.fonts.small, color::kDim, 7, y + 17, 306);
  note_ = make_label(parent, app.fonts.small, color::kAccent, "");
  empty_ = make_label(parent, app.fonts.normal, color::kDim, "");
  lv_obj_set_width(empty_, 290);
  lv_label_set_long_mode(empty_, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_align(empty_, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(empty_, LV_ALIGN_CENTER, 0, 12);
  for (int r = 0; r < 2; ++r) {
    names_.push_back(make_line(parent, app.fonts.small, color::kAccent, 7, 0, 300));
    for (int c = 0; c < kPerRow; ++c) cards_.push_back(std::make_unique<Card>(parent, app.fonts, kCardW, kCardH, 0));
  }
  redraw();
}

void RowsView::set_rows(std::vector<media::Row> rows) {
  rows_ = std::move(rows);
  cols_.resize(rows_.size(), 0);
  first_.resize(rows_.size(), 0);
  row_ = std::clamp(row_, 0, std::max(0, static_cast<int>(rows_.size()) - 1));
  for (size_t i = 0; i < rows_.size(); ++i) cols_[i] = std::clamp(cols_[i], 0, std::max(0, static_cast<int>(rows_[i].items.size()) - 1));
  redraw();
}

const media::Entry* RowsView::selected() const {
  if (rows_.empty() || rows_[static_cast<size_t>(row_)].items.empty()) return nullptr;
  return &rows_[static_cast<size_t>(row_)].items[static_cast<size_t>(column())];
}

void RowsView::select(int row, int column) {
  if (rows_.empty()) return;
  row_ = std::clamp(row, 0, static_cast<int>(rows_.size()) - 1);
  cols_[static_cast<size_t>(row_)] = std::clamp(column, 0, std::max(0, static_cast<int>(rows_[static_cast<size_t>(row_)].items.size()) - 1));
  redraw();
}

void RowsView::set_empty_text(const std::string& t) {
  lv_label_set_text(empty_, t.c_str());
  redraw();
}

void RowsView::set_note(const std::string& t) {
  lv_label_set_text(note_, t.c_str());
  lv_obj_update_layout(note_);
  const int w = t.empty() ? 0 : lv_obj_get_width(note_) + 8;
  lv_obj_set_width(title_, 306 - w);
  lv_obj_align(note_, LV_ALIGN_TOP_RIGHT, -7, y_ + 2);
}

void RowsView::set_focused(bool f) {
  focused_ = f;
  redraw();
}

bool RowsView::handle_key(const KeyEvent& k) {
  if (rows_.empty()) return false;
  const int n = static_cast<int>(rows_[static_cast<size_t>(row_)].items.size());
  const int c = column();
  switch (k.key) {
    case Key::Left: select(row_, c - 1); return true;
    case Key::Right: select(row_, c + 1); return true;
    case Key::Home: select(row_, 0); return true;
    case Key::End: select(row_, n - 1); return true;
    case Key::Up:
      if (row_ == 0) return false;
      select(row_ - 1, cols_[static_cast<size_t>(row_ - 1)]);
      return true;
    case Key::Down:
      if (row_ + 1 < static_cast<int>(rows_.size())) select(row_ + 1, cols_[static_cast<size_t>(row_ + 1)]);
      if (on_near_end && row_ + 2 >= static_cast<int>(rows_.size())) on_near_end();
      return true;
    case Key::Char:
      if (k.ch == 'h' && selected()) {
        const media::Entry e = *selected();
        if (e.kind != media::Kind::Episode) app_.toggle_favorite(e);
        return true;
      }
      return false;
    default: return false;
  }
}

void RowsView::tick() {
  if (app_.images->generation() == image_gen_) return;
  image_gen_ = app_.images->generation();
  for (auto& c : cards_) c->refresh(*app_.images);
}

void RowsView::redraw() {
  const media::Entry* e = selected();
  if (e) lv_obj_add_flag(empty_, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_remove_flag(empty_, LV_OBJ_FLAG_HIDDEN);
  std::string title, info;
  if (e) {
    title = e->kind == media::Kind::Episode && !e->series_name.empty() ? e->series_name : e->name;
    info = e->kind == media::Kind::Episode ? media::episode_label(*e) : media::info_line(*e);
    if (info.empty()) info = e->kind == media::Kind::Series ? "Series" : e->kind == media::Kind::Live ? "Live" : "Film";
  }
  lv_label_set_text(title_, title.c_str());
  lv_label_set_text(info_, info.c_str());

  for (int r = 0; r < 2; ++r) {
    const int at = row_ + r;
    const bool there = at < static_cast<int>(rows_.size());
    const int y = y_ + 32 + r * 98;
    lv_obj_set_pos(names_[static_cast<size_t>(r)], 7, y);
    lv_label_set_text(names_[static_cast<size_t>(r)], there ? rows_[static_cast<size_t>(at)].name.c_str() : "");
    int first = 0, sel = -1, n = 0;
    if (there) {
      const size_t i = static_cast<size_t>(at);
      n = static_cast<int>(rows_[i].items.size());
      sel = cols_[i];
      // Five fit, the sixth is cut off by the edge.
      if (sel < first_[i]) first_[i] = sel;
      if (sel > first_[i] + 4) first_[i] = sel - 4;
      first = first_[i];
    }
    for (int c = 0; c < kPerRow; ++c) {
      Card& card = *cards_[static_cast<size_t>(r * kPerRow + c)];
      const int item = first + c;
      card.set_visible(there && item < n);
      if (!there || item >= n) continue;
      const media::Entry& x = rows_[static_cast<size_t>(at)].items[static_cast<size_t>(item)];
      card.set_pos(7 + c * (kCardW + kGap), y + 16);
      card.set(x.kind == media::Kind::Episode && !x.series_name.empty() ? x.series_name : x.name, image_of(x), "", "", app_.progress(x),
               x.kind == media::Kind::Live ? "LIVE" : "");
      card.set_selected(focused_ && r == 0 && item == sel);
      card.refresh(*app_.images);
    }
  }
}

}  // namespace zerostream::ui
