#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace zutty::term {

// Colours: kDefault, kIndexed + 0..15 (the colour scheme decides), or 0xRRGGBB.
constexpr uint32_t kDefault = 0xFF000000u;
constexpr uint32_t kIndexed = 0x01000000u;

enum Attr : uint8_t { kBold = 1, kUnderline = 2, kInverse = 4, kDim = 8, kWideTail = 16, kWrapped = 32 /* last cell: the line goes on below */ };

struct Cell {
  uint32_t ch = ' ';
  uint32_t fg = kDefault;
  uint32_t bg = kDefault;
  uint8_t attr = 0;
};
using Line = std::vector<Cell>;

enum class Charset { Utf8, Latin1, Cp437 };

// An xterm/VT100 screen with scrollback. Feed it the bytes from the other side, read cells to draw.
// Lines have ids that stay the same while they scroll: the live screen is first_live() .. first_live() + rows() - 1.
class Screen {
 public:
  static constexpr size_t kHistory = 2000;

  Screen(int cols, int rows);
  void resize(int cols, int rows);
  void feed(const char* data, size_t n);
  void feed(const std::string& s) { feed(s.data(), s.size()); }
  void reset();

  int cols() const { return cols_; }
  int rows() const { return rows_; }
  int64_t first_live() const { return pushed_; }
  int64_t oldest() const { return pushed_ - static_cast<int64_t>(history_.size()); }
  // May be shorter than cols(): the rest is blank. An id out of range gives an empty line.
  const Line& line(int64_t id) const;
  int cursor_x() const { return cx_; }
  int cursor_y() const { return cy_; }
  bool wrapped(int64_t id) const;  // the text goes on in the next line, because it didn't fit
  bool full_screen() const { return alt_; }  // the alternate screen, as editors use it
  bool cursor_visible() const { return cursor_visible_; }
  bool app_cursor_keys() const { return app_cursor_; }
  bool bracketed_paste() const { return bracketed_; }
  const std::string& title() const { return title_; }

  Charset charset = Charset::Utf8;
  bool lf_does_cr = false;  // "implicit CR in every LF"
  bool cr_does_lf = false;  // "implicit LF in every CR"

  std::string take_reply();  // bytes the terminal must send back
  bool take_dirty();
  bool take_bell();

  std::string text(int y) const;  // a row of the live screen
  // Everything from one place to another (both included), as UTF-8 with \n between lines.
  std::string text(int64_t id0, int x0, int64_t id1, int x1) const;
  void clear_history() { history_.clear(); dirty_ = true; }

 private:
  enum class State { Ground, Esc, Csi, Osc, OscEsc, Charset, Hash, Skip, Dcs };
  struct Saved {
    int x = 0, y = 0;
    uint32_t fg = kDefault, bg = kDefault;
    uint8_t attr = 0;
    bool graphics[2] = {false, false};
    int shift = 0;
    bool origin = false;
  };

  void put(uint32_t cp);
  void put_cell(uint32_t cp, uint8_t extra);
  void execute(uint8_t c);
  void esc_dispatch(uint8_t c);
  void csi_dispatch(uint8_t f);
  void sgr();
  void index();
  void reverse_index();
  void scroll_up(int top, int bottom, int n, bool keep);
  void scroll_down(int top, int bottom, int n);
  void clear_cells(int y, int x0, int x1);
  void insert_cells(int n);
  void delete_cells(int n);
  void set_mode(bool on);
  void soft_reset();
  void clamp_cursor();
  void save_cursor(Saved& s) const;
  void load_cursor(const Saved& s);
  void default_tabs();
  int param(size_t i, int def) const;
  Line blank_row() const;
  Cell blank() const;
  Line& live(int y) { return lines_[static_cast<size_t>(y)]; }

  int cols_, rows_;
  std::vector<Line> lines_, main_lines_;  // main_lines_: the main screen while the alternate one is up
  std::deque<Line> history_;
  int64_t pushed_ = 0;
  int cx_ = 0, cy_ = 0;
  Saved saved_, saved_main_;
  int top_ = 0, bottom_ = 0;
  std::vector<bool> tabs_;
  bool wrap_pending_ = false, autowrap_ = true, origin_ = false, cursor_visible_ = true, app_cursor_ = false;
  bool alt_ = false, insert_ = false, bracketed_ = false, newline_mode_ = false;
  bool graphics_[2] = {false, false};  // line drawing in G0, G1
  int shift_ = 0;
  uint32_t fg_ = kDefault, bg_ = kDefault;
  uint8_t attr_ = 0;
  uint32_t last_char_ = ' ';

  State state_ = State::Ground;
  std::string params_, osc_;
  char prefix_ = 0;
  bool is_osc_ = false;
  int which_set_ = 0;
  uint32_t cp_ = 0;
  int need_ = 0;
  std::vector<int> parsed_;

  std::string reply_, title_;
  bool dirty_ = true, bell_ = false;
};

void append_utf8(std::string& s, uint32_t cp);

}  // namespace zutty::term
