#pragma once

#include <memory>

#include "sim/browser.h"
#include "sim/engine.h"

namespace fieldrack::opcua {

std::unique_ptr<sim::Engine> make_server(const sim::Profile& p);
std::unique_ptr<sim::Engine> make_client(const sim::Profile& p);
std::unique_ptr<sim::Browser> make_browser(const sim::Profile& p);

}  // namespace fieldrack::opcua
