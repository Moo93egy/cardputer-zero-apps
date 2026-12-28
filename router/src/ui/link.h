#pragma once

#include <memory>
#include <nlohmann/json.hpp>
#include <string>

namespace zerorouter::ui {

// The way to the background server. Used on the worker thread only.
class Link {
 public:
  virtual ~Link() = default;
  // Never throws. {"ok": false, "error": ...} when the server can't be reached.
  virtual nlohmann::json call(const nlohmann::json& request) = 0;
};

// The background service at `path`, $ZEROROUTER_SOCKET or /run/zerorouter.sock. `seconds`: how long to wait; 0: for ever.
std::shared_ptr<Link> make_socket_link(const std::string& path = "", int seconds = 20);
std::shared_ptr<Link> make_demo_link();    // a server inside the app on a made-up network

}  // namespace zerorouter::ui
