#pragma once

#include <string>

#include "video/app.h"

namespace APP_NAMESPACE::player {

// The ALSA name under which the HDMI monitor's sound card opens for stereo sound, e.g. "default:CARD=vc4hdmi".
// Empty when there is no such card or it does not open (a monitor without speakers). Tries the names for real, because the
// card itself takes only one odd format, and which name converts to it depends on the system's ALSA files.
std::string find_alsa_monitor(const std::string& cards_file = "/proc/asound/cards");

}  // namespace APP_NAMESPACE::player
