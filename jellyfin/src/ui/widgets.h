#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "lvgl.h"
#include "platform/keys.h"

namespace finch::ui {

namespace color {
constexpr uint32_t kBg = 0x0E1116;
constexpr uint32_t kPanel = 0x1A1F27;
constexpr uint32_t kText = 0xE8EAED;
constexpr uint32_t kDim = 0x8A94A3;
constexpr uint32_t kAccent = 0x00A4DC;
constexpr uint32_t kAccent2 = 0xAA5CC3;
constexpr uint32_t kSelect = 0x0B5C80;
constexpr uint32_t kGood = 0x4CAF50;
constexpr uint32_t kWarn = 0xF0A030;
constexpr uint32_t kBad = 0xE05050;
}  // namespace color

struct Fonts {
  const lv_font_t* small = nullptr;   // 12 px
  const lv_font_t* normal = nullptr;  // 14 px
  const lv_font_t* bold = nullptr;    // 14 px bold
  const lv_font_t* title = nullptr;   // 18 px bold
  const lv_font_t* huge = nullptr;    // 32 px bold (Quick Connect code)
};

// Loads DejaVu Sans Condensed with FreeType. Any font that fails falls back to built-in Montserrat,
// so a missing file never stops the app.
Fonts load_fonts();

// Header bar: title on the left, small hint on the right. 18 px tall.
class Header {
 public:
  Header(lv_obj_t* parent, const Fonts& f, const std::string& title);
  void set_title(const std::string& t);
  void set_hint(const std::string& h);

 private:
  lv_obj_t* title_;
  lv_obj_t* hint_;
};

// A fast, fixed-height list: a few row objects are reused while the data scrolls, so a library with
// 5 000 titles costs the same RAM as one with 10.
class ListView {
 public:
  struct Row {
    std::string text;
    std::string right;  // small text on the right (year, duration, count, ✓)
    bool dim = false;
  };

  ListView(lv_obj_t* parent, const Fonts& f, int x, int y, int w, int h);

  void set_rows(std::vector<Row> rows, bool keep_selection = false);
  void append(std::vector<Row> rows);
  const std::vector<Row>& rows() const { return rows_; }
  int size() const { return static_cast<int>(rows_.size()); }
  int selected() const { return sel_; }
  void select(int index);
  void set_empty_text(const std::string& t);
  void set_focused(bool f);
  // Up/Down, Left/Right and PageUp/PageDown (a page), Home/End. Returns true if used.
  bool handle_key(const KeyEvent& k);
  // Jumps to the next row whose text starts with `c` (case-insensitive).
  bool jump_to_letter(char c);
  // Called when the selection gets within a page of the end (to load more).
  std::function<void()> on_near_end;
  std::function<void(int)> on_change;

 private:
  void redraw();

  struct Slot {
    lv_obj_t* box;
    lv_obj_t* left;
    lv_obj_t* right;
  };
  lv_obj_t* root_;
  lv_obj_t* empty_;
  lv_obj_t* bar_;
  std::vector<Slot> slots_;
  std::vector<Row> rows_;
  int sel_ = 0;
  int top_ = 0;
  int row_h_ = 19;
  int h_;
  bool focused_ = true;
};

// One-line text input. Masks the text when `password` is set.
class TextField {
 public:
  TextField(lv_obj_t* parent, const Fonts& f, int x, int y, int w, const std::string& label, bool password = false);
  const std::string& text() const { return text_; }
  void set_text(const std::string& t);
  void set_focused(bool f);
  // Chars, Backspace, Delete. Returns true when the text changed.
  bool handle_key(const KeyEvent& k);

 private:
  void redraw();
  lv_obj_t* box_;
  lv_obj_t* value_;
  std::string text_;
  bool password_;
  bool focused_ = false;
};

// Small message at the bottom of the screen that hides itself.
class Toast {
 public:
  enum class Kind { Info, Warning, Error };
  Toast(lv_obj_t* layer, const Fonts& f);
  void show(const std::string& text, Kind kind = Kind::Info, uint32_t ms = 2500);
  void tick(uint32_t now);

 private:
  lv_obj_t* box_;
  lv_obj_t* label_;
  uint32_t hide_at_ = 0;
  bool pending_start_ = false;
  uint32_t duration_ = 0;
};

// Creates the full-screen root of a screen (320x170, background color, no scrolling).
lv_obj_t* make_screen_root(lv_obj_t* parent);
lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const std::string& text);

}  // namespace finch::ui
