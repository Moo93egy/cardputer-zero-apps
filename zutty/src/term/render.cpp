#include "term/render.h"

#include <algorithm>

namespace zutty::term {

const Scheme kSchemes[kSchemeCount] = {
    {"zutty", "Zutty dark", 0xD6DEE8, 0x081018, 0xFFFFFF, 0xFFC83D,
     {0x1B2430, 0xF0616D, 0x5FD38D, 0xE9C46A, 0x5AA2FF, 0xC792EA, 0x4FD6E0, 0xD6DEE8, 0x6B7889, 0xFF8A93, 0x8CF0B0, 0xFFE08A, 0x8CC0FF, 0xE0B3FF, 0x86ECF3, 0xFFFFFF}},
    {"putty", "PuTTY classic", 0xBBBBBB, 0x000000, 0xFFFFFF, 0x00FF00,
     {0x000000, 0xBB0000, 0x00BB00, 0xBBBB00, 0x0000BB, 0xBB00BB, 0x00BBBB, 0xBBBBBB, 0x555555, 0xFF5555, 0x55FF55, 0xFFFF55, 0x5555FF, 0xFF55FF, 0x55FFFF, 0xFFFFFF}},
    {"green", "Green screen", 0x33E070, 0x001000, 0xA8FFC4, 0xA8FFC4,
     {0x003010, 0xE0E060, 0x33E070, 0xA8FFC4, 0x22A050, 0x70E0A0, 0x50F0B0, 0x33E070, 0x208048, 0xF0F090, 0x70FFA0, 0xD0FFE0, 0x44C878, 0xA0F0C0, 0x90FFD0, 0xE8FFF0}},
    {"amber", "Amber screen", 0xFFB000, 0x100800, 0xFFE0A0, 0xFFE0A0,
     {0x302000, 0xFF7040, 0xE0B040, 0xFFD060, 0xC08020, 0xFF9050, 0xF0C870, 0xFFB000, 0x906010, 0xFFA080, 0xF0D080, 0xFFE8A0, 0xE0A040, 0xFFB890, 0xFFE0B0, 0xFFF4E0}},
    {"paper", "Black on white", 0x101010, 0xF8F8F8, 0x000000, 0x0060C0,
     {0x000000, 0xB01020, 0x107030, 0x806000, 0x1040B0, 0x802090, 0x006878, 0xC0C0C0, 0x606060, 0xD02030, 0x188040, 0x907000, 0x2060E0, 0xA030B0, 0x007888, 0xF8F8F8}},
};

const uint16_t* glyph(const BitmapFont& f, uint32_t cp) {
  if (cp > 0xFFFF) return nullptr;
  const uint16_t* e = f.codes + f.count;
  const uint16_t* p = std::lower_bound(f.codes, e, static_cast<uint16_t>(cp));
  return p != e && *p == cp ? f.rows + (p - f.codes) * f.h : nullptr;
}

namespace {

uint16_t rgb565(uint32_t c) { return static_cast<uint16_t>((c >> 8 & 0xF800) | (c >> 5 & 0x07E0) | (c >> 3 & 0x001F)); }

// Lines of a box drawing character: 1 light, 2 heavy, 3 double, for up, right, down, left.
struct Arms {
  uint8_t u, r, d, l;
};
bool arms_of(uint32_t c, Arms& a) {
  // U+2500..U+257F as digits: up right down left.
  static const char* const t[128] = {
      "0101", "0202", "1010", "2020", "0101", "0202", "1010", "2020", "0101", "0202", "1010", "2020", "0110", "0210", "0120", "0220",
      "0011", "0012", "0021", "0022", "1100", "1200", "2100", "2200", "1001", "1002", "2001", "2002", "1110", "1210", "2110", "1120",
      "2120", "2210", "1220", "2220", "1011", "1012", "2011", "1021", "2021", "2012", "1022", "2022", "0111", "0112", "0211", "0212",
      "0121", "0122", "0221", "0222", "1101", "1102", "1201", "1202", "2101", "2102", "2201", "2202", "1111", "1112", "1211", "1212",
      "2111", "1121", "2121", "2112", "2211", "1122", "1221", "2212", "1222", "2122", "2221", "2222", "0101", "0202", "1010", "2020",
      "0303", "3030", "0310", "0130", "0330", "0013", "0031", "0033", "1300", "3100", "3300", "1003", "3001", "3003", "1310", "3130",
      "3330", "1013", "3031", "3033", "0313", "0131", "0333", "1303", "3101", "3303", "1313", "3131", "3333", "0110", "0011", "1001",
      "1100", "", "", "", "0001", "1000", "0100", "0010", "0002", "2000", "0200", "0020", "0201", "1020", "0102", "2010"};
  if (c < 0x2500 || c > 0x257F) return false;
  const char* s = t[c - 0x2500];
  if (!*s) return false;
  a = Arms{static_cast<uint8_t>(s[0] - '0'), static_cast<uint8_t>(s[1] - '0'), static_cast<uint8_t>(s[2] - '0'), static_cast<uint8_t>(s[3] - '0')};
  return true;
}

struct Canvas {
  uint16_t* px;
  int w, h;
  void fill(int x0, int y0, int x1, int y1, uint16_t c) const {
    x0 = std::max(x0, 0), y0 = std::max(y0, 0), x1 = std::min(x1, w), y1 = std::min(y1, h);
    for (int y = y0; y < y1; ++y) std::fill(px + y * w + x0, px + y * w + std::max(x0, x1), c);
  }
};

void box(const Canvas& cv, int x, int y, int cw, int ch, Arms a, uint16_t c) {
  const int mx = x + (cw - 1) / 2, my = y + (ch - 1) / 2;
  const bool room = cw >= 5;  // for double lines
  const auto vertical = [&](int kind, int y0, int y1) {
    if (!kind) return;
    if (kind == 3 && room) cv.fill(mx - 1, y0, mx, y1, c), cv.fill(mx + 1, y0, mx + 2, y1, c);
    else cv.fill(mx, y0, mx + (kind == 2 ? 2 : 1), y1, c);
  };
  const auto horizontal = [&](int kind, int x0, int x1) {
    if (!kind) return;
    if (kind == 3 && room) cv.fill(x0, my - 1, x1, my, c), cv.fill(x0, my + 1, x1, my + 2, c);
    else cv.fill(x0, my, x1, my + (kind == 2 ? 2 : 1), c);
  };
  const int ex = (a.u == 3 || a.d == 3) && room ? 1 : 0, ey = (a.l == 3 || a.r == 3) && room ? 1 : 0;
  vertical(a.u, y, my + 1 + ey);
  vertical(a.d, my - ey, y + ch);
  horizontal(a.l, x, mx + 1 + ex);
  horizontal(a.r, mx - ex, x + cw);
}

bool block(const Canvas& cv, int x, int y, int w, int h, uint32_t c, uint16_t fg) {
  if (c < 0x2580 || c > 0x259F) return false;
  if (c == 0x2580) cv.fill(x, y, x + w, y + h / 2, fg);
  else if (c <= 0x2588) cv.fill(x, y + h - (h * static_cast<int>(c - 0x2580) + 4) / 8, x + w, y + h, fg);
  else if (c <= 0x258F) cv.fill(x, y, x + (w * static_cast<int>(0x2590 - c) + 4) / 8, y + h, fg);
  else if (c == 0x2590) cv.fill(x + w / 2, y, x + w, y + h, fg);
  else if (c <= 0x2593) {
    for (int j = 0; j < h; ++j)
      for (int i = 0; i < w; ++i) {
        const int k = (x + i) % 2 + (y + j) % 2 * 2;  // 0..3
        if (c == 0x2591 ? k == 0 : c == 0x2592 ? k == 0 || k == 3 : k != 1) cv.fill(x + i, y + j, x + i + 1, y + j + 1, fg);
      }
  } else if (c == 0x2594) cv.fill(x, y, x + w, y + std::max(1, h / 8), fg);
  else if (c == 0x2595) cv.fill(x + w - 1, y, x + w, y + h, fg);
  else {
    static const uint8_t quarter[10] = {4, 8, 1, 13, 9, 7, 11, 2, 6, 14};  // 1 ul, 2 ur, 4 ll, 8 lr
    const int q = quarter[c - 0x2596];
    if (q & 1) cv.fill(x, y, x + w / 2, y + h / 2, fg);
    if (q & 2) cv.fill(x + w / 2, y, x + w, y + h / 2, fg);
    if (q & 4) cv.fill(x, y + h / 2, x + w / 2, y + h, fg);
    if (q & 8) cv.fill(x + w / 2, y + h / 2, x + w, y + h, fg);
  }
  return true;
}

}  // namespace

void render(const Screen& s, const View& v, const Scheme& sc, uint16_t* px, int w, int h) {
  const BitmapFont& f = kFonts[std::clamp(v.font, 0, kFontCount - 1)];
  const Canvas cv{px, w, h};
  cv.fill(0, 0, w, h, rgb565(sc.bg));
  const auto color = [&](uint32_t c, bool fg, bool bold) -> uint32_t {
    if (c == kDefault) return fg ? (bold ? sc.bold : sc.fg) : sc.bg;
    if (c >= kIndexed) {
      const uint32_t i = c - kIndexed;
      return sc.ansi[(fg && bold && i < 8 ? i + 8 : i) & 15];
    }
    return c;
  };
  int64_t a_id = v.from_id, b_id = v.mark_id;
  int a_x = v.from_x, b_x = v.mark_x;
  if (a_id > b_id || (a_id == b_id && a_x > b_x)) std::swap(a_id, b_id), std::swap(a_x, b_x);
  const bool folded = !v.rows.empty();
  const int rows = folded ? std::min(h / f.h, static_cast<int>(v.rows.size())) : h / f.h;
  const int ox = (w % f.w) / 2, oy = (h % f.h) / 2;  // what is left over goes around it
  const Cell none;
  for (int y = 0; y < rows; ++y) {
    const Piece p = folded ? v.rows[static_cast<size_t>(y)] : Piece{v.top + y, v.left, s.cols(), 0};
    for (int i = p.indent; i < w / f.w && p.x0 + i - p.indent < p.x1; ++i) {
      int x = p.x0 + i - p.indent;
      const int64_t id = p.id + x / s.cols();
      x %= s.cols();
      const Line& l = s.line(id);
      const Cell& c = x < static_cast<int>(l.size()) ? l[static_cast<size_t>(x)] : none;
      uint32_t fg = color(c.fg, true, c.attr & kBold), bg = color(c.bg, false, false);
      if (c.attr & kDim) fg = (fg >> 1 & 0x7F7F7F) + (bg >> 1 & 0x7F7F7F);
      if (c.attr & kInverse) std::swap(fg, bg);
      const bool marked = v.mark && v.selecting && (id > a_id || (id == a_id && x >= a_x)) && (id < b_id || (id == b_id && x <= b_x));
      if (marked) std::swap(fg, bg);
      const bool cursor = v.mark ? id == v.mark_id && x == v.mark_x
                                 : v.cursor && s.cursor_visible() && id == s.first_live() + s.cursor_y() && x == s.cursor_x();
      if (cursor) fg = sc.bg, bg = sc.cursor;
      const int px0 = ox + i * f.w, py0 = oy + y * f.h;
      if (bg != sc.bg) cv.fill(px0, py0, px0 + f.w, py0 + f.h, rgb565(bg));
      const uint16_t ink = rgb565(fg);
      Arms a;
      if (c.ch != ' ' && c.ch != 0xA0) {
        if (arms_of(c.ch, a)) {
          box(cv, px0, py0, f.w, f.h, a, ink);
        } else if (!block(cv, px0, py0, f.w, f.h, c.ch, ink)) {
          if (const uint16_t* g = glyph(f, c.ch)) {
            for (int gy = 0; gy < f.h; ++gy)
              for (int gx = 0; gx < f.w; ++gx)
                if (g[gy] >> gx & 1) px[(py0 + gy) * w + px0 + gx] = ink;
          } else {  // not in the font: a hollow box
            cv.fill(px0, py0 + 1, px0 + f.w - 1, py0 + 2, ink);
            cv.fill(px0, py0 + f.h - 2, px0 + f.w - 1, py0 + f.h - 1, ink);
            cv.fill(px0, py0 + 1, px0 + 1, py0 + f.h - 1, ink);
            cv.fill(px0 + f.w - 2, py0 + 1, px0 + f.w - 1, py0 + f.h - 1, ink);
          }
        }
      }
      if (c.attr & kUnderline) cv.fill(px0, py0 + f.h - 1, px0 + f.w, py0 + f.h, ink);
    }
  }
}

}  // namespace zutty::term
