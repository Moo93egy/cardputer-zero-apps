#pragma once

#include <memory>
#include <nlohmann/json.hpp>

namespace zonekeeper::ui {

// The way to the name server. Used on the worker thread only.
class Link {
 public:
  virtual ~Link() = default;
  // Never throws. {"ok": false, "error": ...} when the server can't be reached.
  virtual nlohmann::json call(const nlohmann::json& request) = 0;
};

std::shared_ptr<Link> make_socket_link();  // the background service, $ZONEKEEPER_SOCKET or /run/zonekeeper.sock
std::shared_ptr<Link> make_demo_link();    // a server inside the app on a made-up network

}  // namespace zonekeeper::ui
