#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "lvgl.h"
#include "platform/keys.h"

namespace zeroshark::ui {

// Two looks: Wireshark's light one (white panes, grey toolbars, its blue accent and selection blue)
// and a dark one. The values change when apply_theme() runs; screens built afterwards use them.
namespace color {
inline uint32_t kBg = 0xFFFFFF;
inline uint32_t kPanel = 0xECECEC;   // toolbars, header, status bar
inline uint32_t kCard = 0xF6F6F6;
inline uint32_t kBorder = 0xC4C4C4;
inline uint32_t kText = 0x12272E;    // Wireshark's default packet-list foreground
inline uint32_t kDim = 0x67737E;
inline uint32_t kAccent = 0x1679A7;  // the shark-fin blue
inline uint32_t kAccent2 = 0x0E5A82;
inline uint32_t kSelect = 0x3875D7;  // selected row (white text on it)
inline uint32_t kSelectText = 0xFFFFFF;
inline uint32_t kSelectDim = 0xC9D7EE;  // selected row of an unfocused list
inline uint32_t kGood = 0x2DA44E;
inline uint32_t kGoodText = 0x1A7F37;   // green text that stays readable on kBg
inline uint32_t kWarn = 0xBF7A00;
inline uint32_t kBad = 0xCF222E;
inline uint32_t kInfo = 0x1679A7;
inline uint32_t kStopped = 0x8C959F;
inline uint32_t kColHead = 0xF2F2F2;    // packet-list column headings
inline uint32_t kFilterOk = 0xAFFFAF;   // Wireshark's "valid filter" green
inline uint32_t kStartRow = 0xE4FFC7;   // the Start row on the start page
inline uint32_t kTreeLayer = 0xF0F0F0;  // protocol layer rows in the details tree
inline uint32_t kTrack = 0xDDE1E6;      // empty part of meters, graph grid lines
}  // namespace color

enum class Theme { Light, Dark };
// Switches the colour values above (and the packet colouring below) to a theme.
void apply_theme(Theme t);
Theme current_theme();
// Packet colouring rules (Wireshark's, from cap::coloring) as shown in the current theme: the light
// theme keeps them as they are, the dark theme maps each rule to a dark tint with light text.
void themed_rule_colors(uint32_t bg, uint32_t fg, uint32_t* out_bg, uint32_t* out_fg);

struct Fonts {
  const lv_font_t* small = nullptr;   // 12 px
  const lv_font_t* normal = nullptr;  // 14 px
  const lv_font_t* bold = nullptr;    // 14 px bold
  const lv_font_t* title = nullptr;   // 18 px bold
  const lv_font_t* huge = nullptr;    // 32 px bold
  const lv_font_t* mono = nullptr;    // 12 px DejaVu Sans Mono (logs, config)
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
    std::string right;  // small text on the right
    bool dim = false;
    uint32_t dot = 0;   // a status dot before the text (0xRRGGBB); 0: none
    uint32_t right_color = 0;  // 0: the default dim colour
    uint32_t bg = 0;           // row background (packet colouring rules); 0: none
    uint32_t fg = 0;           // text colour on that background; 0: the default
    int indent = 0;            // pixels (tree views)
    float share = -1;          // 0..1: a small bar left of `right` shows this share; <0: none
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
    lv_obj_t* share;       // share bar track, left of the right-hand text (Row::share)
    lv_obj_t* share_fill;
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

// A labelled usage bar: "CPU [=====     ] 42%". The bar turns amber above 80% and red above 90%.
class Meter {
 public:
  Meter(lv_obj_t* parent, const Fonts& f, int x, int y, int w, const std::string& label);
  // ratio 0..1 (NaN hides the bar); text on the right.
  void set(double ratio, const std::string& text);
  void set_visible(bool v);

 private:
  lv_obj_t* label_;
  lv_obj_t* bar_;
  lv_obj_t* value_;
};

// Fills an object with the accent gradient.
void style_gradient(lv_obj_t* o, bool horizontal = false);
// The small "S" app badge (gradient square) used in headers.
lv_obj_t* make_badge(lv_obj_t* parent, const Fonts& f, int size);

// Creates the full-screen root of a screen (320x170, background color, no scrolling).
lv_obj_t* make_screen_root(lv_obj_t* parent);
lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const std::string& text);

}  // namespace zeroshark::ui
