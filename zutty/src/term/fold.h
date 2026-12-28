#pragma once

#include <cstdint>
#include <vector>

#include "term/screen.h"

namespace zutty::term {

// One row of the picture: the cells x0 .. x1 - 1 of a line, drawn from column `indent` on. A line goes on in the next
// one when the terminal had to wrap it, so x0 can be larger than the terminal is wide.
struct Piece {
  int64_t id = 0;
  int x0 = 0, x1 = 0, indent = 0;
};

// The first line of the one that id belongs to, and the first after it.
int64_t line_start(const Screen& s, int64_t id);
int64_t line_after(const Screen& s, int64_t start);

// Splits the line that starts at `start` at its spaces and after rows of dots, for a picture narrower than the terminal. A device on a serial
// line can't know how wide the picture is and writes for 80 columns. keep_x: a column that must be on a piece (the
// cursor), -1 for none.
std::vector<Piece> fold(const Screen& s, int64_t start, int width, int keep_x);

// The number of cells up to the last one that shows something.
int line_length(const Line& l);

}  // namespace zutty::term
