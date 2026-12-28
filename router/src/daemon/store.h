#pragma once

#include <nlohmann/json.hpp>
#include <string>

namespace zerorouter::store {

// `dir`/`name`.json; null when it is missing. A damaged one is kept as `name`.damaged.json.
nlohmann::json load(const std::string& dir, const std::string& name);
// Atomic: after a power cut either the old or the new file is there.
bool save(const std::string& dir, const std::string& name, const nlohmann::json& j);

}  // namespace zerorouter::store
