#pragma once

#include <memory>

#include "ext/host.h"
#include "net/http.h"

namespace zerostream::ui {

class App;

// A pretend internet inside the app (ZEROSTREAM_DEMO=1), for the simulator, the tests and the store
// screenshots: an Internet Archive with made-up films, a repository, and extensions that need no Java.
std::unique_ptr<net::Http> make_demo_server();
std::shared_ptr<ext::Host> make_demo_host();
// A library with something in it and an installed extension.
void start_demo(App& app);

}  // namespace zerostream::ui
