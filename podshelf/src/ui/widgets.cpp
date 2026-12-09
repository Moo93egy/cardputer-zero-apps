#include "ui/widgets.h"

#include <algorithm>

#include "core/text.h"
#include "platform/platform.h"

namespace podshelf::app {

void make_plain(lv_obj_t* obj) {
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);
  lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, uint32_t c, const std::string& text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, rgb(c), 0);
  lv_label_set_text(l, text.c_str());
  return l;
}

// --- Header ---

Header::Header(App& app, lv_obj_t* parent, const std::string& title, uint32_t accent) : app_(app) {
  lv_obj_t* bar = lv_obj_create(parent);
  make_plain(bar);
  lv_obj_set_size(bar, kScreenW, kHeaderH);
  lv_obj_set_pos(bar, 0, 0);
  lv_obj_set_style_bg_color(bar, rgb(color::kSurface), 0);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);

  lv_obj_t* stripe = lv_obj_create(bar);
  make_plain(stripe);
  lv_obj_set_size(stripe, 3, kHeaderH);
  lv_obj_set_style_bg_color(stripe, rgb(accent), 0);
  lv_obj_set_style_bg_opa(stripe, LV_OPA_COVER, 0);

  title_ = make_label(bar, app.fonts().bold, color::kText, title);
  lv_obj_set_width(title_, 210);
  lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_align(title_, LV_ALIGN_LEFT_MID, 9, 0);

  right_ = make_label(bar, app.fonts().small, accent, "");
  lv_obj_align(right_, LV_ALIGN_RIGHT_MID, -6, 0);
  tick();
}

void Header::set_title(const std::string& title) { lv_label_set_text(title_, title.c_str()); }

void Header::tick() {
  std::string text;
  const PlayerStatus st = app_.player().status();
  if (app_.now().active && st.loaded) {
    text = std::string(st.paused ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY) + " " + format_clock(st.position);
  }
  if (text != last_) {
    last_ = text;
    lv_label_set_text(right_, text.c_str());
    lv_obj_align(right_, LV_ALIGN_RIGHT_MID, -6, 0);
  }
}

// --- Footer ---

lv_obj_t* make_footer(App& app, lv_obj_t* parent, const std::string& hints) {
  lv_obj_t* bar = lv_obj_create(parent);
  make_plain(bar);
  lv_obj_set_size(bar, kScreenW, kFooterH);
  lv_obj_set_pos(bar, 0, kScreenH - kFooterH);
  lv_obj_set_style_bg_color(bar, rgb(color::kSurface), 0);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
  lv_obj_t* l = make_label(bar, app.fonts().small, color::kDim, hints);
  lv_obj_set_width(l, kScreenW - 8);
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 4, 0);
  return l;
}

// --- ListView ---

namespace {
constexpr int kRowH2 = 33;  // two lines
constexpr int kRowH1 = 22;  // one line
}  // namespace

