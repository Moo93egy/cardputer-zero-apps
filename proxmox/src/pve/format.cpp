#include "pve/format.h"

#include <cmath>
#include <cstdio>

namespace proxzero::fmt {

std::string bytes(double b) {
  if (!(b >= 0) || std::isinf(b)) return "-";
  static const char* units[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB"};
  int u = 0;
  while (b >= 1024 && u < 5) {
    b /= 1024;
    ++u;
  }
  char buf[32];
  if (u == 0) std::snprintf(buf, sizeof(buf), "%.0f B", b);
  else std::snprintf(buf, sizeof(buf), b < 10 ? "%.2f %s" : (b < 100 ? "%.1f %s" : "%.0f %s"), b, units[u]);
  return buf;
}

std::string rate(double r) {
  if (!(r >= 0) || std::isinf(r)) return "-";
  static const char* units[] = {"B/s", "kB/s", "MB/s", "GB/s"};
  int u = 0;
  while (r >= 1000 && u < 3) {
    r /= 1000;
    ++u;
  }
  char buf[32];
  std::snprintf(buf, sizeof(buf), r < 10 && u > 0 ? "%.1f %s" : "%.0f %s", r, units[u]);
  return buf;
}

std::string percent(double ratio, int decimals) {
  if (!std::isfinite(ratio)) return "-";
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%.*f%%", decimals, ratio * 100.0);
  return buf;
}

std::string duration(long long s) {
  if (s <= 0) return "-";
  const long long d = s / 86400, h = (s % 86400) / 3600, m = (s % 3600) / 60, sec = s % 60;
  char buf[32];
  if (d > 0) std::snprintf(buf, sizeof(buf), "%lldd %lldh", d, h);
  else if (h > 0) std::snprintf(buf, sizeof(buf), "%lldh %02lldm", h, m);
  else if (m > 0) std::snprintf(buf, sizeof(buf), "%lldm %llds", m, sec);
  else std::snprintf(buf, sizeof(buf), "%llds", sec);
  return buf;
}

std::string when(time_t t, bool clock_24h) {
  if (t <= 0) return "-";
  const time_t now = std::time(nullptr);
  std::tm tm{}, tn{};
  localtime_r(&t, &tm);
  localtime_r(&now, &tn);
  char buf[32];
  const char* clock = clock_24h ? "%H:%M" : "%I:%M%p";
  if (tm.tm_year == tn.tm_year && tm.tm_yday == tn.tm_yday) {
    std::strftime(buf, sizeof(buf), clock, &tm);
  } else if (now - t < 6 * 86400 && now >= t) {
    std::strftime(buf, sizeof(buf), clock_24h ? "%a %H:%M" : "%a %I:%M%p", &tm);
  } else {
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", &tm);
  }
  return buf;
}

std::string date_time(time_t t) {
  if (t <= 0) return "-";
  std::tm tm{};
  localtime_r(&t, &tm);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
  return buf;
}

std::string ago(time_t t, time_t now) {
  if (t <= 0) return "-";
  const long long d = static_cast<long long>(now - t);
  if (d < 60) return "just now";
  if (d < 3600) return std::to_string(d / 60) + " min ago";
  if (d < 86400) return std::to_string(d / 3600) + " h ago";
  return std::to_string(d / 86400) + " d ago";
}

std::string ellipsize(const std::string& s, size_t n) {
  size_t chars = 0, i = 0;
  while (i < s.size()) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    const size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
    if (chars == n) return s.substr(0, i) + "\xE2\x80\xA6";
    i += len;
    ++chars;
  }
  return s;
}

}  // namespace proxzero::fmt
