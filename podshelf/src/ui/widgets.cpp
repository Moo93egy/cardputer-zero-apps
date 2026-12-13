#include "ui/widgets.h"

#include "core/arabic_keys.h"

#include <algorithm>
#include <cctype>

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

// --- Tiles and colours ---

uint32_t tile_color(const std::string& seed) {
  static const uint32_t kColors[] = {0xC2553D, 0xD08A2E, 0x8E9F3A, 0x3F9A6B, 0x2F8F9D,
                                     0x3D6FB0, 0x6A5BB5, 0xA24E9A, 0xB84468, 0x6B7A8C};
  uint32_t h = 2166136261u;
  for (unsigned char c : seed) h = (h ^ c) * 16777619u;
  return kColors[h % (sizeof kColors / sizeof kColors[0])];
}

namespace {
std::string first_letter(const std::string& title) {
  for (size_t i = 0; i < title.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(title[i]);
    if (std::isalnum(c)) return std::string(1, static_cast<char>(std::toupper(c)));
    if (c >= 0xC0) {  // first letter of a UTF-8 word: keep the whole character
      size_t n = 1;
      while (i + n < title.size() && (static_cast<unsigned char>(title[i + n]) & 0xC0) == 0x80) ++n;
      return title.substr(i, n);
    }
  }
  return "?";
}
}  // namespace

lv_obj_t* make_tile(App& app, lv_obj_t* parent, const std::string& title, int size, const lv_font_t* font) {
  (void)app;
  lv_obj_t* t = lv_obj_create(parent);
  make_plain(t);
  lv_obj_set_size(t, size, size);
  lv_obj_set_style_radius(t, size >= 40 ? 6 : 4, 0);
  lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
  lv_obj_t* l = make_label(t, font, 0xFFFFFF, "");
  lv_obj_center(l);
  set_tile(t, title);
  return t;
}

void set_tile(lv_obj_t* tile, const std::string& title) {
  lv_obj_set_style_bg_color(tile, rgb(tile_color(title)), 0);
  lv_obj_t* l = lv_obj_get_child(tile, 0);
  lv_label_set_text(l, first_letter(title).c_str());
  lv_obj_center(l);
}

// --- Header ---

Header::Header(App& app, lv_obj_t* parent, uint32_t accent) : app_(app) {
  lv_obj_t* bar = lv_obj_create(parent);
  make_plain(bar);
  lv_obj_set_size(bar, kScreenW, kHeaderH);
  lv_obj_set_pos(bar, 0, 0);
  lv_obj_set_style_bg_color(bar, rgb(color::kSurface), 0);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);

  right_ = make_label(bar, app.fonts().small, accent, "");
  lv_obj_align(right_, LV_ALIGN_RIGHT_MID, -6, 0);

  line_ = lv_obj_create(bar);
  make_plain(line_);
  lv_obj_set_size(line_, 0, 2);
  lv_obj_set_pos(line_, 0, kHeaderH - 2);
  lv_obj_set_style_bg_color(line_, rgb(accent), 0);
  lv_obj_set_style_bg_opa(line_, LV_OPA_COVER, 0);
  lv_obj_add_flag(line_, LV_OBJ_FLAG_HIDDEN);
  title_ = lv_obj_create(bar);  // replaced by the constructors below
  lv_obj_add_flag(title_, LV_OBJ_FLAG_HIDDEN);
}

Header::Header(App& app, lv_obj_t* parent, const std::string& title, uint32_t accent) : Header(app, parent, accent) {
  lv_obj_t* bar = lv_obj_get_parent(right_);
  lv_obj_delete(title_);
  lv_obj_t* back = make_label(bar, app.fonts().small, color::kDim, LV_SYMBOL_LEFT);
  lv_obj_align(back, LV_ALIGN_LEFT_MID, 6, 0);
  title_ = make_label(bar, app.fonts().bold, color::kText, title);
  lv_obj_set_width(title_, 200);
  lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_align(title_, LV_ALIGN_LEFT_MID, 20, 0);
  tick();
}

