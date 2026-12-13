#include "pve/term.h"

#include <algorithm>
#include <cstdlib>

namespace proxzero::term {
namespace {

constexpr size_t kHistory = 300;

const uint32_t kPalette16[16] = {0x000000, 0xCD3131, 0x0DBC79, 0xE5E510, 0x2472C8, 0xBC3FBC, 0x11A8CD, 0xE5E5E5,
                                 0x666666, 0xF14C4C, 0x23D18B, 0xF5F543, 0x3B8EEA, 0xD670D6, 0x29B8DB, 0xFFFFFF};

uint32_t palette(int i) {
  if (i < 0) return kDefault;
  if (i < 16) return kPalette16[i];
  if (i < 232) {
    i -= 16;
    static const int lv[6] = {0, 95, 135, 175, 215, 255};
    return (uint32_t(lv[i / 36]) << 16) | (uint32_t(lv[(i / 6) % 6]) << 8) | uint32_t(lv[i % 6]);
  }
  if (i < 256) {
    const uint32_t g = static_cast<uint32_t>(8 + (i - 232) * 10);
    return (g << 16) | (g << 8) | g;
  }
  return kDefault;
}

// DEC special graphics (ESC ( 0) to Unicode box drawing.
uint32_t dec_graphic(uint32_t c) {
  switch (c) {
    case 'j': return 0x2518; case 'k': return 0x2510; case 'l': return 0x250C; case 'm': return 0x2514;
    case 'n': return 0x253C; case 'q': return 0x2500; case 't': return 0x251C; case 'u': return 0x2524;
    case 'v': return 0x2534; case 'w': return 0x252C; case 'x': return 0x2502; case 'a': return 0x2592;
    case '`': return 0x25C6; case 'f': return 0x00B0; case 'g': return 0x00B1; case '~': return 0x00B7;
    case 'y': return 0x2264; case 'z': return 0x2265; case '0': return 0x2588;
    default: return c;
  }
}

}  // namespace

Screen::Screen(int cols, int rows) : cols_(std::max(cols, 2)), rows_(std::max(rows, 2)) {
  lines_.assign(static_cast<size_t>(rows_), blank_row());
  bottom_ = rows_ - 1;
}

Cell Screen::blank() const {
  Cell c;
  c.bg = bg_;
  return c;
}

std::vector<Cell> Screen::blank_row() const { return std::vector<Cell>(static_cast<size_t>(cols_), blank()); }

void Screen::resize(int cols, int rows) {
  cols = std::max(cols, 2);
  rows = std::max(rows, 2);
  if (cols == cols_ && rows == rows_) return;
  auto fit = [&](std::vector<Cell>& r) { r.resize(static_cast<size_t>(cols), Cell()); };
  for (auto& r : lines_) fit(r);
  for (auto& r : saved_lines_) fit(r);
  for (auto& r : history_) fit(r);
  cols_ = cols;
  // Shrinking: push the top lines into the history so the cursor line stays visible.
  while (static_cast<int>(lines_.size()) > rows) {
    if (cy_ > 0) {
      if (!alt_) history_.push_back(lines_.front());
      lines_.erase(lines_.begin());
      --cy_;
    } else {
      lines_.pop_back();
    }
  }
  while (static_cast<int>(lines_.size()) < rows) lines_.push_back(blank_row());
  if (!saved_lines_.empty()) saved_lines_.resize(static_cast<size_t>(rows), blank_row());
  while (history_.size() > kHistory) history_.pop_front();
  rows_ = rows;
  top_ = 0;
  bottom_ = rows_ - 1;
  clamp_cursor();
  dirty_ = true;
}

const std::vector<Cell>& Screen::row(int y, int scroll) const {
  scroll = std::clamp(scroll, 0, static_cast<int>(history_.size()));
  const int h = static_cast<int>(history_.size());
  const int idx = y - scroll;  // < 0: from the history
  if (idx < 0) return history_[static_cast<size_t>(h + idx)];
  return lines_[static_cast<size_t>(std::clamp(idx, 0, rows_ - 1))];
}

std::string Screen::take_reply() {
  std::string r;
  r.swap(reply_);
  return r;
}

bool Screen::take_dirty() {
  const bool d = dirty_;
  dirty_ = false;
  return d;
}

std::string Screen::text(int y) const {
  std::string out;
  for (const Cell& c : lines_[static_cast<size_t>(y)]) {
    const uint32_t cp = c.ch;
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) out += static_cast<char>(0xC0 | (cp >> 6)), out += static_cast<char>(0x80 | (cp & 0x3F));
    else if (cp < 0x10000)
      out += static_cast<char>(0xE0 | (cp >> 12)), out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)),
          out += static_cast<char>(0x80 | (cp & 0x3F));
    else
      out += static_cast<char>(0xF0 | (cp >> 18)), out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)),
          out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)), out += static_cast<char>(0x80 | (cp & 0x3F));
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

