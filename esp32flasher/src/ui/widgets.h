#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "lvgl.h"
#include "platform/keys.h"

namespace esp32flasher::ui {

// Dark graphite with the orange of the app's icon. Blue, violet and green mark what a part of the flash holds.
namespace color {
constexpr uint32_t kBg = 0x101018;      // on the grid of the 16-bit screen, else it looks green
constexpr uint32_t kPanel = 0x1B1F27;   // header, key bar
constexpr uint32_t kCard = 0x191C23;
constexpr uint32_t kBorder = 0x343A46;
constexpr uint32_t kText = 0xF3F5F8;
constexpr uint32_t kDim = 0xA3ABB9;
constexpr uint32_t kAccent = 0xFF8A3D;
constexpr uint32_t kAccent2 = 0xC2470F;
constexpr uint32_t kSelect = 0x4A2A17;  // selected row (white text on it, orange mark beside it)
constexpr uint32_t kSelectIdle = 0x272C36;
constexpr uint32_t kSelectText = 0xFFFFFF;
constexpr uint32_t kGood = 0x4FD18B;
constexpr uint32_t kWarn = 0xFFC247;
constexpr uint32_t kBad = 0xFF6B6B;
constexpr uint32_t kInfo = 0x62AEFF;
constexpr uint32_t kData = 0xB892FF;
constexpr uint32_t kStopped = 0x717A8A;
}  // namespace color

struct Fonts {
  const lv_font_t* small = nullptr;   // 12 px
  const lv_font_t* normal = nullptr;  // 14 px
  const lv_font_t* bold = nullptr;    // 14 px bold
  const lv_font_t* title = nullptr;   // 18 px bold
  const lv_font_t* huge = nullptr;    // 32 px bold
  const lv_font_t* mono = nullptr;    // 12 px DejaVu Sans Mono (logs, config)
  const lv_font_t* icon = nullptr;    // 14 px, LVGL's symbols
  const lv_font_t* icon_big = nullptr;   // 18 px
  const lv_font_t* icon_huge = nullptr;  // 32 px
};

// Loads DejaVu Sans Condensed with FreeType. Any font that fails falls back to built-in Montserrat,
// so a missing file never stops the app.
Fonts load_fonts();

constexpr int kHeaderH = 20;
constexpr int kKeyBarH = 17;

// The bar at the bottom with the keys that work here, each drawn as a key cap, or one line of text.
class KeyBar {
 public:
  struct Item {
    const char* key;
    const char* what;
  };
  KeyBar(lv_obj_t* parent, const Fonts& f);
  void set(const std::vector<Item>& keys);
  void set_text(const std::string& text, uint32_t color = color::kDim);

 private:
  const Fonts& f_;
  lv_obj_t* root_;
  std::string shown_;
};

// A bar that shows what is where in the flash, to scale. Small parts keep a visible width.
class FlashMap {
 public:
  struct Segment {
    uint64_t offset, size;
    uint32_t color;
  };
  FlashMap(lv_obj_t* parent, int x, int y, int w, int h);
  // `lit`: this one stands out, the others fade. -1: all the same.
  void set(const std::vector<Segment>& segments, uint64_t flash_size, int lit = -1);

 private:
  lv_obj_t* root_;
};

// A rounded panel without scrolling.
lv_obj_t* make_box(lv_obj_t* parent, int x, int y, int w, int h, uint32_t bg, int radius = 5);
// A drawing of a chip with `text` on it, `size` pixels wide.
lv_obj_t* make_chip(lv_obj_t* parent, const Fonts& f, int x, int y, int size, const std::string& text, uint32_t color);

// Header bar: title on the left, small hint on the right. kHeaderH tall.
class Header {
 public:
  Header(lv_obj_t* parent, const Fonts& f, const std::string& title);
  void set_title(const std::string& t);
  void set_hint(const std::string& h);
  // Shows how far the way to the finished board is: step 1 to `of`.
  void set_step(int step, int of = 3);

 private:
  lv_obj_t* bar_;
  lv_obj_t* title_;
  lv_obj_t* hint_;
};

// A fast, fixed-height list: a few row objects are reused while the data scrolls, so a library with
// 5 000 titles costs the same RAM as one with 10.
class ListView {
 public:
  struct Row {
    std::string text;
    std::string right;  // small text on the right
    bool dim = false;
    uint32_t dot = 0;   // a status dot before the text (0xRRGGBB); 0: none
    uint32_t right_color = 0;  // 0: the default dim colour
    uint32_t bg = 0;           // row background (packet colouring rules); 0: none
    uint32_t fg = 0;           // text colour on that background; 0: the default
    int indent = 0;            // pixels (tree views)
    const char* icon = nullptr;  // LV_SYMBOL_..., before the text
    uint32_t icon_color = 0;     // 0: the default dim colour
    std::string sub{};           // a second, small line (rows of 32 px and more)
  };

  ListView(lv_obj_t* parent, const Fonts& f, int x, int y, int w, int h, int row_h = 19, bool mono = false);

  void set_rows(std::vector<Row> rows, bool keep_selection = false);
  void append(std::vector<Row> rows);
  const std::vector<Row>& rows() const { return rows_; }
  int size() const { return static_cast<int>(rows_.size()); }
  int selected() const { return sel_; }
  void select(int index);
  void set_empty_text(const std::string& t);
  void set_focused(bool f);
  void set_visible(bool v);
  lv_obj_t* obj() const { return root_; }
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
    lv_obj_t* mark;
    lv_obj_t* icon;
    lv_obj_t* sub;
    lv_obj_t* dot;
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
  int left_h_ = 0;
  bool focused_ = true;
};

// One-line text input. Masks the text when `password` is set.
class TextField {
 public:
  TextField(lv_obj_t* parent, const Fonts& f, int x, int y, int w, const std::string& label, bool password = false);
  const std::string& text() const { return text_; }
  void set_text(const std::string& t);
  void set_label(const std::string& l);
  void set_password(bool p);
  void set_focused(bool f);
  // Chars (Arabic letters when Arabic typing is on), Backspace, Delete. Returns true when the
  // text changed.
  bool handle_key(const KeyEvent& k);
  ~TextField();
  TextField(const TextField&) = delete;
  TextField& operator=(const TextField&) = delete;
  // Redraws every live field, after the typing language changed (shows the Arabic mark).
  static void redraw_all();

 private:
  void redraw();
  lv_obj_t* lang_ = nullptr;  // "ع" while Arabic typing is on
  lv_obj_t* label_;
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

}  // namespace esp32flasher::ui