ListView::ListView(App& app, lv_obj_t* parent, int y, int h, uint32_t accent) : app_(app), accent_(accent) {
  box_ = lv_obj_create(parent);
  make_plain(box_);
  lv_obj_add_flag(box_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(box_, LV_DIR_VER);
  lv_obj_set_size(box_, kScreenW, h);
  lv_obj_set_pos(box_, 0, y);
  lv_obj_set_flex_flow(box_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(box_, 0, 0);
  lv_obj_set_style_pad_ver(box_, 2, 0);

  message_ = make_label(parent, app.fonts().normal, color::kDim, "");
  lv_obj_set_width(message_, kScreenW - 40);
  lv_obj_set_style_text_align(message_, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(message_, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_align(message_, LV_ALIGN_TOP_MID, 0, y + h / 2 - 18);
  lv_obj_add_flag(message_, LV_OBJ_FLAG_HIDDEN);
}

void ListView::set_message(const std::string& text) {
  lv_obj_clean(box_);
  objs_.clear();
  rows_.clear();
  sel_ = 0;
  lv_label_set_text(message_, text.c_str());
  lv_obj_remove_flag(message_, LV_OBJ_FLAG_HIDDEN);
}

void ListView::set_rows(const std::vector<Row>& rows, int keep_selected) {
  lv_obj_clean(box_);
  objs_.clear();
  rows_ = rows;
  lv_obj_add_flag(message_, LV_OBJ_FLAG_HIDDEN);
  for (const Row& r : rows_) objs_.push_back(make_row(r));
  sel_ = std::clamp(keep_selected, 0, std::max(0, size() - 1));
  if (!rows_.empty()) {
    style_selection(sel_, true);
    lv_obj_update_layout(box_);
    lv_obj_scroll_to_view(objs_[sel_], LV_ANIM_OFF);
  }
}

lv_obj_t* ListView::make_row(const Row& row) {
  lv_obj_t* o = lv_obj_create(box_);
  make_plain(o);
  lv_obj_set_width(o, kScreenW);
  lv_obj_set_style_bg_color(o, rgb(color::kSelected), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
  // Children: 0 title, 1 subtitle, 2 right, 3 progress track, 4 progress fill, 5 marker.
  lv_obj_t* title = make_label(o, app_.fonts().normal, color::kText);
  lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_t* sub = make_label(o, app_.fonts().small, color::kDim);
  lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
  make_label(o, app_.fonts().small, color::kDim);  // right-hand text
  lv_obj_t* track = lv_obj_create(o);
  make_plain(track);
  lv_obj_set_style_bg_color(track, rgb(0x2E3644), 0);
  lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
  lv_obj_t* fill = lv_obj_create(o);
  make_plain(fill);
  lv_obj_set_style_bg_color(fill, rgb(accent_), 0);
  lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
  lv_obj_t* marker = lv_obj_create(o);
  make_plain(marker);
  lv_obj_set_size(marker, 3, kRowH2 - 8);
  lv_obj_set_style_bg_color(marker, rgb(accent_), 0);
  lv_obj_set_style_bg_opa(marker, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(marker, 1, 0);
  lv_obj_add_flag(marker, LV_OBJ_FLAG_HIDDEN);
  fill_row(o, row);
  return o;
}

void ListView::fill_row(lv_obj_t* o, const Row& row) {
  lv_obj_t* title = lv_obj_get_child(o, 0);
  lv_obj_t* sub = lv_obj_get_child(o, 1);
  lv_obj_t* right = lv_obj_get_child(o, 2);
  lv_obj_t* track = lv_obj_get_child(o, 3);
  lv_obj_t* fill = lv_obj_get_child(o, 4);
  lv_obj_t* marker = lv_obj_get_child(o, 5);
  const bool two = !row.subtitle.empty();
  const int h = two ? kRowH2 : kRowH1;
  lv_obj_set_height(o, h);
  lv_obj_set_height(marker, h - 8);
  lv_obj_align(marker, LV_ALIGN_LEFT_MID, 2, 0);

  lv_label_set_text(right, row.right.c_str());
  lv_obj_set_style_text_color(right, rgb(row.right_color), 0);
  lv_obj_update_layout(right);
  const int right_w = row.right.empty() ? 0 : lv_obj_get_width(right) + 6;

  lv_label_set_text(title, row.title.c_str());
  lv_obj_set_style_text_color(title, rgb(row.dim ? color::kDim : color::kText), 0);
  lv_obj_set_width(title, kScreenW - 18 - right_w);
  lv_obj_set_pos(title, 10, two ? 1 : 3);

  lv_label_set_text(sub, row.subtitle.c_str());
  lv_obj_set_width(sub, kScreenW - 18 - right_w);
  lv_obj_set_pos(sub, 10, 15);
  if (two) {
    lv_obj_remove_flag(sub, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(sub, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_align(right, LV_ALIGN_RIGHT_MID, -6, 0);

  if (row.progress >= 0) {
    const int w = kScreenW - 20;
    lv_obj_set_size(track, w, 2);
    lv_obj_set_pos(track, 10, h - 3);
    const int fw = static_cast<int>(w * std::clamp(row.progress, 0.0, 1.0));
    lv_obj_set_size(fill, fw > 0 ? fw : 1, 2);
    lv_obj_set_pos(fill, 10, h - 3);
    lv_obj_remove_flag(track, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(fill, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(track, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(fill, LV_OBJ_FLAG_HIDDEN);
  }
}

void ListView::update_row(int index, const Row& row) {
  if (index < 0 || index >= size()) return;
  rows_[index] = row;
  fill_row(objs_[index], row);
}

void ListView::style_selection(int index, bool on) {
  if (index < 0 || index >= size()) return;
  lv_obj_t* o = objs_[index];
  lv_obj_set_style_bg_opa(o, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  lv_obj_t* marker = lv_obj_get_child(o, 5);
  if (on) {
    lv_obj_remove_flag(marker, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(marker, LV_OBJ_FLAG_HIDDEN);
  }
  // Long titles scroll while selected.
  lv_label_set_long_mode(lv_obj_get_child(o, 0), on ? LV_LABEL_LONG_MODE_SCROLL_CIRCULAR : LV_LABEL_LONG_MODE_DOTS);
}

void ListView::select(int index) {
  if (rows_.empty()) return;
  index = std::clamp(index, 0, size() - 1);
  if (index == sel_) return;
  style_selection(sel_, false);
  sel_ = index;
  style_selection(sel_, true);
  lv_obj_scroll_to_view(objs_[sel_], LV_ANIM_OFF);
}

bool ListView::key(const ui::KeyEvent& e) {
  if (rows_.empty()) return false;
  switch (e.key) {
    case ui::Key::Up:
      select(sel_ == 0 && !e.repeat ? size() - 1 : sel_ - 1);
      return true;
    case ui::Key::Down:
      select(sel_ == size() - 1 && !e.repeat ? 0 : sel_ + 1);
      return true;
    case ui::Key::PageUp:
    case ui::Key::Left:
      select(sel_ - 4);
      return true;
    case ui::Key::PageDown:
    case ui::Key::Right:
      select(sel_ + 4);
      return true;
    case ui::Key::Home:
      select(0);
      return true;
    case ui::Key::End:
      select(size() - 1);
      return true;
    default:
      return false;
  }
}

// --- TextField ---

TextField::TextField(App& app, lv_obj_t* parent, int x, int y, int w, const std::string& placeholder, bool masked)
    : app_(app), placeholder_(placeholder), masked_(masked) {
  box_ = lv_obj_create(parent);
  make_plain(box_);
  lv_obj_set_size(box_, w, 22);
  lv_obj_set_pos(box_, x, y);
  lv_obj_set_style_bg_color(box_, rgb(color::kSurface), 0);
  lv_obj_set_style_bg_opa(box_, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(box_, 4, 0);
  lv_obj_set_style_border_width(box_, 1, 0);
  lv_obj_set_style_border_color(box_, rgb(0x2E3644), 0);
  label_ = make_label(box_, app.fonts().normal, color::kText);
  lv_obj_set_width(label_, w - 12);
  lv_label_set_long_mode(label_, LV_LABEL_LONG_MODE_CLIP);
  lv_obj_align(label_, LV_ALIGN_LEFT_MID, 6, 0);
  refresh();
}

void TextField::set_value(const std::string& v) {
  value_ = v;
  refresh();
}

void TextField::set_focus(bool focused) {
  focused_ = focused;
  cursor_on_ = true;
  lv_obj_set_style_border_color(box_, rgb(focused ? color::kAccent : 0x2E3644), 0);
  refresh();
}

bool TextField::key(const ui::KeyEvent& e) {
  if (!focused_) return false;
  if (e.key == ui::Key::Char) {
    if (value_.size() < 200) value_ += e.ch;
    cursor_on_ = true;
    refresh();
    return true;
  }
  if (e.key == ui::Key::Backspace) {
    if (!value_.empty()) value_.pop_back();
    cursor_on_ = true;
    refresh();
    return true;
  }
  return false;
}

void TextField::tick() {
  if (!focused_) return;
  const uint32_t now = platform::tick_ms();
  if (now - blink_ms_ > 500) {
    blink_ms_ = now;
    cursor_on_ = !cursor_on_;
    refresh();
  }
}

void TextField::refresh() {
  std::string shown = masked_ ? std::string(value_.size(), '*') : value_;
  if (shown.empty() && !focused_) {
    lv_label_set_text(label_, placeholder_.c_str());
    lv_obj_set_style_text_color(label_, rgb(color::kDim), 0);
    return;
  }
  // Keep the end of long text visible.
  const size_t max_chars = 34;
  if (shown.size() > max_chars) shown = shown.substr(shown.size() - max_chars);
  if (focused_) shown += cursor_on_ ? "|" : " ";
  lv_label_set_text(label_, shown.c_str());
  lv_obj_set_style_text_color(label_, rgb(color::kText), 0);
}

}  // namespace podshelf::app