std::unique_ptr<Header> Header::tabs(App& app, lv_obj_t* parent, int active) {
  const uint32_t accent = active == kTabBooks ? color::kAccent2 : color::kAccent;
  std::unique_ptr<Header> h(new Header(app, parent, accent));
  lv_obj_t* bar = lv_obj_get_parent(h->right_);
  lv_obj_delete(h->title_);
  h->title_ = nullptr;
  static const char* kNames[] = {"Listen", "Podcasts", "Books", LV_SYMBOL_SETTINGS};
  int x = 3;
  for (int i = 0; i < kTabCount; ++i) {
    const bool on = i == active;
    lv_obj_t* pill = lv_obj_create(bar);
    make_plain(pill);
    lv_obj_set_height(pill, kHeaderH - 6);
    lv_obj_set_style_pad_hor(pill, 7, 0);
    lv_obj_set_style_radius(pill, 8, 0);
    lv_obj_set_width(pill, LV_SIZE_CONTENT);
    if (on) {
      lv_obj_set_style_bg_color(pill, rgb(i == kTabBooks ? color::kAccent2 : color::kAccent), 0);
      lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    }
    lv_obj_t* l = make_label(pill, on ? app.fonts().bold : app.fonts().normal, on ? color::kBg : color::kDim, kNames[i]);
    lv_obj_center(l);
    lv_obj_set_pos(pill, x, 3);
    lv_obj_update_layout(pill);
    x += lv_obj_get_width(pill) + 2;
  }
  lv_obj_move_foreground(h->line_);
  h->tick();
  return h;
}

void Header::set_title(const std::string& title) {
  if (title_) lv_label_set_text(title_, title.c_str());
}

