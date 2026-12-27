#pragma once

#include <string>

#include "dns/zones.h"

namespace zonekeeper::store {

// `dir`/config.json. A missing file gives defaults; a damaged one is kept as config.damaged.json.
dns::Config load(const std::string& dir, bool* damaged);
// Atomic: after a power cut either the old or the new file is there.
bool save(const std::string& dir, const dns::Config& c);

}  // namespace zonekeeper::store
