#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "lvgl.h"
#include "platform/keys.h"
#include "ui/images.h"

namespace zerostream::ui {

// ZeroStream's own look: deep navy with an indigo-to-cyan gradient, red for "live".
namespace color {
constexpr uint32_t kBg = 0x0B0E1A;
constexpr uint32_t kPanel = 0x121729;
constexpr uint32_t kCard = 0x1C2340;
constexpr uint32_t kLine = 0x33406A;    // borders, empty part of a progress bar
constexpr uint32_t kText = 0xEEF2FB;
constexpr uint32_t kDim = 0x8E9ABB;
constexpr uint32_t kAccent = 0x4CC9F0;
constexpr uint32_t kAccent2 = 0x5B5FEF;
constexpr uint32_t kSelect = 0x2C3C8C;
constexpr uint32_t kGood = 0x3FB98A;
constexpr uint32_t kWarn = 0xF0A93C;
constexpr uint32_t kBad = 0xE5534B;
constexpr uint32_t kLive = 0xE5342A;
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
  void set_visible(bool v);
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
  void set_label(const std::string& l);
  void set_password(bool p);
  void set_visible(bool v);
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

// Fills an object with the purple-to-blue accent gradient.
void style_gradient(lv_obj_t* o, bool horizontal = false);
// The small "S" app badge (gradient square) used in headers.
lv_obj_t* make_badge(lv_obj_t* parent, const Fonts& f, int size);

// A card: artwork (or a placeholder with the title), a progress bar along the bottom, a small badge in
// the corner, and up to two caption lines underneath.
class Card {
 public:
  Card(lv_obj_t* parent, const Fonts& f, int w, int h, int caption_lines);
  void set_pos(int x, int y);
  void set_visible(bool v);
  // Shows an item. `ref` is the artwork to fetch; captions may be empty.
  void set(const std::string& title, const ImageRef& ref, const std::string& line1, const std::string& line2,
           int progress_pct = 0, const std::string& badge = "");
  // Placeholder look only (libraries without art, "More" tiles, ...).
  void set_plain(const std::string& text, const std::string& line1, const std::string& line2, uint32_t tint);
  void set_selected(bool s);
  // Puts the artwork in when the cache has it (asks for it otherwise).
  void refresh(ImageCache& cache);
  int width() const { return w_; }
  int height() const { return h_; }
  // Height of the card with its captions.
  int full_height() const;

 private:
  lv_obj_t* frame_;
  lv_obj_t* image_;
  lv_obj_t* placeholder_;
  lv_obj_t* progress_;
  lv_obj_t* badge_;
  lv_obj_t* badge_text_;
  lv_obj_t* cap1_ = nullptr;
  lv_obj_t* cap2_ = nullptr;
  ImageRef ref_;
  PicturePtr picture_;
  int w_, h_, lines_;
  bool selected_ = false;
};

// Creates the full-screen root of a screen (320x170, background color, no scrolling).
lv_obj_t* make_screen_root(lv_obj_t* parent);
lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const std::string& text);

}  // namespace zerostream::ui
