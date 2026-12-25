// The master playlist of a channel. FFmpeg opens every variant in it and reads the start of each before it plays one,
// which took the Zero more than 25 seconds with five of them. So only the one that will play is given to it.
#pragma once

#include <string>

#include "video/app.h"

namespace APP_NAMESPACE::player {

// `text` is a playlist, `url` its address. Returns a playlist with one variant and its sound, all addresses complete: the
// best H.264 one up to 720p and 30 pictures a second within `most` bits a second, else the smallest. Empty when it is no
// master playlist, or one that is better left alone.
std::string one_variant(const std::string& text, const std::string& url, long most);
std::string complete_address(const std::string& address, const std::string& of_playlist);

}  // namespace APP_NAMESPACE::player
