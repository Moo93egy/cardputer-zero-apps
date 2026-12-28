#include "ui/form.h"

#include <algorithm>

#include "core/arabic_keys.h"
#include "platform/platform.h"

namespace fieldrack::ui {

namespace {
constexpr int kRowH = 19;
constexpr int kTop = 22;
constexpr int kLabelW = 96;
}  // namespace

Field text_field(const std::string& id, const std::string& label, const std::string& value, const std::string& hint) {
  Field f;
  f.id = id, f.label = label, f.value = value, f.hint = hint;
  return f;
}
Field password_field(const std::string& id, const std::string& label, const std::string& hint) {
  Field f;
  f.id = id, f.label = label, f.type = Field::Type::Password, f.hint = hint;
  return f;
}
Field choice_field(const std::string& id, const std::string& label, std::vector<std::string> options, int choice,
                   const std::string& hint) {
  Field f;
  f.id = id, f.label = label, f.type = Field::Type::Choice, f.options = std::move(options), f.hint = hint;
  f.choice = std::clamp(choice, 0, std::max(0, static_cast<int>(f.options.size()) - 1));
  return f;
}
Field toggle_field(const std::string& id, const std::string& label, bool on, const std::string& hint) {
  Field f;
  f.id = id, f.label = label, f.type = Field::Type::Toggle, f.on = on, f.hint = hint;
  return f;
}
Field button_field(const std::string& id, const std::string& label) {
  Field f;
  f.id = id, f.label = label, f.type = Field::Type::Button;
  return f;
}
Field note_field(const std::string& text) {
  Field f;
  f.id = "", f.label = text, f.type = Field::Type::Note;
  return f;
}

// ---------- FormScreen ----------

FormScreen::FormScreen(App& app, const std::string& title, std::vector<Field> fields, Submit on_submit)
    : Screen(app), header_(root_, app.fonts, title), keys_(root_, app.fonts), fields_(std::move(fields)), on_submit_(std::move(on_submit)) {
  const int count = (platform::kScreenH - kTop - 2 * kKeyBarH) / kRowH;
  for (int i = 0; i < count; ++i) {
    Row r{};
    r.box = lv_obj_create(root_);
    lv_obj_remove_style_all(r.box);
    lv_obj_set_pos(r.box, 3, kTop + i * kRowH);
    lv_obj_set_size(r.box, platform::kScreenW - 6, kRowH - 2);
    lv_obj_set_style_radius(r.box, 3, 0);
    lv_obj_set_style_bg_color(r.box, lv_color_hex(color::kSelect), 0);
    lv_obj_set_style_bg_opa(r.box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(r.box, lv_color_hex(color::kAccent), 0);
    lv_obj_remove_flag(r.box, LV_OBJ_FLAG_SCROLLABLE);
    r.label = make_label(r.box, app.fonts.small, color::kDim, "");
    lv_obj_set_width(r.label, kLabelW - 6);
    lv_label_set_long_mode(r.label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(r.label, lv_font_get_line_height(app.fonts.small));
    lv_obj_align(r.label, LV_ALIGN_LEFT_MID, 4, 0);
    r.value = make_label(r.box, app.fonts.normal, color::kText, "");
    lv_obj_set_width(r.value, platform::kScreenW - 6 - kLabelW - 6);
    lv_label_set_long_mode(r.value, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_height(r.value, lv_font_get_line_height(app.fonts.normal));
    lv_obj_align(r.value, LV_ALIGN_LEFT_MID, kLabelW, 0);
    rows_.push_back(r);
  }
  status_ = make_label(root_, app.fonts.small, color::kDim, "");
  lv_obj_set_width(status_, platform::kScreenW - 14);
  lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_height(status_, lv_font_get_line_height(app.fonts.small));
  lv_obj_set_pos(status_, 7, platform::kScreenH - kKeyBarH - 18);
  keys_.set({{"Enter", "next"}, {"Esc", "back"}});
  // Start on the first row that takes input.
  for (size_t i = 0; i < fields_.size(); ++i) {
    if (fields_[i].type != Field::Type::Note) {
      sel_ = static_cast<int>(i);
      break;
    }
  }
  redraw();
}

void FormScreen::set_fields(std::vector<Field> fields, Submit on_submit) {
  fields_ = std::move(fields);
  on_submit_ = std::move(on_submit);
  sel_ = top_ = 0;
  redraw();
}

void FormScreen::on_show() { redraw(); }

std::vector<int> FormScreen::visible_rows() const {
  std::vector<int> v;
  for (size_t i = 0; i < fields_.size(); ++i) {
    if (!fields_[i].visible || fields_[i].visible()) v.push_back(static_cast<int>(i));
  }
  return v;
}

Field* FormScreen::field(const std::string& id) {
  for (auto& f : fields_) if (f.id == id) return &f;
  return nullptr;
}

std::string FormScreen::value(const std::string& id) const {
  for (const auto& f : fields_) if (f.id == id) return f.value;
  return "";
}
int FormScreen::choice(const std::string& id) const {
  for (const auto& f : fields_) if (f.id == id) return f.choice;
  return 0;
}
std::string FormScreen::choice_text(const std::string& id) const {
  for (const auto& f : fields_) {
    if (f.id == id && f.choice >= 0 && f.choice < static_cast<int>(f.options.size())) return f.options[static_cast<size_t>(f.choice)];
  }
  return "";
}
bool FormScreen::on(const std::string& id) const {
  for (const auto& f : fields_) if (f.id == id) return f.on;
  return false;
}

void FormScreen::set_status(const std::string& text, bool error) {
  lv_label_set_text(status_, text.c_str());
  lv_obj_set_style_text_color(status_, lv_color_hex(error ? color::kBad : color::kDim), 0);
}

void FormScreen::set_busy(bool busy, const std::string& text) {
  busy_ = busy;
  if (!text.empty() || busy) set_status(text, false);
  redraw();
}

void FormScreen::focus(const std::string& id) {
  for (size_t i = 0; i < fields_.size(); ++i) {
    if (fields_[i].id == id) sel_ = static_cast<int>(i);
  }
  redraw();
}

void FormScreen::move(int delta) {
  const auto vis = visible_rows();
  if (vis.empty()) return;
  int pos = 0;
  for (size_t i = 0; i < vis.size(); ++i) if (vis[i] == sel_) pos = static_cast<int>(i);
  for (size_t step = 0; step < vis.size(); ++step) {
    pos = (pos + delta + static_cast<int>(vis.size())) % static_cast<int>(vis.size());
    if (fields_[static_cast<size_t>(vis[static_cast<size_t>(pos)])].type != Field::Type::Note) break;
  }
  sel_ = vis[static_cast<size_t>(pos)];
  set_status("");  // the row before had its own hint
  redraw();
}

void FormScreen::redraw() {
  const auto vis = visible_rows();
  // The selected row must be visible and enabled.
  if (std::find(vis.begin(), vis.end(), sel_) == vis.end() && !vis.empty()) sel_ = vis.front();
  int pos = 0;
  for (size_t i = 0; i < vis.size(); ++i) if (vis[i] == sel_) pos = static_cast<int>(i);
  const int page = static_cast<int>(rows_.size());
  if (pos < top_) top_ = pos;
  if (pos >= top_ + page) top_ = pos - page + 1;
  top_ = std::clamp(top_, 0, std::max(0, static_cast<int>(vis.size()) - page));

  for (int i = 0; i < page; ++i) {
    Row& r = rows_[static_cast<size_t>(i)];
    const int vi = top_ + i;
    if (vi >= static_cast<int>(vis.size())) {
      lv_obj_add_flag(r.box, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_remove_flag(r.box, LV_OBJ_FLAG_HIDDEN);
    const Field& f = fields_[static_cast<size_t>(vis[static_cast<size_t>(vi)])];
    const bool selected = vis[static_cast<size_t>(vi)] == sel_;
    std::string shown;
    uint32_t value_color = color::kText;
    switch (f.type) {
      case Field::Type::Text:
        shown = cz::arabic::tail_chars(f.value, 30);
        if (selected && !busy_) shown += "_";
        break;
      case Field::Type::Password:
        shown = std::string(std::min<size_t>(cz::arabic::char_count(f.value), 24), '*');
        if (selected && !busy_) shown += "_";
        break;
      case Field::Type::Choice:
        shown = f.options.empty() ? "-" : f.options[static_cast<size_t>(f.choice)];
        if (selected && f.options.size() > 1) shown = "\xE2\x97\x80 " + shown + " \xE2\x96\xB6";  // ◀ ▶
        value_color = color::kAccent;
        break;
      case Field::Type::Toggle:
        shown = f.on ? f.on_text : f.off_text;
        value_color = f.on ? color::kGood : color::kDim;
        break;
      case Field::Type::Button:
        shown = "";
        break;
      case Field::Type::Note:
        shown = "";
        break;
    }
    if (f.type == Field::Type::Button) {
      lv_label_set_text(r.label, (busy_ && selected ? "... " + f.label : f.label).c_str());
      lv_obj_set_width(r.label, platform::kScreenW - 20);
      lv_obj_set_style_text_font(r.label, app_.fonts.bold, 0);
      lv_obj_set_height(r.label, lv_font_get_line_height(app_.fonts.bold));
      lv_obj_set_style_text_color(r.label, lv_color_hex(selected ? 0xFFFFFF : color::kAccent), 0);
      lv_obj_set_style_text_align(r.label, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_align(r.label, LV_ALIGN_CENTER, 0, 0);
    } else if (f.type == Field::Type::Note) {
      lv_label_set_text(r.label, f.label.c_str());
      lv_obj_set_width(r.label, platform::kScreenW - 20);
      lv_obj_set_style_text_font(r.label, app_.fonts.small, 0);
      lv_obj_set_height(r.label, lv_font_get_line_height(app_.fonts.small));
      lv_obj_set_style_text_color(r.label, lv_color_hex(color::kDim), 0);
      lv_obj_set_style_text_align(r.label, LV_TEXT_ALIGN_LEFT, 0);
      lv_obj_align(r.label, LV_ALIGN_LEFT_MID, 4, 0);
    } else {
      lv_label_set_text(r.label, f.label.c_str());
      lv_obj_set_width(r.label, kLabelW - 6);
      lv_obj_set_style_text_font(r.label, app_.fonts.small, 0);
      lv_obj_set_height(r.label, lv_font_get_line_height(app_.fonts.small));
      lv_obj_set_style_text_color(r.label, lv_color_hex(selected ? color::kSelectText : color::kDim), 0);
      lv_obj_set_style_text_align(r.label, LV_TEXT_ALIGN_LEFT, 0);
      lv_obj_align(r.label, LV_ALIGN_LEFT_MID, 4, 0);
    }
    lv_label_set_text(r.value, shown.c_str());
    lv_obj_set_style_text_color(r.value, lv_color_hex(selected && f.type != Field::Type::Button ? color::kSelectText : value_color), 0);
    const bool button = f.type == Field::Type::Button;
    lv_obj_set_style_bg_opa(r.box, selected || button ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(r.box, lv_color_hex(button ? (selected ? color::kAccent2 : color::kPanel) : color::kSelect), 0);
    lv_obj_set_style_border_width(r.box, button && !selected ? 1 : 0, 0);
  }
  if (!busy_ && sel_ >= 0 && sel_ < static_cast<int>(fields_.size())) {
    const Field& f = fields_[static_cast<size_t>(sel_)];
    std::string hint = f.hint;
    if (hint.empty() && f.type == Field::Type::Choice) hint = "Left/Right: change";
    if (hint.empty() && f.type == Field::Type::Toggle) hint = "Left/Right or Space: switch";
    if (!hint.empty()) set_status(hint, false);
  }
}

bool FormScreen::on_key(const KeyEvent& k) {
  if (busy_) {
    if (k.key == Key::Esc) {
      busy_ = false;
      if (on_back) on_back();
      else app_.nav->pop();
    }
    return true;
  }
  if (k.key == Key::Esc) {
    if (on_back) on_back();
    else app_.nav->pop();
    return true;
  }
  if (fields_.empty()) return true;
  Field& f = fields_[static_cast<size_t>(sel_)];
  switch (k.key) {
    case Key::Up: move(-1); return true;
    case Key::Down:
    case Key::Tab: move(1); return true;
    case Key::Left:
    case Key::Right:
      if (f.type == Field::Type::Choice && !f.options.empty()) {
        const int n = static_cast<int>(f.options.size());
        f.choice = (f.choice + (k.key == Key::Right ? 1 : n - 1)) % n;
        redraw();
      } else if (f.type == Field::Type::Toggle) {
        f.on = !f.on;
        redraw();
      }
      return true;
    case Key::Enter:
      if (f.type == Field::Type::Button) {
        if (on_submit_) on_submit_(*this, f.id);
      } else if (f.type == Field::Type::Toggle) {
        f.on = !f.on;
        redraw();
      } else if (!f.submit.empty() && on_submit_) {
        on_submit_(*this, f.submit);
      } else {
        move(1);
      }
      return true;
    case Key::Backspace:
    case Key::Delete:
      if ((f.type == Field::Type::Text || f.type == Field::Type::Password) && !f.value.empty()) {
        f.preset = false;
        cz::arabic::pop_back_char(f.value);
        redraw();
      }
      return true;
    case Key::Char:
      if (f.type == Field::Type::Text || f.type == Field::Type::Password) {
        if (f.digits_only && (k.ch < '0' || k.ch > '9')) return true;
        if (f.preset) f.value.clear();
        f.preset = false;
        if (f.value.size() < 512) f.value += f.type == Field::Type::Password ? std::string(1, k.ch) : cz::arabic::typed(k.ch);
        redraw();
      } else if (f.type == Field::Type::Toggle && k.ch == ' ') {
        f.on = !f.on;
        redraw();
      } else if (f.type == Field::Type::Choice && k.ch == ' ') {
        if (!f.options.empty()) f.choice = (f.choice + 1) % static_cast<int>(f.options.size());
        redraw();
      }
      return true;
    case Key::SwitchLanguage:
      redraw();
      return true;
    default: return false;
  }
}

// ---------- Confirm ----------

namespace {

class ConfirmScreen : public Screen {
 public:
  ConfirmScreen(App& app, const std::string& question, const std::string& detail, std::function<void()> yes, bool danger)
      : Screen(app), yes_(std::move(yes)) {
    const uint32_t main = danger ? color::kBad : color::kAccent;
    lv_obj_t* panel = make_box(root_, 6, 5, 308, 160, color::kPanel, 8);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(color::kBorder), 0);
    lv_obj_t* round = make_box(panel, 9, 8, 26, 26, danger ? 0x4A2226 : color::kSelect, 13);
    lv_obj_align(make_label(round, app.fonts.icon, main, LV_SYMBOL_WARNING), LV_ALIGN_CENTER, 0, -1);
    lv_obj_t* q = make_label(panel, app.fonts.bold, color::kText, question);
    lv_obj_set_width(q, 254);
    lv_label_set_long_mode(q, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(q, lv_font_get_line_height(app.fonts.bold));
    lv_obj_set_pos(q, 43, 12);
    lv_obj_t* d = make_label(panel, app.fonts.small, color::kText, detail);
    lv_obj_set_size(d, 286, 88);
    lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(d, 11, 38);
    const auto button = [&](int x, const char* key, const char* what, bool filled) {
      lv_obj_t* b = make_box(panel, x, 129, 141, 23, filled ? danger ? 0xB03A3A : color::kAccent2 : color::kBorder, 5);
      lv_obj_center(make_label(b, app.fonts.bold, 0xFFFFFF, std::string(key) + ": " + what));
    };
    button(9, "Esc", "no", false);
    button(156, "Enter", "yes", true);
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Enter || (k.key == Key::Char && (k.ch == 'y' || k.ch == 'Y'))) {
      app_.nav->pop();
      if (yes_) yes_();
      return true;
    }
    if (k.key == Key::Esc || (k.key == Key::Char && (k.ch == 'n' || k.ch == 'N'))) {
      app_.nav->pop();
      return true;
    }
    return true;
  }

 private:
  std::function<void()> yes_;
};

class PickerScreen : public Screen {
 public:
  PickerScreen(App& app, const std::string& title, std::vector<std::string> options, std::function<void(int)> chosen, int sel)
      : Screen(app), header_(root_, app.fonts, title), list_(root_, app.fonts, 0, 25, 320, 126, 21), keys_(root_, app.fonts), chosen_(std::move(chosen)) {
    keys_.set({{"Enter", "choose"}, {"Esc", "back"}});
    std::vector<ListView::Row> rows;
    for (auto& o : options) rows.push_back({o, "", false, 0, 0});
    list_.set_rows(std::move(rows));
    list_.select(sel);
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter) {
      const int i = list_.selected();
      app_.nav->pop();
      if (chosen_) chosen_(i);
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  Header header_;
  ListView list_;
  KeyBar keys_;
  std::function<void(int)> chosen_;
};

class TextScreen : public Screen {
 public:
  TextScreen(App& app, const std::string& title, std::vector<std::string> lines, bool mono)
      : Screen(app), header_(root_, app.fonts, title), list_(root_, app.fonts, 0, 23, 320, 129, mono ? 14 : 18, mono), keys_(root_, app.fonts) {
    keys_.set({{"Enter", "full line"}, {"Esc", "back"}});
    std::vector<ListView::Row> rows;
    for (auto& l : lines) rows.push_back({l, "", false, 0, 0});
    list_.set_rows(std::move(rows));
    list_.set_empty_text("Nothing here");
    lines_ = std::move(lines);
    detail_ = make_label(root_, app.fonts.normal, color::kText, "");
    lv_obj_set_size(detail_, 306, 128);
    lv_obj_set_pos(detail_, 7, 24);
    lv_label_set_long_mode(detail_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_bg_color(detail_, lv_color_hex(color::kBg), 0);
    lv_obj_set_style_bg_opa(detail_, LV_OPA_COVER, 0);
    lv_obj_add_flag(detail_, LV_OBJ_FLAG_HIDDEN);
  }
  bool on_key(const KeyEvent& k) override {
    if (showing_) {
      if (k.key == Key::Esc || k.key == Key::Enter) {
        showing_ = false;
        lv_obj_add_flag(detail_, LV_OBJ_FLAG_HIDDEN);
      }
      return true;
    }
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter && !lines_.empty()) {
      showing_ = true;
      lv_label_set_text(detail_, lines_[static_cast<size_t>(list_.selected())].c_str());
      lv_obj_remove_flag(detail_, LV_OBJ_FLAG_HIDDEN);
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  Header header_;
  ListView list_;
  KeyBar keys_;
  std::vector<std::string> lines_;
  lv_obj_t* detail_;
  bool showing_ = false;
};

}  // namespace

std::unique_ptr<Screen> make_confirm_screen(App& app, const std::string& question, const std::string& detail,
                                            std::function<void()> yes, bool danger) {
  return std::make_unique<ConfirmScreen>(app, question, detail, std::move(yes), danger);
}

std::unique_ptr<Screen> make_picker_screen(App& app, const std::string& title, std::vector<std::string> options,
                                           std::function<void(int)> chosen, int selected) {
  return std::make_unique<PickerScreen>(app, title, std::move(options), std::move(chosen), selected);
}

std::unique_ptr<Screen> make_text_screen(App& app, const std::string& title, std::vector<std::string> lines, bool mono) {
  return std::make_unique<TextScreen>(app, title, std::move(lines), mono);
}

}  // namespace fieldrack::ui
