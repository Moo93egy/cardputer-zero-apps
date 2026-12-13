#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "lvgl.h"
#include "platform/keys.h"
#include "ui/app.h"
#include "ui/theme.h"

namespace podshelf::app {

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const std::string& text = "");
void make_plain(lv_obj_t* obj);  // no border, padding, radius, scrollbar

// Top bar: title on the left, a small now-playing indicator on the right, and a thin line along
// the bottom that shows how far the playing episode has got.
class Header {
 public:
  Header(App& app, lv_obj_t* parent, const std::string& title, uint32_t accent = color::kAccent);
  // The tab bar of a root screen: Listen, Podcasts, Books, Settings, with `active` highlighted.
  static std::unique_ptr<Header> tabs(App& app, lv_obj_t* parent, int active);
  void set_title(const std::string& title);
  void tick();  // refreshes the now-playing indicator

 private:
  Header(App& app, lv_obj_t* parent, uint32_t accent);
  App& app_;
  lv_obj_t* title_ = nullptr;
  lv_obj_t* right_ = nullptr;
  lv_obj_t* line_ = nullptr;
  std::string last_;
  int last_line_w_ = -1;
};

// Bottom bar with key hints drawn as key caps. Hints are separated by '|'; in each, the text up
// to the first space is the key: "Enter Play|Tab More|Esc Back".
lv_obj_t* make_footer(App& app, lv_obj_t* parent, const std::string& hints);
void set_footer(App& app, lv_obj_t* footer, const std::string& hints);

// A small key cap, e.g. [Z].
lv_obj_t* make_keycap(App& app, lv_obj_t* parent, const std::string& key);

// A square cover tile with the first letter of `title` on a colour picked from it.
lv_obj_t* make_tile(App& app, lv_obj_t* parent, const std::string& title, int size, const lv_font_t* font);
void set_tile(lv_obj_t* tile, const std::string& title);

struct Row {
  std::string title;
  std::string subtitle;   // empty gives a one-line row
  std::string right;      // short text on the right ("45m", "NEW")
  double progress = -1;   // 0..1 draws a thin bar, -1 none
  bool dim = false;       // played episodes
  uint32_t right_color = color::kDim;
  std::string tile;       // non-empty draws a cover tile with this title's first letter
  std::string icon;       // an LV_SYMBOL drawn in an accent tile instead (actions like "Find")
  std::string kicker;     // small accent text above the title; makes a tall "hero" row
  bool section = false;   // a small heading between groups of rows; never selected
};

inline Row section_row(const std::string& title) {
  Row r;
  r.title = title;
  r.section = true;
  return r;
}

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
  int step_from(int from, int dir, bool wrap) const;  // next selectable row

  App& app_;
  lv_obj_t* box_ = nullptr;
  lv_obj_t* message_ = nullptr;
  std::vector<Row> rows_;
  std::vector<lv_obj_t*> objs_;
  int sel_ = 0;
  uint32_t accent_;
};

// A small menu over the current screen: what can be done with the selected row. Each action
// shows its shortcut key, so the menu also teaches the shortcuts.
struct MenuAction {
  std::string label;
  char key = 0;  // shortcut letter, 0 for none
  std::function<void()> run;
};

class MenuScreen : public Screen {
 public:
  MenuScreen(App& app, std::string title, std::vector<MenuAction> actions, uint32_t accent = color::kAccent)
      : Screen(app), title_(std::move(title)), actions_(std::move(actions)), accent_(accent) {}
  void build(lv_obj_t* root) override;
  bool key(const ui::KeyEvent& e) override;
  bool overlay() const override { return true; }

 private:
  void run(size_t index);
  void style(size_t index, bool on);
  std::string title_;
  std::vector<MenuAction> actions_;
  std::vector<lv_obj_t*> rows_;
  size_t sel_ = 0;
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
  bool key(const ui::KeyEvent& e);  // true when used. Types Arabic letters when Arabic is on.
  void tick();                      // blinks the cursor
  ~TextField();
  TextField(const TextField&) = delete;
  TextField& operator=(const TextField&) = delete;
  // Redraws every live field, after the typing language changed (shows the Arabic mark).
  static void refresh_all();

 private:
  void refresh();
  lv_obj_t* lang_ = nullptr;  // "ع" while Arabic typing is on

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
