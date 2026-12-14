#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace proxzero::term {

constexpr uint32_t kDefault = 0xFF000000u;  // "use the default colour" marker for fg/bg

struct Cell {
  uint32_t ch = ' ';
  uint32_t fg = kDefault;  // 0xRRGGBB or kDefault
  uint32_t bg = kDefault;
  uint8_t attr = 0;
};

enum Attr : uint8_t { kBold = 1, kUnderline = 2, kInverse = 4, kDim = 8 };

// A small VT100/xterm screen: enough for a Linux login shell, top/htop, nano, vim, less, apt and
// the Proxmox console tools. Feed it bytes from the server; read cells to draw. Not thread safe.
class Screen {
 public:
  Screen(int cols, int rows);

  void resize(int cols, int rows);
  void feed(const char* data, size_t n);
  void feed(const std::string& s) { feed(s.data(), s.size()); }

  int cols() const { return cols_; }
  int rows() const { return rows_; }
  // Row y of the visible screen, `scroll` lines back into the history (0: live).
  const std::vector<Cell>& row(int y, int scroll = 0) const;
  int history_size() const { return static_cast<int>(history_.size()); }
  int cursor_x() const { return cx_; }
  int cursor_y() const { return cy_; }
  bool cursor_visible() const { return cursor_visible_; }
  bool app_cursor_keys() const { return app_cursor_; }
  const std::string& title() const { return title_; }

  // Bytes the terminal must send back (answers to "where is the cursor" and "who are you").
  std::string take_reply();
  // Set when something changed since the last call.
  bool take_dirty();

  // Plain text of a row (tests).
  std::string text(int y) const;

 private:
  enum class State { Ground, Esc, Csi, Osc, OscEsc, Charset, Dcs };

  void put(uint32_t cp);
  void execute(uint8_t c);
  void esc_dispatch(uint8_t c);
  void csi_dispatch(uint8_t final_byte);
  void sgr();
  void newline();
  void index();
  void reverse_index();
  void scroll_up(int top, int bottom, int n);
  void scroll_down(int top, int bottom, int n);
  void clear_cells(int y, int x0, int x1);
  void set_mode(bool on);
  void reset();
  void clamp_cursor();
  int param(size_t i, int def) const;
  std::vector<Cell> blank_row() const;
  Cell blank() const;

  int cols_, rows_;
  std::vector<std::vector<Cell>> lines_;
  std::vector<std::vector<Cell>> saved_lines_;  // the main screen while the alternate one is up
  std::deque<std::vector<Cell>> history_;
  int cx_ = 0, cy_ = 0;
  int saved_cx_ = 0, saved_cy_ = 0;
  uint32_t saved_fg_ = kDefault, saved_bg_ = kDefault;
  uint8_t saved_attr_ = 0;
  int top_ = 0, bottom_ = 0;  // scroll region (inclusive)
  bool wrap_pending_ = false;
  bool autowrap_ = true;
  bool origin_ = false;
  bool cursor_visible_ = true;
  bool app_cursor_ = false;
  bool alt_ = false;
  bool insert_ = false;
  bool dec_graphics_ = false;  // ESC ( 0: line drawing characters
  uint32_t fg_ = kDefault, bg_ = kDefault;
  uint8_t attr_ = 0;
  uint32_t last_char_ = ' ';

  State state_ = State::Ground;
  std::string params_;
  bool private_ = false;
  std::string osc_;
  bool string_osc_ = false;
  bool charset_g0_ = true;
  // UTF-8 decoding
  uint32_t cp_ = 0;
  int need_ = 0;

  std::string reply_;
  std::string title_;
  bool dirty_ = true;
  std::vector<int> parsed_;
};

}  // namespace proxzero::term
