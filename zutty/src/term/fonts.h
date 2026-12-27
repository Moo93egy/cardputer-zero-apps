#pragma once

#include <cstdint>

namespace zutty::term {

// A fixed-width bitmap font. Bit x of a row is pixel x from the left.
struct BitmapFont {
  int w, h, ascent;
  const uint16_t* codes;  // sorted
  int count;
  const uint16_t* rows;   // h per glyph
};

constexpr int kFontCount = 5;
extern const BitmapFont kFonts[kFontCount];  // smallest first

// The glyph's rows, or nullptr.
const uint16_t* glyph(const BitmapFont& f, uint32_t cp);

}  // namespace zutty::term
