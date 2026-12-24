#pragma once

#include "media/json.h"
#include "media/models.h"

namespace zerostream::media {

// How the library and the cache keep a title.
json to_json(const Entry& e);
bool from_json(const json& j, Entry& e);

}  // namespace zerostream::media
