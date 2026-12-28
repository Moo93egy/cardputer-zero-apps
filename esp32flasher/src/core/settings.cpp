#include "core/settings.h"

#include <nlohmann/json.hpp>

#include "core/files.h"
#include "core/log.h"

namespace esp32flasher {

void Settings::load(const std::string& path) {
  path_ = path;
  std::string text;
  if (!read_file(path, text, 1 << 16)) return;
  const auto j = nlohmann::json::parse(text, nullptr, false);
  if (!j.is_object()) return;
  const auto number = [&](const char* k, uint32_t& v) {
    if (j.contains(k) && j[k].is_number_unsigned() && j[k].get<uint64_t>() >= 300 && j[k].get<uint64_t>() <= 4000000) v = j[k].get<uint32_t>();
  };
  number("speed", speed);
  number("monitor_baud", monitor_baud);
  if (j.contains("monitor_after") && j["monitor_after"].is_boolean()) monitor_after = j["monitor_after"].get<bool>();
  if (j.contains("last_dir") && j["last_dir"].is_string()) last_dir = j["last_dir"].get<std::string>();
}

void Settings::save() const {
  const nlohmann::json j = {{"speed", speed}, {"monitor_baud", monitor_baud}, {"monitor_after", monitor_after}, {"last_dir", last_dir}};
  if (const std::string e = write_file(path_, j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)); !e.empty()) log::warn("settings: %s", e.c_str());
}

}  // namespace esp32flasher
