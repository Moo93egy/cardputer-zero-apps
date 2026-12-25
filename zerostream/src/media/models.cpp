#include "media/models.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace zerostream::media {
namespace {

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

}  // namespace

const char* kind_name(Kind k) {
  switch (k) {
    case Kind::Live: return "live";
    case Kind::Movie: return "movie";
    case Kind::Series: return "series";
    case Kind::Episode: return "episode";
  }
  return "live";
}

bool kind_from_name(const std::string& s, Kind& out) {
  if (s == "live") out = Kind::Live;
  else if (s == "movie") out = Kind::Movie;
  else if (s == "series") out = Kind::Series;
  else if (s == "episode") out = Kind::Episode;
  else return false;
  return true;
}

std::string xml_unescape(const std::string& s) {
  if (s.find('&') == std::string::npos) return s;
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '&') {
      out += s[i];
      continue;
    }
    const size_t semi = s.find(';', i);
    if (semi == std::string::npos || semi - i > 10) {
      out += s[i];
      continue;
    }
    const std::string ent = s.substr(i + 1, semi - i - 1);
    if (ent == "amp") out += '&';
    else if (ent == "lt") out += '<';
    else if (ent == "gt") out += '>';
    else if (ent == "quot") out += '"';
    else if (ent == "apos") out += '\'';
    else if (!ent.empty() && ent[0] == '#') {
      long cp = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X') ? std::strtol(ent.c_str() + 2, nullptr, 16)
                                                                   : std::strtol(ent.c_str() + 1, nullptr, 10);
      if (cp <= 0 || cp > 0x10FFFF) cp = '?';
      if (cp < 0x80) out += static_cast<char>(cp);
      else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
      } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
      } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
      }
    } else {
      out += s.substr(i, semi - i + 1);
    }
    i = semi;
  }
  return out;
}

std::string html_strip(const std::string& s) {
  std::string out;
  bool tag = false;
  for (char c : s) {
    if (c == '<') tag = true;
    else if (c == '>') tag = false;
    else if (!tag) out += c;
  }
  return trim(xml_unescape(out));
}

