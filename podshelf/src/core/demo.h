#pragma once

#include "core/http.h"

namespace podshelf {

// A fake network for the simulator and for screenshots (PODSHELF_DEMO=1): a podcast directory, three
// feeds and a small Audiobookshelf server. Every request answers at once; nothing leaves the machine.
Http& demo_http();

}  // namespace podshelf
