// Arabic typing for the Cardputer Zero keyboard. Shared by Finch, PodShelf and IPTV SmartZeros:
// each app keeps an identical copy in src/core/arabic_keys.h (apps stay self-contained), and
// shared/arabic/arabic_keys.h is the master. Header only, no LVGL, so the unit tests run anywhere.
//
// The keyboard still sends US-layout characters. When Arabic is on, a text field turns each one
// into the letter at the same place on the standard Arabic (101) PC keyboard. The Cardputer Zero
// has no [ ] ; ' , . / ` keys without sym, so the letters that live there also come on shift:
//
//   Shift+P ج   Shift+O د   Shift+L ك   Shift+K ط   Shift+M و   Shift+N ز   Shift+B ظ   Shift+V ذ
//   Shift+H أ   Shift+Y إ   Shift+J آ   Shift+G لأ  Shift+T لإ   ? gives ؟
//   Vowel marks: Shift+E fatha, Shift+R damma, Shift+A kasra, Shift+D sukun, Shift+U shadda,
//   Shift+Q/W/S tanwin (fath, damm, kasr).
//
// Shift+Space (or Ctrl+Space / Alt+Space) switches between English and Arabic.
#pragma once

#include <cstddef>
#include <string>

namespace cz::arabic {

// The typing language, shared by every text field of the app.
inline bool& active_flag() {
  static bool on = false;
  return on;
}
inline bool active() { return active_flag(); }
inline void set_active(bool on) { active_flag() = on; }
inline void toggle() { active_flag() = !active_flag(); }

// The UTF-8 text that `c` types in Arabic mode. Characters with no Arabic meaning (digits, space,
// most symbols) come back unchanged.
inline std::string letter_for(char c) {
  switch (c) {
    // Unshifted letters, as on the Arabic 101 keyboard.
    case 'q': return "\xD8\xB6";          // ض
    case 'w': return "\xD8\xB5";          // ص
    case 'e': return "\xD8\xAB";          // ث
    case 'r': return "\xD9\x82";          // ق
    case 't': return "\xD9\x81";          // ف
    case 'y': return "\xD8\xBA";          // غ
    case 'u': return "\xD8\xB9";          // ع
    case 'i': return "\xD9\x87";          // ه
    case 'o': return "\xD8\xAE";          // خ
    case 'p': return "\xD8\xAD";          // ح
    case '[': return "\xD8\xAC";          // ج
    case ']': return "\xD8\xAF";          // د
    case 'a': return "\xD8\xB4";          // ش
    case 's': return "\xD8\xB3";          // س
    case 'd': return "\xD9\x8A";          // ي
    case 'f': return "\xD8\xA8";          // ب
    case 'g': return "\xD9\x84";          // ل
    case 'h': return "\xD8\xA7";          // ا
    case 'j': return "\xD8\xAA";          // ت
    case 'k': return "\xD9\x86";          // ن
    case 'l': return "\xD9\x85";          // م
    case ';': return "\xD9\x83";          // ك
    case '\'': return "\xD8\xB7";         // ط
    case 'z': return "\xD8\xA6";          // ئ
    case 'x': return "\xD8\xA1";          // ء
    case 'c': return "\xD8\xA4";          // ؤ
    case 'v': return "\xD8\xB1";          // ر
    case 'b': return "\xD9\x84\xD8\xA7";  // لا
    case 'n': return "\xD9\x89";          // ى
    case 'm': return "\xD8\xA9";          // ة
    case ',': return "\xD9\x88";          // و
    case '.': return "\xD8\xB2";          // ز
    case '/': return "\xD8\xB8";          // ظ
    case '`': return "\xD8\xB0";          // ذ
    case '?': return "\xD8\x9F";          // ؟
    // Shift: the letters that need sym on this keyboard, alef forms and the vowel marks.
    case 'P': return "\xD8\xAC";          // ج
    case 'O': return "\xD8\xAF";          // د
    case 'L': return "\xD9\x83";          // ك
    case 'K': return "\xD8\xB7";          // ط
    case 'M': return "\xD9\x88";          // و
    case 'N': return "\xD8\xB2";          // ز
    case 'B': return "\xD8\xB8";          // ظ
    case 'V': return "\xD8\xB0";          // ذ
    case 'H': return "\xD8\xA3";          // أ
    case 'Y': return "\xD8\xA5";          // إ
    case 'J': return "\xD8\xA2";          // آ
    case 'G': return "\xD9\x84\xD8\xA3";  // لأ
    case 'T': return "\xD9\x84\xD8\xA5";  // لإ
    case 'Q': return "\xD9\x8B";          // tanwin fath
    case 'W': return "\xD9\x8C";          // tanwin damm
    case 'E': return "\xD9\x8E";          // fatha
    case 'R': return "\xD9\x8F";          // damma
    case 'A': return "\xD9\x90";          // kasra
    case 'S': return "\xD9\x8D";          // tanwin kasr
    case 'D': return "\xD9\x92";          // sukun
    case 'U': return "\xD9\x91";          // shadda
    case 'I': return "\xC3\xB7";          // ÷
    case 'F': return "\xD8\xA8";          // ب (no Arabic shift form: same letter)
    case 'Z': return "\xD8\xA6";          // ئ
    case 'X': return "\xD8\xA1";          // ء
    case 'C': return "\xD8\xA4";          // ؤ
    default: return std::string(1, c);
  }
}

// The text a typed character adds to a field, for the current language.
inline std::string typed(char c) { return active() ? letter_for(c) : std::string(1, c); }

// Removes the last UTF-8 character (not just the last byte).
inline void pop_back_char(std::string& s) {
  if (s.empty()) return;
  size_t i = s.size() - 1;
  while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
  s.erase(i);
}

// Number of UTF-8 characters.
inline size_t char_count(const std::string& s) {
  size_t n = 0;
  for (unsigned char c : s) n += (c & 0xC0) != 0x80;
  return n;
}

// The last `n` UTF-8 characters of `s`, never a broken character.
inline std::string tail_chars(const std::string& s, size_t n) {
  size_t i = s.size(), seen = 0;
  while (i > 0 && seen < n) {
    --i;
    if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) ++seen;
  }
  return s.substr(i);
}

// The first `n` bytes of `s`, cut back to a whole UTF-8 character.
inline std::string head_bytes(const std::string& s, size_t n) {
  if (s.size() <= n) return s;
  while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
  return s.substr(0, n);
}

// The first character of `s` (UTF-8 aware), or "" when empty.
inline std::string first_char(const std::string& s) {
  if (s.empty()) return {};
  size_t n = 1;
  while (n < s.size() && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) ++n;
  return s.substr(0, n);
}

// True when `s` holds an Arabic letter.
inline bool has_arabic(const std::string& s) {
  for (size_t i = 0; i + 1 < s.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c == 0xD8 || c == 0xD9 || c == 0xDA || c == 0xDB) return true;  // U+0600..U+06FF
  }
  return false;
}

}  // namespace cz::arabic
