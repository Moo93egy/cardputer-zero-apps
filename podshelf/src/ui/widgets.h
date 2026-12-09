#pragma once

#include <string>
#include <vector>

#include "lvgl.h"
#include "platform/keys.h"
#include "ui/app.h"
#include "ui/theme.h"

namespace podshelf::app {

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const std::string& text = "");
void make_plain(lv_obj_t* obj);  // no border, padding, radius, scrollbar

// Top bar: title on the left, a small now-playing indicator on the right.
class Header {
 public:
  Header(App& app, lv_obj_t* parent, const std::string& title, uint32_t accent = color::kAccent);
  void set_title(const std::string& title);
  void tick();  // refreshes the now-playing indicator

 private:
  App& app_;
  lv_obj_t* title_ = nullptr;
  lv_obj_t* right_ = nullptr;
  std::string last_;
};

// Bottom bar with key hints, e.g. "Enter Play   S Subscribe   Esc Back".
lv_obj_t* make_footer(App& app, lv_obj_t* parent, const std::string& hints);

struct Row {
  std::string title;
  std::string subtitle;   // empty gives a one-line row
  std::string right;      // short text on the right ("45m", "NEW")
  double progress = -1;   // 0..1 draws a thin bar, -1 none
  bool dim = false;       // played episodes
  uint32_t right_color = color::kDim;
};

// A scrolling list with one selected row. Up/Down/PageUp/PageDown/Home/End move.
class ListView {
 public:
  ListView(App& app, lv_obj_t* parent, int y, int h, uint32_t accent = color::kAccent);
  void set_rows(const std::vector<Row>& rows, int keep_selected = 0);
  void update_row(int index, const Row& row);
  // A centred message instead of rows ("Loading...", "No podcasts yet").
  void set_message(const std::string& text);
  int selected() const { return rows_.empty() ? -1 : sel_; }
  int size() const { return static_cast<int>(rows_.size()); }
  void select(int index);
  bool key(const ui::KeyEvent& e);
  lv_obj_t* obj() const { return box_; }

 private:
  lv_obj_t* make_row(const Row& row);
  void fill_row(lv_obj_t* obj, const Row& row);
  void style_selection(int index, bool on);

  App& app_;
  lv_obj_t* box_ = nullptr;
  lv_obj_t* message_ = nullptr;
  std::vector<Row> rows_;
  std::vector<lv_obj_t*> objs_;
  int sel_ = 0;
  uint32_t accent_;
};

// A one-line text box. Letters, digits and symbols type; Backspace deletes.
class TextField {
 public:
  TextField(App& app, lv_obj_t* parent, int x, int y, int w, const std::string& placeholder, bool masked = false);
  const std::string& value() const { return value_; }
  void set_value(const std::string& v);
  void set_focus(bool focused);
  bool focused() const { return focused_; }
  bool key(const ui::KeyEvent& e);  // true when used
  void tick();                      // blinks the cursor

 private:
  void refresh();

  App& app_;
  lv_obj_t* box_ = nullptr;
  lv_obj_t* label_ = nullptr;
  std::string value_;
  std::string placeholder_;
  bool masked_;
  bool focused_ = false;
  bool cursor_on_ = true;
  uint32_t blink_ms_ = 0;
};

}  // namespace podshelf::app
