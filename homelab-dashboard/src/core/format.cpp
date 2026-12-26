#include "core/format.h"

#include <cmath>
#include <ctime>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace labdash::fmt {
namespace {

std::string printf_str(const char* f, double v) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), f, v);
  return buf;
}

// 1 decimal below 10, none above: 1.2k, 12k.
std::string scaled(double v, const char* unit) {
  return printf_str(v < 9.95 ? "%.1f" : "%.0f", v) + unit;
}

}  // namespace

std::string count(double n) {
  if (std::isnan(n)) return "-";
  const double a = std::fabs(n);
  const char* sign = n < 0 ? "-" : "";
  if (a < 1000) return sign + printf_str("%.0f", a);
  if (a < 1e6) return sign + scaled(a / 1e3, "k");
  if (a < 1e9) return sign + scaled(a / 1e6, "M");
  return sign + scaled(a / 1e9, "G");
}

std::string percent(double p, int decimals) {
  if (std::isnan(p)) return "-";
  char f[8];
  std::snprintf(f, sizeof(f), "%%.%df%%%%", decimals);
  char buf[32];
  std::snprintf(buf, sizeof(buf), f, p);
  return buf;
}

std::string bytes(double b) {
  if (std::isnan(b) || b < 0) return "-";
  const char* units[] = {"B", "kB", "MB", "GB", "TB", "PB"};
  int u = 0;
  while (b >= 1000 && u < 5) {
    b /= 1000;
    ++u;
  }
  if (u == 0) return printf_str("%.0f", b) + " B";
  return printf_str(b < 9.95 ? "%.1f" : "%.0f", b) + " " + units[u];
}

std::string rate(double bps) { return bytes(bps) + "/s"; }

std::string duration(int64_t s) {
  if (s < 0) return "-";
  char buf[32];
  if (s < 60) {
    std::snprintf(buf, sizeof(buf), "%llds", static_cast<long long>(s));
  } else if (s < 3600) {
    std::snprintf(buf, sizeof(buf), "%lldm", static_cast<long long>(s / 60));
  } else if (s < 86400) {
    const long long h = s / 3600, m = (s % 3600) / 60;
    if (m) std::snprintf(buf, sizeof(buf), "%lldh %lldm", h, m);
    else std::snprintf(buf, sizeof(buf), "%lldh", h);
  } else {
    const long long d = s / 86400, h = (s % 86400) / 3600;
    if (h) std::snprintf(buf, sizeof(buf), "%lldd %lldh", d, h);
    else std::snprintf(buf, sizeof(buf), "%lldd", d);
  }
  return buf;
}

std::string ms(double v) {
  if (std::isnan(v) || v < 0) return "-";
  if (v < 1000) return printf_str("%.0f", v) + "ms";
  return printf_str("%.1f", v / 1000) + "s";
}

std::string ago(int64_t s) {
  if (s < 3) return "now";
  return duration(s) + " ago";
}

int64_t parse_iso(const std::string& s) {
  int y, mo, d, h, mi, sec, n = 0;
  if (std::sscanf(s.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d%n", &y, &mo, &d, &h, &mi, &sec, &n) != 6) return 0;
  std::tm t{};
  t.tm_year = y - 1900, t.tm_mon = mo - 1, t.tm_mday = d, t.tm_hour = h, t.tm_min = mi, t.tm_sec = sec;
  int64_t out = timegm(&t);
  size_t i = static_cast<size_t>(n);
  while (i < s.size() && (s[i] == '.' || std::isdigit(static_cast<unsigned char>(s[i])))) ++i;
  int oh = 0, om = 0;
  if (i < s.size() && (s[i] == '+' || s[i] == '-') &&
      (std::sscanf(s.c_str() + i + 1, "%2d:%2d", &oh, &om) == 2 || std::sscanf(s.c_str() + i + 1, "%2d%2d", &oh, &om) == 2)) {
    out -= (s[i] == '+' ? 1 : -1) * (oh * 3600 + om * 60);
  }
  return out;
}

std::string iso(int64_t v) {
  const std::time_t t = v;
  std::tm tm{};
  gmtime_r(&t, &tm);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
  return buf;
}

std::string str(const nlohmann::json& j, const char* key, const std::string& def) {
  if (!j.is_object()) return def;
  const auto it = j.find(key);
  return it != j.end() && it->is_string() ? it->get<std::string>() : def;
}

double num(const nlohmann::json& j, const char* key, double def) {
  if (!j.is_object()) return def;
  const auto it = j.find(key);
  return it != j.end() && it->is_number() ? it->get<double>() : def;
}

bool flag(const nlohmann::json& j, const char* key, bool def) {
  if (!j.is_object()) return def;
  const auto it = j.find(key);
  return it != j.end() && it->is_boolean() ? it->get<bool>() : def;
}

nlohmann::json at_path(const nlohmann::json& j, const std::string& path) {
  const nlohmann::json* cur = &j;
  size_t start = 0;
  while (start <= path.size()) {
    size_t dot = path.find('.', start);
    if (dot == std::string::npos) dot = path.size();
    const std::string key = path.substr(start, dot - start);
    if (!key.empty()) {
      if (cur->is_object()) {
        auto it = cur->find(key);
        if (it == cur->end()) return nullptr;
        cur = &*it;
      } else if (cur->is_array()) {
        char* end = nullptr;
        const long idx = std::strtol(key.c_str(), &end, 10);
        if (*end != '\0' || idx < 0 || static_cast<size_t>(idx) >= cur->size()) return nullptr;
        cur = &(*cur)[static_cast<size_t>(idx)];
      } else {
        return nullptr;
      }
    }
    start = dot + 1;
  }
  return *cur;
}

std::string text(const nlohmann::json& v) {
  if (v.is_null()) return "-";
  if (v.is_string()) return v.get<std::string>();
  if (v.is_boolean()) return v.get<bool>() ? "yes" : "no";
  if (v.is_number_integer()) return std::to_string(v.get<long long>());
  if (v.is_number()) {
    const double d = v.get<double>();
    char buf[32];
    std::snprintf(buf, sizeof(buf), std::fabs(d) < 100 ? "%.2f" : std::fabs(d) < 10000 ? "%.1f" : "%.0f", d);
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
      while (s.back() == '0') s.pop_back();
      if (s.back() == '.') s.pop_back();
    }
    return s;
  }
  return v.dump();
}

}  // namespace labdash::fmt