void Header::tick() {
  std::string text;
  int line_w = -1;
  const PlayerStatus st = app_.player().status();
  if (app_.now().active && st.loaded) {
    text = std::string(st.paused ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY) + " " + format_clock(st.position);
    const double dur = st.duration > 0 ? st.duration : app_.now().item.duration;
    if (dur > 0) line_w = static_cast<int>(kScreenW * std::clamp(st.position / dur, 0.0, 1.0));
  }
  if (text != last_) {
    last_ = text;
    lv_label_set_text(right_, text.c_str());
    lv_obj_align(right_, LV_ALIGN_RIGHT_MID, -6, 0);
  }
  if (line_w != last_line_w_) {
    last_line_w_ = line_w;
    if (line_w < 0) {
      lv_obj_add_flag(line_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_set_width(line_, std::max(1, line_w));
      lv_obj_remove_flag(line_, LV_OBJ_FLAG_HIDDEN);
    }
  }
}

// --- Footer ---

lv_obj_t* make_keycap(App& app, lv_obj_t* parent, const std::string& key) {
  lv_obj_t* cap = lv_obj_create(parent);
  make_plain(cap);
  lv_obj_set_size(cap, LV_SIZE_CONTENT, 14);
  lv_obj_set_style_pad_hor(cap, 4, 0);
  lv_obj_set_style_radius(cap, 3, 0);
  lv_obj_set_style_bg_color(cap, rgb(color::kKeycap), 0);
  lv_obj_set_style_bg_opa(cap, LV_OPA_COVER, 0);
  lv_obj_t* l = make_label(cap, app.fonts().small_bold, color::kText, key);
  lv_obj_align(l, LV_ALIGN_CENTER, 0, -1);
  return cap;
}

lv_obj_t* make_footer(App& app, lv_obj_t* parent, const std::string& hints) {
  lv_obj_t* bar = lv_obj_create(parent);
  make_plain(bar);
  lv_obj_set_size(bar, kScreenW, kFooterH);
  lv_obj_set_pos(bar, 0, kScreenH - kFooterH);
  lv_obj_set_style_bg_color(bar, rgb(color::kSurface), 0);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_left(bar, 4, 0);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  set_footer(app, bar, hints);
  return bar;
}

void set_footer(App& app, lv_obj_t* bar, const std::string& hints) {
  lv_obj_clean(bar);
  size_t start = 0;
  bool first = true;
  while (start < hints.size()) {
    size_t end = hints.find('|', start);
    if (end == std::string::npos) end = hints.size();
    const std::string hint = hints.substr(start, end - start);
    start = end + 1;
    if (hint.empty()) continue;
    const size_t sp = hint.find(' ');
    lv_obj_t* cap = make_keycap(app, bar, hint.substr(0, sp));
    lv_obj_set_style_margin_left(cap, first ? 0 : 8, 0);
    first = false;
    if (sp != std::string::npos) {
      lv_obj_t* l = make_label(bar, app.fonts().small, color::kDim, hint.substr(sp + 1));
      lv_obj_set_style_margin_left(l, 3, 0);
    }
  }
}

// --- ListView ---

namespace {
constexpr int kRowH2 = 33;  // two lines
constexpr int kRowH1 = 22;  // one line
constexpr int kRowHero = 46;  // kicker, title, subtitle
constexpr int kRowSection = 17;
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
  if (!rows_.empty() && rows_[sel_].section) sel_ = step_from(sel_, 1, true);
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
  lv_obj_set_style_bg_color(track, rgb(color::kTrack), 0);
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
  lv_obj_t* tile = make_tile(app_, o, "", 26, app_.fonts().bold);
  lv_obj_add_flag(tile, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* kicker = make_label(o, app_.fonts().small_bold, accent_);  // 7
  lv_label_set_long_mode(kicker, LV_LABEL_LONG_MODE_DOTS);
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
  lv_obj_t* tile = lv_obj_get_child(o, 6);
  lv_obj_t* kicker = lv_obj_get_child(o, 7);
  if (row.section) {
    lv_obj_set_height(o, kRowSection);
    lv_label_set_text(title, row.title.c_str());
    lv_obj_set_style_text_font(title, app_.fonts().small_bold, 0);
    lv_obj_set_style_text_color(title, rgb(color::kDim), 0);
    lv_obj_set_width(title, kScreenW - 20);
    lv_obj_set_pos(title, 10, 3);
    for (int i = 1; i < 8; ++i) lv_obj_add_flag(lv_obj_get_child(o, i), LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_obj_set_style_text_font(title, row.kicker.empty() ? app_.fonts().normal : app_.fonts().bold, 0);
  const bool hero = !row.kicker.empty();
  const bool two = !row.subtitle.empty() || hero;
  const int h = hero ? kRowHero : (two ? kRowH2 : kRowH1);
  const int top = hero ? 13 : 0;  // the kicker sits above the title
  lv_obj_set_height(o, h);
  if (hero) {
    lv_label_set_text(kicker, row.kicker.c_str());
    lv_obj_remove_flag(kicker, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(kicker, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_set_height(marker, h - 8);
  lv_obj_align(marker, LV_ALIGN_LEFT_MID, 2, 0);

  int x = 10;
  if (!row.tile.empty() || !row.icon.empty()) {
    const int ts = hero ? 38 : (two ? 27 : 18);
    lv_obj_set_size(tile, ts, ts);
    lv_obj_align(tile, LV_ALIGN_LEFT_MID, 10, 0);
    if (!row.icon.empty()) {
      lv_obj_set_style_bg_color(tile, rgb(accent_), 0);
      lv_obj_set_style_bg_opa(tile, LV_OPA_30, 0);
      lv_obj_t* l = lv_obj_get_child(tile, 0);
      lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
      lv_obj_set_style_text_color(l, rgb(accent_), 0);
      lv_label_set_text(l, row.icon.c_str());
      lv_obj_center(l);
    } else {
      set_tile(tile, row.tile);
      lv_obj_set_style_bg_opa(tile, row.dim ? LV_OPA_50 : LV_OPA_COVER, 0);
    }
    lv_obj_remove_flag(tile, LV_OBJ_FLAG_HIDDEN);
    x += ts + 7;
  } else {
    lv_obj_add_flag(tile, LV_OBJ_FLAG_HIDDEN);
  }

  lv_label_set_text(right, row.right.c_str());
  lv_obj_set_style_text_color(right, rgb(row.right_color), 0);
  lv_obj_update_layout(right);
  const int right_w = row.right.empty() ? 0 : lv_obj_get_width(right) + 6;

  lv_label_set_text(title, row.title.c_str());
  lv_obj_set_style_text_color(title, rgb(row.dim ? color::kDim : color::kText), 0);
  lv_obj_set_width(title, kScreenW - 8 - x - right_w);
  lv_obj_set_pos(title, x, top + (two ? 1 : 3));
  lv_obj_set_width(kicker, kScreenW - 8 - x - right_w);
  lv_obj_set_pos(kicker, x, 2);

  lv_label_set_text(sub, row.subtitle.c_str());
  lv_obj_set_width(sub, kScreenW - 8 - x - right_w);
  lv_obj_set_pos(sub, x, top + 15);
  if (two) {
    lv_obj_remove_flag(sub, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(sub, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_align(right, LV_ALIGN_RIGHT_MID, -6, 0);

  if (row.progress >= 0) {
    const int w = kScreenW - 10 - x;
    lv_obj_set_size(track, w, 2);
    lv_obj_set_pos(track, x, h - 3);
    const int fw = static_cast<int>(w * std::clamp(row.progress, 0.0, 1.0));
    lv_obj_set_size(fill, fw > 0 ? fw : 1, 2);
    lv_obj_set_pos(fill, x, h - 3);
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

int ListView::step_from(int from, int dir, bool wrap) const {
  const int n = size();
  int i = from;
  for (int k = 0; k < n; ++k) {
    i += dir;
    if (i < 0 || i >= n) {
      if (!wrap) return from;
      i = (i + n) % n;
    }
    if (!rows_[i].section) return i;
  }
  return from;
}

void ListView::select(int index) {
  if (rows_.empty()) return;
  index = std::clamp(index, 0, size() - 1);
  if (rows_[index].section) {
    const int fwd = step_from(index, 1, false);
    index = fwd != index ? fwd : step_from(index, -1, false);
  }
  if (index == sel_) return;
  style_selection(sel_, false);
  sel_ = index;
  style_selection(sel_, true);
  lv_obj_scroll_to_view(objs_[sel_], LV_ANIM_OFF);
}

bool ListView::key(const ui::KeyEvent& e) {
  if (rows_.empty()) return false;
  switch (e.key) {
    case ui::Key::Up: {
      const int next = step_from(sel_, -1, !e.repeat);
      select(next);
      // Show the heading above the first row of a group.
      if (next > 0 && rows_[next - 1].section) lv_obj_scroll_to_view(objs_[next - 1], LV_ANIM_OFF);
      return true;
    }
    case ui::Key::Down:
      select(step_from(sel_, 1, !e.repeat));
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

// --- Menu ---

void MenuScreen::build(lv_obj_t* root) {
  const int row_h = 22;
  const int h = 26 + row_h * static_cast<int>(actions_.size()) + 6;
  lv_obj_t* panel = lv_obj_create(root);
  make_plain(panel);
  lv_obj_set_size(panel, 230, h);
  lv_obj_align(panel, LV_ALIGN_CENTER, 0, 0);
  lv_obj_set_style_bg_color(panel, rgb(color::kSurface), 0);
  lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(panel, 6, 0);
  lv_obj_set_style_border_width(panel, 1, 0);
  lv_obj_set_style_border_color(panel, rgb(accent_), 0);

  lv_obj_t* t = make_label(panel, app_.fonts().bold, color::kText, title_);
  lv_obj_set_size(t, 210, 18);  // one line: long titles end in "..."
  lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(t, 10, 5);

  for (size_t i = 0; i < actions_.size(); ++i) {
    lv_obj_t* r = lv_obj_create(panel);
    make_plain(r);
    lv_obj_set_size(r, 222, row_h);
    lv_obj_set_pos(r, 4, 26 + row_h * static_cast<int>(i));
    lv_obj_set_style_radius(r, 4, 0);
    lv_obj_set_style_bg_color(r, rgb(color::kSelected), 0);
    lv_obj_t* l = make_label(r, app_.fonts().normal, color::kText, actions_[i].label);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 8, 0);
    if (actions_[i].key) {
      lv_obj_t* cap = make_keycap(app_, r, std::string(1, static_cast<char>(std::toupper(actions_[i].key))));
      lv_obj_align(cap, LV_ALIGN_RIGHT_MID, -6, 0);
    }
    rows_.push_back(r);
  }
  style(0, true);
}

void MenuScreen::style(size_t index, bool on) {
  if (index >= rows_.size()) return;
  lv_obj_set_style_bg_opa(rows_[index], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_side(rows_[index], LV_BORDER_SIDE_LEFT, 0);
  lv_obj_set_style_border_width(rows_[index], on ? 3 : 0, 0);
  lv_obj_set_style_border_color(rows_[index], rgb(accent_), 0);
}

void MenuScreen::run(size_t index) {
  if (index >= actions_.size()) return;
  auto f = actions_[index].run;
  app_.pop();  // this screen is gone after this line
  if (f) f();
}

bool MenuScreen::key(const ui::KeyEvent& e) {
  const size_t n = actions_.size();
  if (n == 0) return false;
  switch (e.key) {
    case ui::Key::Up:
      style(sel_, false);
      sel_ = (sel_ + n - 1) % n;
      style(sel_, true);
      return true;
    case ui::Key::Down:
    case ui::Key::Tab:
      style(sel_, false);
      sel_ = (sel_ + 1) % n;
      style(sel_, true);
      return true;
    case ui::Key::Enter:
      run(sel_);
      return true;
    case ui::Key::Char: {
      const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(e.ch)));
      for (size_t i = 0; i < n; ++i) {
        if (actions_[i].key && std::tolower(static_cast<unsigned char>(actions_[i].key)) == c) {
          run(i);
          return true;
        }
      }
      return true;  // other letters do nothing while the menu is open
    }
    case ui::Key::Left:
    case ui::Key::Right:
      return true;
    default:
      return false;
  }
}

// --- TextField ---

namespace {
std::vector<TextField*>& live_fields() {
  static std::vector<TextField*> v;
  return v;
}
}  // namespace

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
  lv_obj_set_style_border_color(box_, rgb(color::kTrack), 0);
  label_ = make_label(box_, app.fonts().normal, color::kText);
  lv_obj_set_width(label_, w - 28);
  lv_label_set_long_mode(label_, LV_LABEL_LONG_MODE_CLIP);
  lv_obj_align(label_, LV_ALIGN_LEFT_MID, 6, 0);
  lang_ = make_label(box_, app.fonts().bold, color::kAccent);
  lv_label_set_text(lang_, "\xD8\xB9");  // ع
  lv_obj_align(lang_, LV_ALIGN_RIGHT_MID, -6, 0);
  live_fields().push_back(this);
  refresh();
}

TextField::~TextField() {
  auto& v = live_fields();
  v.erase(std::remove(v.begin(), v.end(), this), v.end());
}

void TextField::refresh_all() {
  for (TextField* f : live_fields()) f->refresh();
}

void TextField::set_value(const std::string& v) {
  value_ = v;
  refresh();
}

void TextField::set_focus(bool focused) {
  focused_ = focused;
  cursor_on_ = true;
  lv_obj_set_style_border_color(box_, rgb(focused ? color::kAccent : color::kTrack), 0);
  refresh();
}

bool TextField::key(const ui::KeyEvent& e) {
  if (!focused_) return false;
  if (e.key == ui::Key::Char) {
    if (value_.size() < 200) value_ += masked_ ? std::string(1, e.ch) : cz::arabic::typed(e.ch);  // passwords stay Latin
    cursor_on_ = true;
    refresh();
    return true;
  }
  if (e.key == ui::Key::Backspace) {
    cz::arabic::pop_back_char(value_);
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
  const bool arabic = cz::arabic::active() && !masked_;
  if (arabic) lv_obj_remove_flag(lang_, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(lang_, LV_OBJ_FLAG_HIDDEN);
  std::string shown = masked_ ? std::string(cz::arabic::char_count(value_), '*') : value_;
  if (shown.empty() && !focused_) {
    lv_label_set_text(label_, placeholder_.c_str());
    lv_obj_set_style_text_color(label_, rgb(color::kDim), 0);
    return;
  }
  // Keep the end of long text visible.
  const size_t max_chars = 34;
  shown = cz::arabic::tail_chars(shown, max_chars);
  if (focused_) shown += cursor_on_ ? "|" : " ";
  lv_label_set_text(label_, shown.c_str());
  lv_obj_set_style_text_color(label_, rgb(color::kText), 0);
}

}  // namespace podshelf::app
