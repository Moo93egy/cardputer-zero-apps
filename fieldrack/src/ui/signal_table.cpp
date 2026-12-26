#include "ui/signal_table.h"

#include <algorithm>
#include <cmath>

#include "platform/platform.h"

namespace fieldrack::ui {

using namespace sim;

namespace {

constexpr int kNameW = 122, kAddressX = 134, kAddressW = 95, kFieldW = 80;

void show(lv_obj_t* o, bool v) {
  if (v) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t* one_line(lv_obj_t* parent, const lv_font_t* font, uint32_t c, int w) {
  lv_obj_t* l = make_label(parent, font, c, "");
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_size(l, w, lv_font_get_line_height(font));
  return l;
}

// The table is refreshed five times a second: only what changed is drawn again.
void text(lv_obj_t* l, const std::string& t) {
  if (t != lv_label_get_text(l)) lv_label_set_text(l, t.c_str());
}

}  // namespace

std::string edit_text(const Signal& s, double v) {
  if (s.type == Type::Bool) return v != 0 ? "1" : "0";
  char b[40];
  snprintf(b, sizeof b, s.type == Type::F32 ? "%.7g" : "%.12g", v);
  return b;
}

// ---------- SignalTable ----------

SignalTable::SignalTable(lv_obj_t* parent, const Fonts& f, int y, int h) : f_(f), h_(h) {
  root_ = make_box(parent, 0, y, platform::kScreenW, h, color::kBg, 0);
  for (int i = 0; i < h / kRowH; ++i) {
    Slot s{};
    s.box = make_box(root_, 3, i * kRowH, 312, kRowH - 1, color::kSelect, 4);
    s.mark = make_box(s.box, 0, 2, 3, kRowH - 5, color::kAccent, 1);
    s.name = one_line(s.box, f.normal, color::kText, kNameW);
    lv_obj_align(s.name, LV_ALIGN_LEFT_MID, 7, 0);
    s.address = one_line(s.box, f.small, color::kDim, kAddressW);
    lv_obj_align(s.address, LV_ALIGN_LEFT_MID, kAddressX, 0);
    s.field = make_box(s.box, 312 - kFieldW - 2, 1, kFieldW, kRowH - 3, color::kInput, 3);
    lv_obj_set_style_border_width(s.field, 1, 0);
    lv_obj_set_style_border_color(s.field, lv_color_hex(color::kBorder), 0);
    s.value = one_line(s.box, f.small, color::kText, kFieldW - 8);
    lv_obj_set_style_text_align(s.value, LV_TEXT_ALIGN_RIGHT, 0);
    s.pill = make_box(s.box, 312 - 32, 3, 28, kRowH - 7, color::kBorder, 6);
    s.knob = make_box(s.pill, 2, 2, kRowH - 11, kRowH - 11, 0xFFFFFF, 5);
    slots_.push_back(s);
  }
  bar_ = make_box(root_, platform::kScreenW - 2, 0, 2, 10, color::kStopped, 1);
  empty_ = make_label(root_, f.normal, color::kDim, "");
  lv_obj_set_width(empty_, 290);
  lv_obj_set_style_text_align(empty_, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(empty_);
  redraw();
}

void SignalTable::set_rows(std::vector<Row> rows) {
  rows_ = std::move(rows);
  sel_ = std::clamp(sel_, 0, std::max(0, size() - 1));
  redraw();
}

void SignalTable::set_empty_text(const std::string& t) { lv_label_set_text(empty_, t.c_str()); }
void SignalTable::set_visible(bool v) { show(root_, v); }

void SignalTable::select(int i) {
  sel_ = std::clamp(i, 0, std::max(0, size() - 1));
  redraw();
}

bool SignalTable::handle_key(const KeyEvent& k) {
  if (rows_.empty()) return false;
  const int page = static_cast<int>(slots_.size()), last = size() - 1;
  switch (k.key) {
    case Key::Up: select(sel_ == 0 && !k.repeat ? last : sel_ - 1); return true;
    case Key::Down: select(sel_ == last && !k.repeat ? 0 : sel_ + 1); return true;
    case Key::Left: case Key::PageUp: select(sel_ - page); return true;
    case Key::Right: case Key::PageDown: select(sel_ + page); return true;
    case Key::Home: select(0); return true;
    case Key::End: select(last); return true;
    default: return false;
  }
}

void SignalTable::redraw() {
  const int page = static_cast<int>(slots_.size());
  if (sel_ < top_) top_ = sel_;
  if (sel_ >= top_ + page) top_ = sel_ - page + 1;
  top_ = std::clamp(top_, 0, std::max(0, size() - page));
  for (int i = 0; i < page; ++i) {
    const Slot& s = slots_[static_cast<size_t>(i)];
    show(s.box, top_ + i < size());
    if (top_ + i >= size()) continue;
    const Row& r = rows_[static_cast<size_t>(top_ + i)];
    const bool sel = top_ + i == sel_;
    lv_obj_set_style_bg_opa(s.box, sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    show(s.mark, sel);
    text(s.name, r.name);
    text(s.address, r.address);
    text(s.value, (r.moving ? LV_SYMBOL_REFRESH " " : "") + r.value);
    show(s.field, r.input && !r.on_off);
    show(s.pill, r.on_off);
    lv_obj_align(s.value, LV_ALIGN_RIGHT_MID, r.on_off ? -38 : -7, 0);
    const uint32_t c = r.dim ? color::kStopped : r.on_off ? (r.on ? color::kGood : color::kDim) : r.input ? color::kAccent : color::kText;
    lv_obj_set_style_text_color(s.value, lv_color_hex(c), 0);
    if (r.on_off) {
      // A switch for what is set here, a round lamp for what the other side sets.
      lv_obj_set_width(s.pill, r.input ? 28 : kRowH - 7);
      lv_obj_set_x(s.pill, r.input ? 312 - 32 : 312 - 24);
      lv_obj_set_style_bg_color(s.pill, lv_color_hex(!r.on ? color::kBorder : r.dim ? color::kStopped : r.input ? color::kAccent2 : color::kGood), 0);
      show(s.knob, r.input);
      lv_obj_set_x(s.knob, r.on ? 28 - 2 - (kRowH - 11) : 2);
    }
  }
  show(empty_, rows_.empty());
  show(bar_, size() > page);
  if (size() > page) {
    const int bar_h = std::max(8, h_ * page / size());
    lv_obj_set_height(bar_, bar_h);
    lv_obj_set_y(bar_, (h_ - bar_h) * top_ / (size() - page));
  }
}

// ---------- ValueBox ----------

ValueBox::ValueBox(lv_obj_t* parent, const Fonts& f) {
  box_ = make_box(parent, 14, 44, 292, 102, color::kPanel, 8);
  lv_obj_set_style_border_width(box_, 1, 0);
  lv_obj_set_style_border_color(box_, lv_color_hex(color::kAccent), 0);
  name_ = one_line(box_, f.bold, color::kText, 168);
  lv_obj_set_pos(name_, 10, 7);
  type_ = one_line(box_, f.small, color::kDim, 100);
  lv_obj_set_style_text_align(type_, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(type_, 180, 9);
  field_ = make_box(box_, 9, 31, 272, 34, color::kInput, 5);
  lv_obj_set_style_border_width(field_, 1, 0);
  lv_obj_set_style_border_color(field_, lv_color_hex(color::kAccent2), 0);
  text_ = make_label(field_, f.title, color::kText, "");
  lv_obj_align(text_, LV_ALIGN_LEFT_MID, 9, 0);
  unit_ = make_label(field_, f.normal, color::kDim, "");
  lv_obj_align(unit_, LV_ALIGN_RIGHT_MID, -9, 0);
  hint_ = one_line(box_, f.small, color::kDim, 272);
  lv_obj_set_pos(hint_, 10, 74);
  show(box_, false);
}

void ValueBox::open(const Signal& s, const std::string& address, const std::string& now, char first) {
  signal_ = s;
  typed_ = first ? std::string(1, first) : now;
  preset_ = !first;
  open_ = true;
  double lo = 0, hi = 0;
  Signal plain = s;
  plain.unit.clear();
  limits_ = value_range(s, lo, hi) ? value_text(plain, lo) + " to " + value_text(plain, hi) + ". It stays until you change it." : "It stays until you change it.";
  lv_label_set_text(name_, s.name.c_str());
  lv_label_set_text(type_, address.c_str());
  lv_label_set_text(unit_, s.unit.c_str());
  lv_obj_set_style_text_color(hint_, lv_color_hex(color::kDim), 0);
  lv_label_set_text(hint_, limits_.c_str());
  show(box_, true);
  lv_obj_move_foreground(box_);
  redraw();
}

void ValueBox::close() {
  open_ = false;
  show(box_, false);
}

void ValueBox::handle_key(const KeyEvent& k) {
  if (k.key == Key::Char && k.ch > ' ' && k.ch < 127) {
    if (preset_) typed_.clear();
    if (typed_.size() < 20) typed_ += k.ch;
  } else if ((k.key == Key::Backspace || k.key == Key::Delete) && !typed_.empty()) {
    typed_.pop_back();  // the old value can be corrected, not only replaced
  } else {
    return;
  }
  preset_ = false;
  lv_obj_set_style_text_color(hint_, lv_color_hex(color::kDim), 0);
  lv_label_set_text(hint_, limits_.c_str());
  redraw();
}

bool ValueBox::take(double& v) {
  if (!parse_value(typed_, v)) return fail("Type a number, like 23.5 or 0x1F"), false;
  if (const std::string e = check_value(signal_, v); !e.empty()) return fail(e), false;
  return true;
}

void ValueBox::fail(const std::string& why) {
  lv_obj_set_style_text_color(hint_, lv_color_hex(color::kBad), 0);
  lv_label_set_text(hint_, why.c_str());
}

void ValueBox::redraw() {
  // The old value is marked, because the first digit replaces it.
  lv_obj_set_style_bg_color(text_, lv_color_hex(color::kAccent2), 0);
  lv_obj_set_style_bg_opa(text_, preset_ ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  lv_label_set_text(text_, preset_ ? typed_.c_str() : (typed_ + "_").c_str());
}

}  // namespace fieldrack::ui
