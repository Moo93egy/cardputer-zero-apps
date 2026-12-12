#pragma once

#include <memory>

#include "net/http.h"

namespace smartzeros::ui {

// A pretend Xtream Codes provider inside the app (SMARTZEROS_DEMO=1): channels with logos and a
// guide (some with catch-up), films and shows with posters. Every name is made up. Used for the
// simulator, the tests and the store screenshots. An M3U playlist is at /playlist.m3u.
std::unique_ptr<net::Http> make_demo_server();

}  // namespace smartzeros::ui
