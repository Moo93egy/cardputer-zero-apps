// Grown from ProxZero's console terminal: scrollback with fixed line ids, wide characters, tab stops,
// G0/G1 line drawing, other character sets, colour schemes, copying text.
#include "term/screen.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace zutty::term {
namespace {

uint32_t palette(int i) {
  if (i < 0 || i > 255) return kDefault;
  if (i < 16) return kIndexed + static_cast<uint32_t>(i);
  if (i < 232) {
    i -= 16;
    static const uint32_t lv[6] = {0, 95, 135, 175, 215, 255};
    return lv[i / 36] << 16 | lv[i / 6 % 6] << 8 | lv[i % 6];
  }
  const uint32_t g = static_cast<uint32_t>(8 + (i - 232) * 10);
  return g << 16 | g << 8 | g;
}

// DEC line drawing (ESC ( 0) to Unicode.
uint32_t dec_graphic(uint32_t c) {
  static const uint16_t t[] = {0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0, 0x00B1, 0x2424, 0x240B, 0x2518,
                               0x2510, 0x250C, 0x2514, 0x253C, 0x23BA, 0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C, 0x2524,
                               0x2534, 0x252C, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7};
  return c >= 0x60 && c <= 0x7E ? t[c - 0x60] : c;
}

const uint16_t kCp437[128] = {
    0xC7, 0xFC, 0xE9, 0xE2, 0xE4, 0xE0, 0xE5, 0xE7, 0xEA, 0xEB, 0xE8, 0xEF, 0xEE, 0xEC, 0xC4, 0xC5, 0xC9, 0xE6, 0xC6, 0xF4, 0xF6, 0xF2,
    0xFB, 0xF9, 0xFF, 0xD6, 0xDC, 0xA2, 0xA3, 0xA5, 0x20A7, 0x192, 0xE1, 0xED, 0xF3, 0xFA, 0xF1, 0xD1, 0xAA, 0xBA, 0xBF, 0x2310, 0xAC, 0xBD,
    0xBC, 0xA1, 0xAB, 0xBB, 0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C,
    0x255B, 0x2510, 0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C,
    0x2567, 0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
    0x3B1, 0xDF, 0x393, 0x3C0, 0x3A3, 0x3C3, 0xB5, 0x3C4, 0x3A6, 0x398, 0x3A9, 0x3B4, 0x221E, 0x3C6, 0x3B5, 0x2229, 0x2261, 0xB1, 0x2265,
    0x2264, 0x2320, 0x2321, 0xF7, 0x2248, 0xB0, 0x2219, 0xB7, 0x221A, 0x207F, 0xB2, 0x25A0, 0xA0};

int width_of(uint32_t c) {
  if (c < 0x300) return 1;
  if (c <= 0x36F || (c >= 0x200B && c <= 0x200F) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF || (c >= 0x20D0 && c <= 0x20FF)) return 0;
  if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0xA4CF && c != 0x303F) || (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xF900 && c <= 0xFAFF) ||
      (c >= 0xFE30 && c <= 0xFE6F) || (c >= 0xFF00 && c <= 0xFF60) || (c >= 0xFFE0 && c <= 0xFFE6) || (c >= 0x1F300 && c <= 0x1F64F) ||
      (c >= 0x1F680 && c <= 0x1F6FF) || (c >= 0x1F900 && c <= 0x1F9FF) || (c >= 0x20000 && c <= 0x3FFFD))
    return 2;
  return 1;
}

bool plain_blank(const Cell& c) { return c.ch == ' ' && c.bg == kDefault && !(c.attr & (kUnderline | kInverse | kWideTail | kWrapped)); }

