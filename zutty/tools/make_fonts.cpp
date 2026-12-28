// Turns the public domain "misc-fixed" X11 bitmap fonts into src/term/fonts_data.cpp.
// Needs xfonts-base. Usage: g++ -std=c++17 tools/make_fonts.cpp -o /tmp/mf $(pkg-config --cflags --libs freetype2) && /tmp/mf > src/term/fonts_data.cpp
#include <ft2build.h>
#include FT_FREETYPE_H

#include <cstdio>
#include <string>
#include <vector>

static bool wanted(unsigned long c) {
  const auto in = [&](unsigned long a, unsigned long b) { return c >= a && c <= b; };
  return in(0x21, 0x7E) || in(0xA1, 0x17F) || c == 0x192 || in(0x370, 0x3FF) || in(0x400, 0x45F) || in(0x2010, 0x2044) ||
         c == 0x20AC || c == 0x2122 || c == 0x2126 || in(0x2190, 0x2195) || in(0x2200, 0x2265) || in(0x23BA, 0x23BD) ||
         in(0x25A0, 0x25CF) || in(0x2600, 0x2666) || c == 0x2713 || c == 0x2717 || c == 0xFFFD;  // 2500-259F are drawn, so that lines join
}

int main() {
  const char* names[] = {"4x6", "5x8", "6x10", "7x13", "10x20"};
  FT_Library lib;
  if (FT_Init_FreeType(&lib)) return 1;
  std::printf("// Made by tools/make_fonts.cpp from the public domain misc-fixed X11 fonts. Don't edit.\n#include \"term/fonts.h\"\n\nnamespace zutty::term {\nnamespace {\n\n");
  std::string table;
  for (const char* n : names) {
    FT_Face f;
    if (FT_New_Face(lib, ("/usr/share/fonts/X11/misc/" + std::string(n) + ".pcf.gz").c_str(), 0, &f)) return std::fprintf(stderr, "no %s\n", n), 1;
    FT_Set_Pixel_Sizes(f, 0, f->available_sizes[0].height);
    FT_Select_Charmap(f, FT_ENCODING_UNICODE);
    int w = 0, h = 0;
    std::sscanf(n, "%dx%d", &w, &h);
    const int ascent = static_cast<int>(f->size->metrics.ascender >> 6);
    std::vector<unsigned> cps, rows;
    FT_UInt gi = 0;
    for (FT_ULong c = FT_Get_First_Char(f, &gi); gi; c = FT_Get_Next_Char(f, c, &gi)) {
      if (!wanted(c) || FT_Load_Glyph(f, gi, FT_LOAD_MONOCHROME) || FT_Render_Glyph(f->glyph, FT_RENDER_MODE_MONO)) continue;
      const auto& b = f->glyph->bitmap;
      std::vector<unsigned> r(static_cast<size_t>(h), 0);
      for (unsigned y = 0; y < b.rows; ++y) {
        const int ty = ascent - f->glyph->bitmap_top + static_cast<int>(y);
        if (ty < 0 || ty >= h) continue;
        for (unsigned x = 0; x < b.width; ++x) {
          const int tx = f->glyph->bitmap_left + static_cast<int>(x);
          if (tx >= 0 && tx < w && (b.buffer[y * static_cast<unsigned>(b.pitch) + x / 8] >> (7 - x % 8) & 1)) r[static_cast<size_t>(ty)] |= 1u << tx;
        }
      }
      cps.push_back(static_cast<unsigned>(c));
      rows.insert(rows.end(), r.begin(), r.end());
    }
    const auto dump = [&](const char* kind, const std::vector<unsigned>& v) {
      std::printf("const uint16_t k%s%s[] = {", kind, n);
      for (size_t i = 0; i < v.size(); ++i) std::printf("%s%u,", i % 32 ? "" : "\n", v[i]);
      std::printf("\n};\n");
    };
    dump("Code", cps);
    dump("Rows", rows);
    table += "    {" + std::to_string(w) + ", " + std::to_string(h) + ", " + std::to_string(ascent) + ", kCode" + n + ", " + std::to_string(cps.size()) + ", kRows" + n + "},\n";
    std::fprintf(stderr, "%s: %zu glyphs, ascent %d\n", n, cps.size(), ascent);
  }
  std::printf("\n}  // namespace\n\nconst BitmapFont kFonts[kFontCount] = {\n%s};\n\n}  // namespace zutty::term\n", table.c_str());
}