void Screen::clamp_cursor() {
  cx_ = std::clamp(cx_, 0, cols_ - 1);
  cy_ = std::clamp(cy_, 0, rows_ - 1);
}

void Screen::feed(const char* data, size_t n) {
  if (n) dirty_ = true;
  for (size_t i = 0; i < n; ++i) {
    const uint8_t b = static_cast<uint8_t>(data[i]);
    // Strings (OSC, DCS) end with BEL or ESC \.
    if (state_ == State::Osc || state_ == State::Dcs) {
      if (b == 0x07) {
        if (state_ == State::Osc && (osc_.rfind("0;", 0) == 0 || osc_.rfind("2;", 0) == 0)) title_ = osc_.substr(2);
        state_ = State::Ground;
      } else if (b == 0x1b) {
        string_osc_ = state_ == State::Osc;
        state_ = State::OscEsc;
      } else if (osc_.size() < 512) {
        osc_ += static_cast<char>(b);
      }
      continue;
    }
    if (state_ == State::OscEsc) {
      if (string_osc_ && (osc_.rfind("0;", 0) == 0 || osc_.rfind("2;", 0) == 0)) title_ = osc_.substr(2);
      state_ = State::Ground;
      if (b == '\\') continue;
    }
    if (b == 0x1b) {
      state_ = State::Esc;
      params_.clear();
      private_ = false;
      need_ = 0;
      continue;
    }
    if (b < 0x20 || b == 0x7f) {
      if (b != 0x7f) execute(b);
      continue;
    }
    switch (state_) {
      case State::Ground: {
        if (need_ > 0) {
          if ((b & 0xC0) == 0x80) {
            cp_ = (cp_ << 6) | (b & 0x3F);
            if (--need_ == 0) put(cp_);
            continue;
          }
          need_ = 0;
          put(0xFFFD);
        }
        if (b < 0x80) put(b);
        else if ((b & 0xE0) == 0xC0) cp_ = b & 0x1F, need_ = 1;
        else if ((b & 0xF0) == 0xE0) cp_ = b & 0x0F, need_ = 2;
        else if ((b & 0xF8) == 0xF0) cp_ = b & 0x07, need_ = 3;
        else put(0xFFFD);
        break;
      }
      case State::Esc:
        if (b == '[') {
          state_ = State::Csi;
        } else if (b == ']') {
          state_ = State::Osc;
          osc_.clear();
        } else if (b == 'P' || b == '_' || b == '^') {
          state_ = State::Dcs;
          osc_.clear();
        } else if (b == '(' || b == ')' || b == '*' || b == '+') {
          charset_g0_ = b == '(';
          state_ = State::Charset;
        } else if (b == '#' || b == '%' || b == ' ') {
          state_ = State::Charset;  // skip the next byte
          charset_g0_ = false;
        } else {
          state_ = State::Ground;
          esc_dispatch(b);
        }
        break;
      case State::Charset:
        if (charset_g0_) dec_graphics_ = b == '0';
        state_ = State::Ground;
        break;
      case State::Csi:
        if (b >= 0x40 && b <= 0x7e) {
          state_ = State::Ground;
          csi_dispatch(b);
        } else if (b == '?' || b == '>' || b == '<' || b == '=') {
          private_ = b == '?';
          if (b != '?') params_ += static_cast<char>(b);
        } else if (params_.size() < 64) {
          params_ += static_cast<char>(b);
        }
        break;
      default: break;
    }
  }
}

