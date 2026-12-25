#pragma once

#include <memory>

#include "video/player.h"

namespace smartzeros::player {

// For the demo and the tests: shows a made-up picture while the time runs.
std::unique_ptr<Player> make_fake_player();

}  // namespace smartzeros::player
