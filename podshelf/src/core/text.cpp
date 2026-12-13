#include "core/text.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace podshelf {

std::string format_clock(double seconds) {
  if (!(seconds >= 0)) return "--:--";
  const long total = static_cast<long>(seconds);
  const long h = total / 3600, m = (total / 60) % 60, s = total % 60;
  char buf[32];
  if (h > 0) {
    std::snprintf(buf, sizeof buf, "%ld:%02ld:%02ld", h, m, s);
  } else {
    std::snprintf(buf, sizeof buf, "%ld:%02ld", m, s);
  }
  return buf;
}

std::string format_length(double seconds) {
  if (!(seconds > 0)) return "";
  const long total = static_cast<long>(seconds + 0.5);
  const long h = total / 3600, m = (total / 60) % 60;
  char buf[32];
  if (h > 0) {
    std::snprintf(buf, sizeof buf, "%ldh %ldm", h, m);
  } else if (m > 0) {
    std::snprintf(buf, sizeof buf, "%ldm", m);
  } else {
    std::snprintf(buf, sizeof buf, "%lds", total);
  }
  return buf;
}

std::string format_date(std::time_t t) {
  if (t <= 0) return "";
  std::tm tm{};
  gmtime_r(&t, &tm);
  static const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                  "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  char buf[32];
  std::snprintf(buf, sizeof buf, "%d %s %d", tm.tm_mday, kMonths[tm.tm_mon], tm.tm_year + 1900);
  return buf;
}

double parse_duration(const std::string& raw) {
  const std::string s = trim(raw);
  if (s.empty()) return 0;
  double total = 0;
  double part = 0;
  bool any = false;
  bool frac = false;
  double scale = 0.1;
  for (char c : s) {
    if (std::isdigit(static_cast<unsigned char>(c))) {
      any = true;
      if (frac) {
        part += (c - '0') * scale;
        scale /= 10;
      } else {
        part = part * 10 + (c - '0');
      }
    } else if (c == ':') {
      total = total * 60 + part;
      part = 0;
      frac = false;
    } else if (c == '.') {
      frac = true;
      scale = 0.1;
    } else {
      return 0;
    }
  }
  if (!any) return 0;
  return total * 60 + part;
}

namespace {

int month_index(const char* m) {
  static const char* kMonths[] = {"jan", "feb", "mar", "apr", "may", "jun",
                                  "jul", "aug", "sep", "oct", "nov", "dec"};
  for (int i = 0; i < 12; ++i) {
    if (strncasecmp(m, kMonths[i], 3) == 0) return i;
  }
  return -1;
}

}  // namespace

std::time_t parse_rfc822(const std::string& raw) {
  std::string s = trim(raw);
  // Drop the weekday ("Tue, ").
  if (auto comma = s.find(','); comma != std::string::npos && comma < 10) s = trim(s.substr(comma + 1));
  int day = 0, year = 0, hh = 0, mm = 0, ss = 0;
  char mon[16] = {}, zone[16] = {};
  int n = std::sscanf(s.c_str(), "%d %15s %d %d:%d:%d %15s", &day, mon, &year, &hh, &mm, &ss, zone);
  if (n < 6) {
    ss = 0;
    n = std::sscanf(s.c_str(), "%d %15s %d %d:%d %15s", &day, mon, &year, &hh, &mm, zone);
    if (n < 5) {
      if (std::sscanf(s.c_str(), "%d %15s %d", &day, mon, &year) != 3) return 0;
      hh = mm = 0;
    }
  }
  const int month = month_index(mon);
  if (month < 0 || day < 1 || day > 31) return 0;
  if (year < 100) year += 2000;
  std::tm tm{};
  tm.tm_year = year - 1900;
  tm.tm_mon = month;
  tm.tm_mday = day;
  tm.tm_hour = hh;
  tm.tm_min = mm;
  tm.tm_sec = ss;
  std::time_t t = timegm(&tm);
  if ((zone[0] == '+' || zone[0] == '-') && std::strlen(zone) >= 5) {
    const int z = std::atoi(zone + 1);
    const int offset = (z / 100) * 3600 + (z % 100) * 60;
    t += zone[0] == '+' ? -offset : offset;
  } else if (zone[0]) {
    static const struct { const char* name; int hours; } kZones[] = {
        {"EST", -5}, {"EDT", -4}, {"CST", -6}, {"CDT", -5}, {"MST", -7}, {"MDT", -6}, {"PST", -8}, {"PDT", -7}};
    for (const auto& z : kZones) {
      if (strcasecmp(zone, z.name) == 0) t -= z.hours * 3600;
    }
  }
  return t;
}