std::string clock_text(time_t t, bool h24) {
  std::tm tm{};
  localtime_r(&t, &tm);
  char buf[16];
  if (h24) std::snprintf(buf, sizeof(buf), "%02d:%02d", tm.tm_hour, tm.tm_min);
  else std::snprintf(buf, sizeof(buf), "%d:%02d %s", tm.tm_hour % 12 == 0 ? 12 : tm.tm_hour % 12, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
  return buf;
}

std::string day_text(time_t t, time_t now) {
  std::tm a{}, b{};
  localtime_r(&t, &a);
  localtime_r(&now, &b);
  std::tm a0 = a, b0 = b;
  a0.tm_hour = a0.tm_min = a0.tm_sec = 0;
  b0.tm_hour = b0.tm_min = b0.tm_sec = 0;
  a0.tm_isdst = b0.tm_isdst = -1;
  const long days = std::lround(std::difftime(std::mktime(&b0), std::mktime(&a0)) / 86400.0);
  if (days == 0) return "Today";
  if (days == 1) return "Yesterday";
  if (days == -1) return "Tomorrow";
  static const char* wd[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static const char* mo[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%s %d %s", wd[a.tm_wday], a.tm_mday, mo[a.tm_mon]);
  return buf;
}

std::string duration_text(int seconds) {
  if (seconds <= 0) return {};
  const int mins = (seconds + 30) / 60;
  if (mins < 60) return std::to_string(mins) + "m";
  return std::to_string(mins / 60) + "h " + std::to_string(mins % 60) + "m";
}

std::string format_time(double seconds) {
  if (!(seconds >= 0) || !std::isfinite(seconds)) seconds = 0;
  const long t = static_cast<long>(seconds);
  char buf[32];
  if (t >= 3600) std::snprintf(buf, sizeof(buf), "%ld:%02ld:%02ld", t / 3600, (t / 60) % 60, t % 60);
  else std::snprintf(buf, sizeof(buf), "%ld:%02ld", t / 60, t % 60);
  return buf;
}

std::string info_line(const Entry& e) {
  std::vector<std::string> parts;
  if (e.year > 0) parts.push_back(std::to_string(e.year));
  if (e.rating > 0) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "\xE2\x98\x85 %.1f", e.rating);
    parts.push_back(buf);
  }
  if (e.duration_s > 0) parts.push_back(duration_text(e.duration_s));
  if (!e.genre.empty()) {
    std::string g = e.genre;
    const size_t c = g.find_first_of(",/");
    if (c != std::string::npos) g = trim(g.substr(0, c));
    parts.push_back(g);
  }
  std::string out;
  for (const auto& p : parts) {
    if (!out.empty()) out += " \xC2\xB7 ";
    out += p;
  }
  return out;
}

std::string episode_label(const Entry& e) {
  std::string se;
  if (e.season >= 0) se += "S" + std::to_string(e.season);
  if (e.episode >= 0) se += (se.empty() ? "E" : " E") + std::to_string(e.episode);
  if (se.empty()) return e.name;
  return e.name.empty() ? se : se + " \xC2\xB7 " + e.name;
}

std::string fnv_hex(const std::string& s) {
  uint64_t h = 1469598103934665603ull;
  for (char c : s) h = (h ^ static_cast<uint8_t>(c)) * 1099511628211ull;
  char buf[20];
  std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
  return buf;
}

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::string fold(const std::string& text) {
  // U+00C0..U+00FF without their accents; a dot stands for "keep".
  static const char kLatin[] = "aaaaaaaceeeeiiiidnooooo.ouuuuypsaaaaaaaceeeeiiiidnooooo.ouuuuypy";
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    const auto c = static_cast<unsigned char>(text[i]);
    const auto d = i + 1 < text.size() ? static_cast<unsigned char>(text[i + 1]) : 0;
    if (c < 0xC2 || c > 0xDF || (d & 0xC0) != 0x80) {  // not a pair of bytes
      out += static_cast<char>(std::tolower(c));
      continue;
    }
    ++i;
    const unsigned u = (c & 0x1Fu) << 6 | (d & 0x3Fu);
    if (u >= 0xC0 && u <= 0xFF && kLatin[u - 0xC0] != '.') {
      out += kLatin[u - 0xC0];
    } else if (u == 0x622 || u == 0x623 || u == 0x625 || u == 0x671) {
      out += "\xD8\xA7";  // ا
    } else if (u == 0x629) {
      out += "\xD9\x87";  // ه
    } else if (u == 0x649) {
      out += "\xD9\x8A";  // ي
    } else if (u == 0x640 || (u >= 0x64B && u <= 0x652) || u == 0x670) {
      // stretching and vowel marks
    } else {
      out += static_cast<char>(c);
      out += static_cast<char>(d);
    }
  }
  return out;
}

void sort_links(std::vector<Link>& links, int max_height) {
  auto rank = [max_height](const Link& l) {
    if (l.height <= 0) return 100000;
    if (l.height <= max_height) return max_height - l.height;
    return 200000 + l.height;
  };
  // The hardware only decodes H.264, which these files hardly ever have.
  auto old = [](const Link& l) {
    const std::string path = lower(l.url.substr(0, l.url.find_first_of("?#")));
    for (const std::string end : {".avi", ".ogv", ".webm", ".mpg", ".mpeg", ".wmv", ".flv"})
      if (path.size() > end.size() && path.compare(path.size() - end.size(), end.size(), end) == 0) return true;
    return false;
  };
  std::stable_sort(links.begin(), links.end(), [&](const Link& a, const Link& b) { return std::pair(rank(a), old(a)) < std::pair(rank(b), old(b)); });
}

const std::vector<Language>& languages() {
  static const std::vector<Language> list = {{"ar", "Arabic"}, {"de", "German"}, {"en", "English"}, {"es", "Spanish"}, {"fr", "French"},
                                             {"hi", "Hindi"}, {"it", "Italian"}, {"ja", "Japanese"}, {"ko", "Korean"}, {"nl", "Dutch"},
                                             {"pl", "Polish"}, {"pt", "Portuguese"}, {"ru", "Russian"}, {"tr", "Turkish"}, {"zh", "Chinese"}};
  return list;
}

std::string language_name(const std::string& name) {
  for (const auto& l : languages()) if (name == l.code) return l.name;
  return name;
}

bool same_language(const std::string& name, const std::string& code) {
  const std::string n = lower(name);
  if (code.empty() || n.empty()) return false;
  // "en", "en-US", "en_1"
  if (n.compare(0, code.size(), code) == 0 && (n.size() == code.size() || !std::isalpha(static_cast<unsigned char>(n[code.size()])))) return true;
  for (const auto& l : languages()) if (code == l.code) return n.find(lower(l.name)) != std::string::npos;
  return false;
}

}  // namespace zerostream::media
