#pragma once

#include <memory>

#include "net/http.h"

namespace finch::ui {

// A pretend Jellyfin server inside the app (FINCH_DEMO=1): a few libraries, a large movie library
// (paging), series, albums, Quick Connect. Used for the simulator, the tests and the store demo.
std::unique_ptr<net::Http> make_fake_server();

}  // namespace finch::ui