void Screen::execute(uint8_t c) {
  switch (c) {
    case 0x08:  // BS
      if (cx_ > 0) --cx_;
      wrap_pending_ = false;
      break;
    case 0x09: {  // HT: next multiple of 8
      cx_ = std::min(cols_ - 1, (cx_ / 8 + 1) * 8);
      wrap_pending_ = false;
      break;
    }
    case 0x0a: case 0x0b: case 0x0c: newline(); break;
    case 0x0d:
      cx_ = 0;
      wrap_pending_ = false;
      break;
    case 0x0e: dec_graphics_ = true; break;   // SO (G1), treated as line drawing
    case 0x0f: dec_graphics_ = false; break;  // SI
    default: break;  // BEL and the rest
  }
}

void Screen::put(uint32_t cp) {
  if (dec_graphics_ && cp < 0x80) cp = dec_graphic(cp);
  if (wrap_pending_ && autowrap_) {
    cx_ = 0;
    newline();
  }
  wrap_pending_ = false;
  auto& line = lines_[static_cast<size_t>(cy_)];
  if (insert_) {
    line.insert(line.begin() + cx_, blank());
    line.pop_back();
  }
  Cell& c = line[static_cast<size_t>(cx_)];
  c.ch = cp;
  c.fg = fg_;
  c.bg = bg_;
  c.attr = attr_;
  last_char_ = cp;
  if (cx_ == cols_ - 1) wrap_pending_ = true;
  else ++cx_;
}

void Screen::newline() {
  wrap_pending_ = false;
  index();
}

void Screen::index() {
  if (cy_ == bottom_) scroll_up(top_, bottom_, 1);
  else if (cy_ < rows_ - 1) ++cy_;
}

void Screen::reverse_index() {
  if (cy_ == top_) scroll_down(top_, bottom_, 1);
  else if (cy_ > 0) --cy_;
}