std::string row_text(const Line& l, int x0, int x1, bool trim = true) {
  std::string out;
  const int n = std::min(x1 + 1, static_cast<int>(l.size()));
  for (int x = std::max(0, x0); x < n; ++x)
    if (!(l[static_cast<size_t>(x)].attr & kWideTail)) append_utf8(out, l[static_cast<size_t>(x)].ch);
  while (trim && !out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

}  // namespace

void append_utf8(std::string& s, uint32_t cp) {
  if (cp < 0x80) {
    s += static_cast<char>(cp);
    return;
  }
  const int more = cp < 0x800 ? 1 : cp < 0x10000 ? 2 : 3;
  static const uint32_t lead[4] = {0, 0xC0, 0xE0, 0xF0};
  s += static_cast<char>(lead[more] | cp >> (6 * more));
  for (int i = more - 1; i >= 0; --i) s += static_cast<char>(0x80 | (cp >> (6 * i) & 0x3F));
}

Screen::Screen(int cols, int rows) : cols_(std::max(cols, 2)), rows_(std::max(rows, 2)) {
  lines_.assign(static_cast<size_t>(rows_), blank_row());
  bottom_ = rows_ - 1;
  default_tabs();
}

void Screen::default_tabs() {
  tabs_.assign(512, false);
  for (size_t i = 8; i < tabs_.size(); i += 8) tabs_[i] = true;
}

Cell Screen::blank() const {
  Cell c;
  c.bg = bg_;
  return c;
}

Line Screen::blank_row() const { return Line(static_cast<size_t>(cols_), blank()); }

void Screen::resize(int cols, int rows) {
  cols = std::max(cols, 2);
  rows = std::max(rows, 2);
  if (cols == cols_ && rows == rows_) return;
  // Rows only ever get longer: text cut off by a larger font is back with the smaller one.
  const auto widen = [&](std::vector<Line>& v) {
    for (auto& r : v)
      if (static_cast<int>(r.size()) < cols) r.resize(static_cast<size_t>(cols));
  };
  cols_ = cols;
  const auto fit = [&](std::vector<Line>& v, int& cy, bool history) {
    while (static_cast<int>(v.size()) > rows) {
      // First what is empty below the cursor, then the top goes to the scrollback.
      if (cy < static_cast<int>(v.size()) - 1 && std::all_of(v.back().begin(), v.back().end(), plain_blank)) {
        v.pop_back();
        continue;
      }
      if (cy == 0) {
        v.pop_back();
        continue;
      }
      if (history) {
        history_.push_back(std::move(v.front()));
        ++pushed_;
      }
      v.erase(v.begin());
      --cy;
    }
    while (static_cast<int>(v.size()) < rows) {
      if (history && !history_.empty()) {  // and comes back from there
        v.insert(v.begin(), std::move(history_.back()));
        history_.pop_back();
        --pushed_;
        ++cy;
        if (static_cast<int>(v.front().size()) < cols) v.front().resize(static_cast<size_t>(cols));
      } else {
        v.push_back(Line(static_cast<size_t>(cols)));
      }
    }
  };
  widen(lines_);
  fit(lines_, cy_, !alt_);
  if (alt_) {
    widen(main_lines_);
    fit(main_lines_, saved_main_.y, true);
  }
  while (history_.size() > kHistory) history_.pop_front();
  rows_ = rows;
  top_ = 0;
  bottom_ = rows_ - 1;
  wrap_pending_ = false;
  clamp_cursor();
  dirty_ = true;
}

const Line& Screen::line(int64_t id) const {
  static const Line empty;
  if (id >= pushed_) return id - pushed_ < rows_ ? lines_[static_cast<size_t>(id - pushed_)] : empty;
  const int64_t i = id - oldest();
  return i >= 0 ? history_[static_cast<size_t>(i)] : empty;
}

std::string Screen::take_reply() {
  std::string r;
  r.swap(reply_);
  return r;
}
bool Screen::take_dirty() { return std::exchange(dirty_, false); }
bool Screen::take_bell() { return std::exchange(bell_, false); }

std::string Screen::text(int y) const { return row_text(lines_[static_cast<size_t>(y)], 0, cols_ - 1); }

std::string Screen::text(int64_t id0, int x0, int64_t id1, int x1) const {
  id0 = std::max(id0, oldest());
  id1 = std::min(id1, pushed_ + rows_ - 1);
  std::string out;
  for (int64_t id = id0; id <= id1; ++id) {
    if (id > id0 && !wrapped(id - 1)) out += '\n';
    out += row_text(line(id), id == id0 ? x0 : 0, id == id1 ? x1 : 1 << 20, id == id1 || !wrapped(id));
  }
  return out;
}

void Screen::clamp_cursor() {
  cx_ = std::clamp(cx_, 0, cols_ - 1);
  cy_ = std::clamp(cy_, 0, rows_ - 1);
}

void Screen::feed(const char* data, size_t n) {
  if (n) dirty_ = true;
  const auto end_string = [&] {
    if (is_osc_ && (osc_.rfind("0;", 0) == 0 || osc_.rfind("2;", 0) == 0)) title_ = osc_.substr(2);
    state_ = State::Ground;
  };
  for (size_t i = 0; i < n; ++i) {
    const uint8_t b = static_cast<uint8_t>(data[i]);
    if (state_ == State::Osc || state_ == State::Dcs) {
      // A string ends with BEL or ESC \. A line end means it was noise: a serial line must not go silent.
      if (b == 0x07 || b == 0x18 || b == 0x1A) end_string();
      else if (b == 0x1B) state_ = State::OscEsc;
      else if (b == '\n' || b == '\r') state_ = State::Ground;
      else if (osc_.size() < 512) osc_ += static_cast<char>(b);
      continue;
    }
    if (state_ == State::OscEsc) {
      end_string();
      if (b == '\\') continue;
      state_ = State::Esc;
      params_.clear();
      prefix_ = 0;
    }
    if (b == 0x1B) {
      state_ = State::Esc;
      params_.clear();
      prefix_ = 0;
      need_ = 0;
      continue;
    }
    if (b < 0x20) {
      if (b == 0x18 || b == 0x1A) state_ = State::Ground;
      else execute(b);
      continue;
    }
    switch (state_) {
      case State::Ground:
        if (b == 0x7F) break;
        if (b < 0x80) {
          if (need_) need_ = 0, put(0xFFFD);
          put(b);
        } else if (charset == Charset::Latin1) {
          if (b >= 0xA0) put(b);
        } else if (charset == Charset::Cp437) {
          put(kCp437[b - 0x80]);
        } else if ((b & 0xC0) == 0x80 && need_ > 0) {
          cp_ = cp_ << 6 | (b & 0x3F);
          if (--need_ == 0) put(cp_);
        } else {
          if (need_) need_ = 0, put(0xFFFD);
          if ((b & 0xE0) == 0xC0) cp_ = b & 0x1F, need_ = 1;
          else if ((b & 0xF0) == 0xE0) cp_ = b & 0x0F, need_ = 2;
          else if ((b & 0xF8) == 0xF0) cp_ = b & 0x07, need_ = 3;
          else put(0xFFFD);
        }
        break;
      case State::Esc:
        if (b == '[') {
          state_ = State::Csi;
        } else if (b == ']' || b == 'P' || b == '_' || b == '^' || b == 'X') {
          is_osc_ = b == ']';
          state_ = is_osc_ ? State::Osc : State::Dcs;
          osc_.clear();
        } else if (b == '(' || b == ')') {
          which_set_ = b == ')';
          state_ = State::Charset;
        } else if (b == '#') {
          state_ = State::Hash;
        } else if (b == '%' || b == ' ' || b == '*' || b == '+') {
          state_ = State::Skip;
        } else {
          state_ = State::Ground;
          esc_dispatch(b);
        }
        break;
      case State::Charset:
        graphics_[which_set_] = b == '0';
        state_ = State::Ground;
        break;
      case State::Hash:
        state_ = State::Ground;
        if (b == '8')  // the alignment test: a screen full of E
          for (auto& l : lines_)
            for (int x = 0; x < cols_; ++x) l[static_cast<size_t>(x)] = Cell{'E', kDefault, kDefault, 0};
        break;
      case State::Skip: state_ = State::Ground; break;
      case State::Csi:
        if (b >= 0x40 && b <= 0x7E) {
          state_ = State::Ground;
          csi_dispatch(b);
        } else if (b >= '<' && b <= '?') {
          prefix_ = static_cast<char>(b);
        } else if (params_.size() < 96) {
          params_ += static_cast<char>(b);
        }
        break;
      default: break;
    }
  }
}

void Screen::execute(uint8_t c) {
  switch (c) {
    case 0x07: bell_ = true; break;
    case 0x08:
      if (cx_ > 0 && !wrap_pending_) --cx_;
      wrap_pending_ = false;
      break;
    case 0x09:
      while (cx_ < cols_ - 1)
        if (tabs_[static_cast<size_t>(std::min(++cx_, 511))]) break;
      break;
    case 0x0A: case 0x0B: case 0x0C:
      if (lf_does_cr || newline_mode_) cx_ = 0;
      wrap_pending_ = false;
      index();
      break;
    case 0x0D:
      cx_ = 0;
      wrap_pending_ = false;
      if (cr_does_lf) index();
      break;
    case 0x0E: shift_ = 1; break;
    case 0x0F: shift_ = 0; break;
    default: break;
  }
}

void Screen::put_cell(uint32_t cp, uint8_t extra) {
  if (wrap_pending_ && autowrap_) {
    live(cy_).back().attr |= kWrapped;
    cx_ = 0;
    index();
  }
  wrap_pending_ = false;
  if (insert_) insert_cells(1);
  live(cy_)[static_cast<size_t>(cx_)] = Cell{cp, fg_, bg_, static_cast<uint8_t>(attr_ | extra)};
  if (cx_ == cols_ - 1) wrap_pending_ = true;
  else ++cx_;
}

void Screen::put(uint32_t cp) {
  if (graphics_[shift_]) cp = dec_graphic(cp);
  const int w = width_of(cp);
  if (w == 0) return;  // accents of their own: the letter before keeps its place
  if (w == 2 && cx_ == cols_ - 1 && autowrap_ && !wrap_pending_) wrap_pending_ = true;  // doesn't fit in half
  put_cell(cp, 0);
  if (w == 2 && !wrap_pending_) put_cell(' ', kWideTail);
  last_char_ = cp;
}

bool Screen::wrapped(int64_t id) const {
  const Line& l = line(id);
  return id < first_live() + rows_ - 1 && static_cast<int>(l.size()) == cols_ && (l.back().attr & kWrapped);
}

void Screen::index() {
  if (cy_ == bottom_) scroll_up(top_, bottom_, 1, true);
  else if (cy_ < rows_ - 1) ++cy_;
}

void Screen::reverse_index() {
  if (cy_ == top_) scroll_down(top_, bottom_, 1);
  else if (cy_ > 0) --cy_;
}

void Screen::scroll_up(int top, int bottom, int n, bool keep) {
  n = std::clamp(n, 0, bottom - top + 1);
  for (int i = 0; i < n; ++i) {
    if (keep && top == 0 && !alt_) {
      Line l = std::move(live(0));
      while (!l.empty() && plain_blank(l.back())) l.pop_back();
      l.shrink_to_fit();
      history_.push_back(std::move(l));
      ++pushed_;
      if (history_.size() > kHistory) history_.pop_front();
    }
    lines_.erase(lines_.begin() + top);
    lines_.insert(lines_.begin() + bottom, blank_row());
  }
}

void Screen::scroll_down(int top, int bottom, int n) {
  n = std::clamp(n, 0, bottom - top + 1);
  for (int i = 0; i < n; ++i) {
    lines_.erase(lines_.begin() + bottom);
    lines_.insert(lines_.begin() + top, blank_row());
  }
}

void Screen::clear_cells(int y, int x0, int x1) {
  Line& l = live(y);
  if (x1 >= cols_) l.resize(static_cast<size_t>(cols_));  // also what a larger font had cut off
  for (int x = std::max(0, x0); x < std::min(x1, cols_); ++x) l[static_cast<size_t>(x)] = blank();
}

void Screen::insert_cells(int n) {
  n = std::min(n, cols_ - cx_);
  auto from = live(cy_).begin() + cx_, to = live(cy_).begin() + cols_;
  std::move_backward(from, to - n, to);
  std::fill(from, from + n, blank());
}

void Screen::delete_cells(int n) {
  n = std::min(n, cols_ - cx_);
  auto from = live(cy_).begin() + cx_, to = live(cy_).begin() + cols_;
  std::move(from + n, to, from);
  std::fill(to - n, to, blank());
}

int Screen::param(size_t i, int def) const { return i < parsed_.size() && parsed_[i] >= 0 ? parsed_[i] : def; }

void Screen::soft_reset() {
  fg_ = bg_ = kDefault;
  attr_ = 0;
  top_ = 0;
  bottom_ = rows_ - 1;
  autowrap_ = cursor_visible_ = true;
  origin_ = app_cursor_ = insert_ = wrap_pending_ = bracketed_ = newline_mode_ = false;
  graphics_[0] = graphics_[1] = false;
  shift_ = 0;
  saved_ = Saved{};
}

void Screen::reset() {
  soft_reset();
  if (alt_) main_lines_.clear(), alt_ = false;
  for (auto& l : lines_) l = blank_row();
  cx_ = cy_ = 0;
  state_ = State::Ground;
  need_ = 0;
  default_tabs();
  dirty_ = true;
}

void Screen::save_cursor(Saved& s) const { s = Saved{cx_, cy_, fg_, bg_, attr_, {graphics_[0], graphics_[1]}, shift_, origin_}; }

void Screen::load_cursor(const Saved& s) {
  cx_ = s.x, cy_ = s.y, fg_ = s.fg, bg_ = s.bg, attr_ = s.attr, shift_ = s.shift, origin_ = s.origin;
  graphics_[0] = s.graphics[0], graphics_[1] = s.graphics[1];
  wrap_pending_ = false;
  clamp_cursor();
}

void Screen::esc_dispatch(uint8_t c) {
  switch (c) {
    case '7': save_cursor(saved_); break;
    case '8': load_cursor(saved_); break;
    case 'D': wrap_pending_ = false; index(); break;
    case 'E': wrap_pending_ = false; cx_ = 0; index(); break;
    case 'M': wrap_pending_ = false; reverse_index(); break;
    case 'H': tabs_[static_cast<size_t>(std::min(cx_, 511))] = true; break;
    case 'Z': reply_ += "\x1b[?6c"; break;
    case 'c': reset(); break;
    default: break;
  }
}

void Screen::set_mode(bool on) {
  for (size_t i = 0; i < std::max<size_t>(parsed_.size(), 1); ++i) {
    const int p = param(i, 0);
    if (prefix_ == '?') {
      switch (p) {
        case 1: app_cursor_ = on; break;
        case 6: origin_ = on; cx_ = 0; cy_ = on ? top_ : 0; break;
        case 7: autowrap_ = on; break;
        case 25: cursor_visible_ = on; break;
        case 2004: bracketed_ = on; break;
        case 1048: if (on) save_cursor(saved_); else load_cursor(saved_); break;
        case 47: case 1047: case 1049:
          if (on == alt_) break;
          if (on) {
            save_cursor(saved_main_);
            main_lines_ = lines_;
            for (auto& l : lines_) l = blank_row();
          } else {
            lines_ = std::move(main_lines_);
            main_lines_.clear();
            if (p == 1049) load_cursor(saved_main_);
          }
          alt_ = on;
          top_ = 0;
          bottom_ = rows_ - 1;
          clamp_cursor();
          break;
        default: break;
      }
    } else if (!prefix_) {
      if (p == 4) insert_ = on;
      if (p == 20) newline_mode_ = on;
    }
  }
}

void Screen::sgr() {
  if (parsed_.empty()) parsed_.push_back(0);
  for (size_t i = 0; i < parsed_.size(); ++i) {
    const int p = std::max(0, parsed_[i]);
    if (p == 0) fg_ = bg_ = kDefault, attr_ = 0;
    else if (p == 1) attr_ |= kBold;
    else if (p == 2) attr_ |= kDim;
    else if (p == 4 || p == 21) attr_ |= kUnderline;
    else if (p == 7) attr_ |= kInverse;
    else if (p == 22) attr_ &= static_cast<uint8_t>(~(kBold | kDim));
    else if (p == 24) attr_ &= static_cast<uint8_t>(~kUnderline);
    else if (p == 27) attr_ &= static_cast<uint8_t>(~kInverse);
    else if (p >= 30 && p <= 37) fg_ = palette(p - 30);
    else if (p == 39) fg_ = kDefault;
    else if (p >= 40 && p <= 47) bg_ = palette(p - 40);
    else if (p == 49) bg_ = kDefault;
    else if (p >= 90 && p <= 97) fg_ = palette(p - 82);
    else if (p >= 100 && p <= 107) bg_ = palette(p - 92);
    else if (p == 38 || p == 48) {
      uint32_t c = kDefault;
      if (param(i + 1, 0) == 5) {
        c = palette(param(i + 2, 0));
        i += 2;
      } else if (param(i + 1, 0) == 2) {
        c = 0;
        for (size_t k = 2; k < 5; ++k) c = c << 8 | static_cast<uint32_t>(std::clamp(param(i + k, 0), 0, 255));
        i += 4;
      }
      (p == 38 ? fg_ : bg_) = c;
    }
  }
}

void Screen::csi_dispatch(uint8_t f) {
  parsed_.clear();
  std::string middle;  // intermediate characters
  int v = -1;
  for (char ch : params_) {
    if (ch >= '0' && ch <= '9') v = std::min(std::max(v, 0) * 10 + (ch - '0'), 99999);
    else if (ch == ';' || ch == ':') parsed_.push_back(v), v = -1;
    else middle += ch;
  }
  if (!params_.empty()) parsed_.push_back(v);
  if (!middle.empty()) {
    if (f == 'p' && middle == "!") soft_reset();
    return;
  }
  if (prefix_ && f != 'h' && f != 'l' && f != 'c' && f != 'J' && f != 'K') return;
  const int n = std::max(1, param(0, 1));
  if (f != 'b' && f != 'm' && f != 'n' && f != 'c') wrap_pending_ = false;
  const int floor = origin_ ? top_ : 0;
  switch (f) {
    case 'A': cy_ = std::max(cy_ < top_ ? 0 : top_, cy_ - n); break;
    case 'B': case 'e': cy_ = std::min(cy_ > bottom_ ? rows_ - 1 : bottom_, cy_ + n); break;
    case 'C': case 'a': cx_ = std::min(cols_ - 1, cx_ + n); break;
    case 'D': cx_ = std::max(0, cx_ - n); break;
    case 'E': cx_ = 0; cy_ = std::min(cy_ > bottom_ ? rows_ - 1 : bottom_, cy_ + n); break;
    case 'F': cx_ = 0; cy_ = std::max(cy_ < top_ ? 0 : top_, cy_ - n); break;
    case 'G': case '`': cx_ = n - 1; break;
    case 'd': cy_ = std::min(n - 1 + floor, origin_ ? bottom_ : rows_ - 1); break;
    case 'H': case 'f':
      cy_ = std::min(n - 1 + floor, origin_ ? bottom_ : rows_ - 1);
      cx_ = std::max(1, param(1, 1)) - 1;
      break;
    case 'I': for (int i = 0; i < n && cx_ < cols_ - 1; ++i) execute('\t'); break;
    case 'Z':
      for (int i = 0; i < n && cx_ > 0; ++i)
        while (cx_ > 0 && !tabs_[static_cast<size_t>(std::min(--cx_, 511))]) {}
      break;
    case 'g':
      if (param(0, 0) == 3) tabs_.assign(512, false);
      else tabs_[static_cast<size_t>(std::min(cx_, 511))] = false;
      break;
    case 'J': {
      const int m = param(0, 0);
      if (m == 3) { history_.clear(); break; }
      if (m == 2 && !alt_ && cy_ > 0) {
        // As PuTTY does: what is erased goes to the scrollback, not away.
        int last = rows_ - 1;
        while (last >= 0 && text(last).empty()) --last;
        if (last >= 0) {
          const int t = top_;
          top_ = 0;
          scroll_up(0, rows_ - 1, last + 1, true);
          top_ = t;
        }
      }
      if (m == 0) clear_cells(cy_, cx_, cols_);
      if (m == 1) clear_cells(cy_, 0, cx_ + 1);
      for (int y = 0; y < rows_; ++y)
        if (m == 2 || (m == 0 && y > cy_) || (m == 1 && y < cy_)) clear_cells(y, 0, cols_);
      break;
    }
    case 'K': clear_cells(cy_, param(0, 0) == 0 ? cx_ : 0, param(0, 0) == 1 ? cx_ + 1 : cols_); break;
    case 'L': if (cy_ >= top_ && cy_ <= bottom_) scroll_down(cy_, bottom_, n), cx_ = 0; break;
    case 'M': if (cy_ >= top_ && cy_ <= bottom_) scroll_up(cy_, bottom_, n, false), cx_ = 0; break;
    case 'P': delete_cells(n); break;
    case '@': insert_cells(n); break;
    case 'X': clear_cells(cy_, cx_, std::min(cols_, cx_ + n)); break;
    case 'S': scroll_up(top_, bottom_, n, true); break;
    case 'T': scroll_down(top_, bottom_, n); break;
    case 'b': for (int i = 0; i < std::min(n, 1000); ++i) put_cell(last_char_, 0); break;
    case 'r': {
      const int t = std::max(1, param(0, 1)) - 1, b = std::min(std::max(1, param(1, rows_)), rows_) - 1;
      top_ = t < b ? t : 0;
      bottom_ = t < b ? b : rows_ - 1;
      cx_ = 0;
      cy_ = origin_ ? top_ : 0;
      break;
    }
    case 's': save_cursor(saved_); break;
    case 'u': load_cursor(saved_); break;
    case 'h': set_mode(true); break;
    case 'l': set_mode(false); break;
    case 'm': sgr(); break;
    case 'n':
      if (param(0, 0) == 6) reply_ += "\x1b[" + std::to_string(cy_ + 1 - floor) + ";" + std::to_string(cx_ + 1) + "R";
      else if (param(0, 0) == 5) reply_ += "\x1b[0n";
      break;
    case 'c':
      if (param(0, 0) == 0) reply_ += prefix_ == '>' ? "\x1b[>0;136;0c" : "\x1b[?6c";
      break;
    case 't':
      if (param(0, 0) == 18) reply_ += "\x1b[8;" + std::to_string(rows_) + ";" + std::to_string(cols_) + "t";
      break;
    default: break;
  }
  clamp_cursor();
}

}  // namespace zutty::term
