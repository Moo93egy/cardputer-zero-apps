#pragma once

#include <cstdint>
#include <string>

#include <nlohmann/json.hpp>

namespace labdash::fmt {

std::string count(double n);             // 950, 1.2k, 41k, 3.4M
std::string percent(double p, int decimals = 1);  // p in 0..100 -> "23.4%"
std::string bytes(double b);             // 1.2 GB
std::string rate(double bytes_per_s);    // 2.3 MB/s
std::string duration(int64_t seconds);   // 45s, 12m, 3h 5m, 2d 4h
std::string ms(double milliseconds);     // 23ms, 1.2s
std::string ago(int64_t seconds);        // now, 12s ago, 5m ago

// "2026-12-25T10:11:12.5+01:00" or "...Z" -> unix seconds, 0 when it is not a time.
int64_t parse_iso(const std::string& s);
// Unix seconds -> "2026-12-25T09:11:12Z".
std::string iso(int64_t t);

// Members of an object that may be missing, null or of another type (then the default).
std::string str(const nlohmann::json& j, const char* key, const std::string& def = "");
double num(const nlohmann::json& j, const char* key, double def = 0);
bool flag(const nlohmann::json& j, const char* key, bool def = false);

// Reads a dotted path such as "data.items.0.name" from a JSON value. Returns null when missing.
nlohmann::json at_path(const nlohmann::json& j, const std::string& path);
// A JSON value as display text (strings without quotes, numbers trimmed).
std::string text(const nlohmann::json& v);

}  // namespace labdash::fmt