void Screen::scroll_up(int top, int bottom, int n) {
  n = std::clamp(n, 0, bottom - top + 1);
  for (int i = 0; i < n; ++i) {
    if (top == 0 && !alt_) {
      history_.push_back(lines_[static_cast<size_t>(top)]);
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
  if (y < 0 || y >= rows_) return;
  x0 = std::clamp(x0, 0, cols_);
  x1 = std::clamp(x1, 0, cols_);
  auto& line = lines_[static_cast<size_t>(y)];
  for (int x = x0; x < x1; ++x) line[static_cast<size_t>(x)] = blank();
}

int Screen::param(size_t i, int def) const {
  if (i >= parsed_.size() || parsed_[i] < 0) return def;
  return parsed_[i];
}

void Screen::reset() {
  fg_ = bg_ = kDefault;
  attr_ = 0;
  for (auto& l : lines_) l = blank_row();
  cx_ = cy_ = 0;
  top_ = 0;
  bottom_ = rows_ - 1;
  autowrap_ = true;
  origin_ = false;
  cursor_visible_ = true;
  app_cursor_ = false;
  insert_ = false;
  dec_graphics_ = false;
  wrap_pending_ = false;
}

void Screen::esc_dispatch(uint8_t c) {
  switch (c) {
    case '7':
      saved_cx_ = cx_, saved_cy_ = cy_, saved_fg_ = fg_, saved_bg_ = bg_, saved_attr_ = attr_;
      break;
    case '8':
      cx_ = saved_cx_, cy_ = saved_cy_, fg_ = saved_fg_, bg_ = saved_bg_, attr_ = saved_attr_;
      clamp_cursor();
      wrap_pending_ = false;
      break;
    case 'D': index(); break;
    case 'E': cx_ = 0; newline(); break;
    case 'M': reverse_index(); break;
    case 'c': reset(); break;
    default: break;  // = > (keypad modes), H (tab set), ...
  }
}

void Screen::set_mode(bool on) {
  for (size_t i = 0; i < std::max<size_t>(parsed_.size(), 1); ++i) {
    const int p = param(i, 0);
    if (private_) {
      switch (p) {
        case 1: app_cursor_ = on; break;
        case 6: origin_ = on; cx_ = 0; cy_ = on ? top_ : 0; break;
        case 7: autowrap_ = on; break;
        case 25: cursor_visible_ = on; break;
        case 47: case 1047: case 1049: {
          if (on == alt_) break;
          if (on) {
            if (p == 1049) saved_cx_ = cx_, saved_cy_ = cy_;
            saved_lines_ = lines_;
            for (auto& l : lines_) l = blank_row();
            alt_ = true;
          } else {
            if (!saved_lines_.empty()) lines_ = saved_lines_;
            saved_lines_.clear();
            alt_ = false;
            if (p == 1049) cx_ = saved_cx_, cy_ = saved_cy_;
          }
          clamp_cursor();
          break;
        }
        default: break;
      }
    } else if (p == 4) {
      insert_ = on;
    }
  }
}

void Screen::sgr() {
  if (parsed_.empty()) parsed_.push_back(0);
  for (size_t i = 0; i < parsed_.size(); ++i) {
    const int p = parsed_[i] < 0 ? 0 : parsed_[i];
    if (p == 0) fg_ = bg_ = kDefault, attr_ = 0;
    else if (p == 1) attr_ |= kBold;
    else if (p == 2) attr_ |= kDim;
    else if (p == 4) attr_ |= kUnderline;
    else if (p == 7) attr_ |= kInverse;
    else if (p == 22) attr_ &= static_cast<uint8_t>(~(kBold | kDim));
    else if (p == 24) attr_ &= static_cast<uint8_t>(~kUnderline);
    else if (p == 27) attr_ &= static_cast<uint8_t>(~kInverse);
    else if (p >= 30 && p <= 37) fg_ = palette(p - 30);
    else if (p == 39) fg_ = kDefault;
    else if (p >= 40 && p <= 47) bg_ = palette(p - 40);
    else if (p == 49) bg_ = kDefault;
    else if (p >= 90 && p <= 97) fg_ = palette(p - 90 + 8);
    else if (p >= 100 && p <= 107) bg_ = palette(p - 100 + 8);
    else if (p == 38 || p == 48) {
      uint32_t col = kDefault;
      if (i + 2 < parsed_.size() && parsed_[i + 1] == 5) {
        col = palette(parsed_[i + 2]);
        i += 2;
      } else if (i + 4 < parsed_.size() && parsed_[i + 1] == 2) {
        col = (uint32_t(std::clamp(parsed_[i + 2], 0, 255)) << 16) | (uint32_t(std::clamp(parsed_[i + 3], 0, 255)) << 8) |
              uint32_t(std::clamp(parsed_[i + 4], 0, 255));
        i += 4;
      }
      (p == 38 ? fg_ : bg_) = col;
    }
  }
}

void Screen::csi_dispatch(uint8_t f) {
  parsed_.clear();
  bool other_prefix = false;
  {
    std::string cur;
    bool have = false;
    for (char ch : params_) {
      if (ch >= '0' && ch <= '9') {
        cur += ch;
        have = true;
      } else if (ch == ';' || ch == ':') {
        parsed_.push_back(have ? std::atoi(cur.c_str()) : -1);
        cur.clear();
        have = false;
      } else {
        other_prefix = true;  // '>' '=' or intermediates
      }
    }
    if (have || !params_.empty()) parsed_.push_back(have ? std::atoi(cur.c_str()) : -1);
  }
  if (other_prefix && f != 'c' && f != 'm') return;  // secondary DA and the like: ignore
  const int n1 = std::max(1, param(0, 1));
  if (f != 'b') wrap_pending_ = false;
  switch (f) {
    case 'A': cy_ = std::max(cy_ < top_ ? 0 : top_, cy_ - n1); break;
    case 'B': cy_ = std::min(cy_ > bottom_ ? rows_ - 1 : bottom_, cy_ + n1); break;
    case 'C': case 'a': cx_ = std::min(cols_ - 1, cx_ + n1); break;
    case 'D': cx_ = std::max(0, cx_ - n1); break;
    case 'E': cx_ = 0; cy_ = std::min(bottom_, cy_ + n1); break;
    case 'F': cx_ = 0; cy_ = std::max(top_, cy_ - n1); break;
    case 'G': case '`': cx_ = std::clamp(n1 - 1, 0, cols_ - 1); break;
    case 'd': cy_ = std::clamp(n1 - 1 + (origin_ ? top_ : 0), 0, rows_ - 1); break;
    case 'H': case 'f':
      cy_ = std::clamp(std::max(1, param(0, 1)) - 1 + (origin_ ? top_ : 0), 0, rows_ - 1);
      cx_ = std::clamp(std::max(1, param(1, 1)) - 1, 0, cols_ - 1);
      break;
    case 'J': {
      const int m = param(0, 0);
      if (m == 0) {
        clear_cells(cy_, cx_, cols_);
        for (int y = cy_ + 1; y < rows_; ++y) clear_cells(y, 0, cols_);
      } else if (m == 1) {
        clear_cells(cy_, 0, cx_ + 1);
        for (int y = 0; y < cy_; ++y) clear_cells(y, 0, cols_);
      } else if (m == 2 || m == 3) {
        for (int y = 0; y < rows_; ++y) clear_cells(y, 0, cols_);
        if (m == 3) history_.clear();
      }
      break;
    }
    case 'K': {
      const int m = param(0, 0);
      if (m == 0) clear_cells(cy_, cx_, cols_);
      else if (m == 1) clear_cells(cy_, 0, cx_ + 1);
      else clear_cells(cy_, 0, cols_);
      break;
    }
    case 'L':
      if (cy_ >= top_ && cy_ <= bottom_) scroll_down(cy_, bottom_, n1);
      break;
    case 'M':
      if (cy_ >= top_ && cy_ <= bottom_) {
        for (int i = 0; i < n1; ++i) {
          lines_.erase(lines_.begin() + cy_);
          lines_.insert(lines_.begin() + bottom_, blank_row());
        }
      }
      break;
    case 'P': {
      auto& line = lines_[static_cast<size_t>(cy_)];
      const int n = std::min(n1, cols_ - cx_);
      line.erase(line.begin() + cx_, line.begin() + cx_ + n);
      line.insert(line.end(), static_cast<size_t>(n), blank());
      break;
    }
    case '@': {
      auto& line = lines_[static_cast<size_t>(cy_)];
      const int n = std::min(n1, cols_ - cx_);
      line.insert(line.begin() + cx_, static_cast<size_t>(n), blank());
      line.resize(static_cast<size_t>(cols_));
      break;
    }
    case 'X': clear_cells(cy_, cx_, cx_ + n1); break;
    case 'S': scroll_up(top_, bottom_, n1); break;
    case 'T': scroll_down(top_, bottom_, n1); break;
    case 'b':
      for (int i = 0; i < n1 && i < 1000; ++i) put(last_char_);
      break;
    case 'r': {
      const int t = std::max(1, param(0, 1)) - 1;
      const int b = std::max(1, param(1, rows_)) - 1;
      if (t < b && b < rows_) {
        top_ = t;
        bottom_ = b;
      } else {
        top_ = 0;
        bottom_ = rows_ - 1;
      }
      cx_ = 0;
      cy_ = origin_ ? top_ : 0;
      break;
    }
    case 's': saved_cx_ = cx_, saved_cy_ = cy_; break;
    case 'u': cx_ = saved_cx_, cy_ = saved_cy_; clamp_cursor(); break;
    case 'h': set_mode(true); break;
    case 'l': set_mode(false); break;
    case 'm':
      if (!other_prefix) sgr();
      break;
    case 'n':
      if (param(0, 0) == 6) reply_ += "\x1b[" + std::to_string(cy_ + 1) + ";" + std::to_string(cx_ + 1) + "R";
      else if (param(0, 0) == 5) reply_ += "\x1b[0n";
      break;
    case 'c':
      if (params_.find('>') != std::string::npos) reply_ += "\x1b[>0;0;0c";
      else reply_ += "\x1b[?1;2c";
      break;
    default: break;
  }
  clamp_cursor();
}

}  // namespace proxzero::term
