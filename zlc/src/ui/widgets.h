#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "lvgl.h"
#include "platform/keys.h"
#include "ui/images.h"

namespace zlc::ui {

// ZLC's own look: charcoal, white and orange.
namespace color {
constexpr uint32_t kBg = 0x101214;
constexpr uint32_t kPanel = 0x1A1D21;
constexpr uint32_t kCard = 0x262A30;
constexpr uint32_t kText = 0xF2F3F5;
constexpr uint32_t kDim = 0x9AA0A8;
constexpr uint32_t kAccent = 0xFF7A1A;
constexpr uint32_t kAccent2 = 0xD94E00;
constexpr uint32_t kSelect = 0x6B3208;
constexpr uint32_t kWarn = 0xF5B041;
constexpr uint32_t kLive = 0xE5342A;
}  // namespace color

std::string assets_dir();

struct Fonts {
  const lv_font_t* small = nullptr;   // 12 px
  const lv_font_t* normal = nullptr;  // 14 px
  const lv_font_t* bold = nullptr;    // 14 px bold
  const lv_font_t* title = nullptr;   // 18 px bold
  const lv_font_t* icons = nullptr;   // 12 px, LV_SYMBOL_...
  const lv_font_t* big_icons = nullptr;  // 32 px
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

// A list that asks for the rows it shows, so 60 000 channels cost no more than 10. Tall rows have a picture and a
// second line.
class ListView {
 public:
  struct Row {
    std::string text;
    std::string right;           // small text on the right
    std::string sub;             // second line of a tall row
    const char* icon = nullptr;  // LV_SYMBOL_..., instead of a picture
    ImageRef image;
    int progress = 0;  // percent, a bar under the picture
    bool dim = false;
    bool marked = false;  // plays now
  };
  using Source = std::function<Row(int)>;

  ListView(lv_obj_t* parent, const Fonts& f, int x, int y, int w, int h, bool tall = false);

  void set(int count, Source source, bool keep_selection = false);
  int size() const { return count_; }
  int selected() const { return sel_; }
  void select(int index);
  void set_empty_text(const std::string& t);
  void set_focused(bool f);
  void set_visible(bool v);
  // Up/Down, Left/Right and PageUp/PageDown (a page), Home/End. Returns true if used.
  bool handle_key(const KeyEvent& k);
  // Asks for the rows again: they changed, or pictures arrived.
  void redraw();
  // Where pictures come from; without it, icons only.
  ImageCache* images = nullptr;

 private:
  struct Slot {
    lv_obj_t* box;
    lv_obj_t* left;
    lv_obj_t* right;
    lv_obj_t* sub;
    lv_obj_t* icon;
    lv_obj_t* image;
    lv_obj_t* bar;
    PicturePtr picture;
  };
  lv_obj_t* root_;
  lv_obj_t* empty_;
  lv_obj_t* bar_;
  std::vector<Slot> slots_;
  Source source_;
  int count_ = 0;
  int sel_ = 0;
  int top_ = 0;
  int row_h_;
  int h_;
  bool tall_;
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
  void set_top(bool top);  // under the top bar, where VLC says things, too

 private:
  void place();
  bool top_ = false;
  lv_obj_t* box_;
  lv_obj_t* label_;
  uint32_t hide_at_ = 0;
  bool pending_start_ = false;
  uint32_t duration_ = 0;
};

// Fills an object with the accent gradient.
void style_gradient(lv_obj_t* o, bool horizontal = false);
// The cover of a song or film with an icon behind it until it is there.
class Art {
 public:
  Art(lv_obj_t* parent, const Fonts& f, int x, int y, int size);
  void set(const ImageRef& ref, const char* icon);
  void refresh(ImageCache& cache);
  lv_obj_t* object() const { return frame_; }

 private:
  lv_obj_t* frame_;
  lv_obj_t* icon_;
  lv_obj_t* image_;
  ImageRef ref_;
  PicturePtr picture_;
  int size_;
};

lv_obj_t* make_bar(lv_obj_t* parent, int x, int y, int w, int h);  // 0..1000
void show(lv_obj_t* o, bool visible);
// A label of one line that ends in "..." when it is too long.
lv_obj_t* make_line(lv_obj_t* parent, const lv_font_t* font, uint32_t color, int x, int y, int w);
// Creates the full-screen root of a screen (320x170, background color, no scrolling).
lv_obj_t* make_screen_root(lv_obj_t* parent);
lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const std::string& text);

}  // namespace zlc::ui