std::time_t parse_iso8601(const std::string& raw) {
  const std::string s = trim(raw);
  if (s.empty()) return 0;
  if (std::all_of(s.begin(), s.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
    const long long v = std::atoll(s.c_str());
    return static_cast<std::time_t>(v > 100000000000LL ? v / 1000 : v);
  }
  std::tm tm{};
  int y = 0, mo = 0, d = 0, h = 0, mi = 0, sec = 0;
  if (std::sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec) < 3) return 0;
  tm.tm_year = y - 1900;
  tm.tm_mon = mo - 1;
  tm.tm_mday = d;
  tm.tm_hour = h;
  tm.tm_min = mi;
  tm.tm_sec = sec;
  return timegm(&tm);
}

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

std::string to_lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool starts_with(const std::string& s, const std::string& prefix) {
  return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

namespace {

void append_utf8(std::string& out, unsigned long cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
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
}

}  // namespace

std::string strip_html(const std::string& html) {
  std::string text;
  text.reserve(html.size());
  bool in_tag = false;
  for (size_t i = 0; i < html.size(); ++i) {
    const char c = html[i];
    if (in_tag) {
      if (c == '>') {
        in_tag = false;
        text += ' ';
      }
      continue;
    }
    if (c == '<') {
      in_tag = true;
      continue;
    }
    if (c == '&') {
      const size_t semi = html.find(';', i);
      if (semi != std::string::npos && semi - i <= 8) {
        const std::string ent = html.substr(i + 1, semi - i - 1);
        bool done = true;
        if (ent == "amp") text += '&';
        else if (ent == "lt") text += '<';
        else if (ent == "gt") text += '>';
        else if (ent == "quot") text += '"';
        else if (ent == "apos" || ent == "#39") text += '\'';
        else if (ent == "nbsp") text += ' ';
        else if (!ent.empty() && ent[0] == '#') {
          const unsigned long cp = (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X'))
                                       ? std::strtoul(ent.c_str() + 2, nullptr, 16)
                                       : std::strtoul(ent.c_str() + 1, nullptr, 10);
          if (cp > 0 && cp < 0x110000) append_utf8(text, cp);
        } else {
          done = false;
        }
        if (done) {
          i = semi;
          continue;
        }
      }
    }
    text += c;
  }
  // Fold whitespace.
  std::string out;
  out.reserve(text.size());
  bool space = false;
  for (char c : text) {
    if (std::isspace(static_cast<unsigned char>(c))) {
      space = true;
    } else {
      if (space && !out.empty() && std::strchr(".,;:!?)", c) == nullptr) out += ' ';
      space = false;
      out += c;
    }
  }
  return out;
}

std::string url_encode(const std::string& s) {
  static const char* kHex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += static_cast<char>(c);
    } else {
      out += '%';
      out += kHex[c >> 4];
      out += kHex[c & 15];
    }
  }
  return out;
}

std::string join_url(const std::string& base, const std::string& path) {
  if (starts_with(path, "http://") || starts_with(path, "https://")) return path;
  std::string b = base;
  while (!b.empty() && b.back() == '/') b.pop_back();
  if (path.empty()) return b;
  return path[0] == '/' ? b + path : b + "/" + path;
}

std::string normalize_server(const std::string& typed) {
  std::string s = trim(typed);
  if (s.empty()) return s;
  if (!starts_with(to_lower(s), "http://") && !starts_with(to_lower(s), "https://")) s = "http://" + s;
  while (!s.empty() && s.back() == '/') s.pop_back();
  return s;
}

}  // namespace podshelf
