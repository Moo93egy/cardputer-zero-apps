#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "term/fold.h"
#include "term/fonts.h"
#include "term/screen.h"

namespace zutty::term {

struct Scheme {
  const char* id;
  const char* name;
  uint32_t fg, bg, bold, cursor;
  uint32_t ansi[16];
};
constexpr int kSchemeCount = 5;
extern const Scheme kSchemes[kSchemeCount];

struct View {
  int font = 2;          // index into kFonts
  int64_t top = 0;       // line id at the top
  int left = 0;          // first column shown
  std::vector<Piece> rows;  // folded lines, used instead of top and left when there are any
  bool cursor = true;    // draw the terminal's cursor
  bool mark = false;     // copy mode: a cursor of its own, and the marked text
  int64_t mark_id = 0;
  int mark_x = 0;
  bool selecting = false;
  int64_t from_id = 0;
  int from_x = 0;
};

// Draws the terminal into an RGB565 picture of w x h pixels.
void render(const Screen& s, const View& v, const Scheme& c, uint16_t* px, int w, int h);

}  // namespace zutty::term
