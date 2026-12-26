#pragma once

#include <memory>

#include "portal/engine.h"

namespace portalpass::demo {

// A pretend work Wi-Fi with a sign-in page, answered inside the app: to look around, for screenshots and for
// tests. User "guest", ID "1234".
class DemoPortal : public net::Fetcher {
 public:
  net::Response fetch(const net::Request& r) override;
  void forget_cookies() override {}
  bool open = false;  // signed in
};

net::NetInfo demo_network();
portal::Engine::Env demo_env(DemoPortal& portal);

}  // namespace portalpass::demo
