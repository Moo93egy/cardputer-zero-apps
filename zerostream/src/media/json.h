#pragma once

#include <nlohmann/json.hpp>
#include <string>

namespace zerostream {

using nlohmann::json;

// Reads that never throw: a missing or wrong field gives an empty value.
inline std::string jstr(const json& j, const char* key) {
  if (!j.is_object()) return {};
  auto it = j.find(key);
  if (it == j.end()) return {};
  if (it->is_string()) return it->get<std::string>();
  if (it->is_number_integer()) return std::to_string(it->get<long long>());
  return {};
}

inline int jint(const json& j, const char* key, int fallback = 0) {
  if (!j.is_object()) return fallback;
  auto it = j.find(key);
  if (it == j.end()) return fallback;
  if (it->is_number()) {
    const double v = it->get<double>();
    return v > -2e9 && v < 2e9 ? static_cast<int>(v) : fallback;
  }
  if (it->is_string()) {
    const std::string s = it->get<std::string>();
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    if (end != s.c_str()) return static_cast<int>(v);
  }
  return fallback;
}

inline bool jbool(const json& j, const char* key) {
  if (!j.is_object()) return false;
  auto it = j.find(key);
  return it != j.end() && it->is_boolean() && it->get<bool>();
}

inline const json& jarr(const json& j, const char* key) {
  static const json kEmpty = json::array();
  if (!j.is_object()) return kEmpty;
  auto it = j.find(key);
  return it != j.end() && it->is_array() ? *it : kEmpty;
}

}  // namespace zerostream
