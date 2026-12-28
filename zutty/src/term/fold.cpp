#include "term/fold.h"

#include <algorithm>

namespace zutty::term {
namespace {
constexpr int kIndent = 2;  // shows that a row belongs to the one above

bool blank(const Cell& c) { return (c.ch == ' ' || c.ch == 0) && c.bg == kDefault && !(c.attr & (kInverse | kUnderline | kWideTail | kWrapped)); }
}  // namespace

int line_length(const Line& l) {
  int n = static_cast<int>(l.size());
  while (n > 0 && blank(l[static_cast<size_t>(n - 1)])) --n;
  return n;
}

int64_t line_start(const Screen& s, int64_t id) {
  while (id > s.oldest() && s.wrapped(id - 1)) --id;
  return id;
}

int64_t line_after(const Screen& s, int64_t start) {
  while (s.wrapped(start)) ++start;
  return start + 1;
}

std::vector<Piece> fold(const Screen& s, int64_t start, int width, int keep_x) {
  const int64_t last = line_after(s, start) - 1;
  const int before = static_cast<int>(last - start) * s.cols();
  const int size = before + std::min(s.cols(), static_cast<int>(s.line(last).size()));  // older lines can be wider
  const int len = std::max(before + std::min(s.cols(), line_length(s.line(last))), keep_x + 1);
  const auto cell = [&](int x) -> const Cell& { return s.line(start + x / s.cols())[static_cast<size_t>(x % s.cols())]; };
  // The mark of a wrapped line doesn't make its last space a letter.
  const auto space = [&](int x) {
    if (x >= size) return true;
    Cell c = cell(x);
    c.attr &= static_cast<uint8_t>(~kWrapped);
    return blank(c);
  };
  // "Name.............Value": some switches put no space in between.
  const auto after_dots = [&](int x) { return x >= 3 && cell(x).ch != '.' && cell(x - 1).ch == '.' && cell(x - 2).ch == '.' && cell(x - 3).ch == '.'; };
  std::vector<Piece> out;
  int x = 0;
  for (;;) {
    const int indent = out.empty() || width < 4 * kIndent ? 0 : kIndent;
    const int room = std::max(1, width - indent);
    if (len - x <= room) {
      out.push_back({start, x, std::min(x + room, before + s.cols()), indent});
      return out;
    }
    int end = x + room;
    // Not further back than half a row: a long word is cut instead.
    for (int e = end; e > x + room / 2; --e)
      if (space(e) || after_dots(e)) {
        end = e;
        break;
      }
    if (end < size && (cell(end).attr & kWideTail) && end > x + 1) --end;
    out.push_back({start, x, end, indent});
    x = end;
    while (x < len - 1 && x != keep_x && space(x)) ++x;
  }
}

}  // namespace zutty::term
