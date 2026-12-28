// The socket the app talks to: one JSON request per line, one JSON answer per line.
#pragma once

#include <map>
#include <string>

#include <cstdint>
#include <functional>
#include <nlohmann/json.hpp>

#include "net/loop.h"

namespace zerorouter {

class Control {
 public:
  using Reply = std::function<void(const nlohmann::json&)>;
  using Handler = std::function<void(const nlohmann::json& request, const Reply&)>;
  // Takes the listening socket over.
  Control(net::Loop& loop, Handler handler, int listen_fd);
  int64_t last_used() const { return last_used_; }  // steady ms
  bool connected() const { return !clients_.empty(); }

 private:
  struct Client {
    uint64_t io = 0;
    std::string in, out;
  };
  void on_client(uint64_t key, uint32_t events);
  void answer(uint64_t key, const nlohmann::json& j);
  void flush(uint64_t key);
  void drop(uint64_t key);

  net::Loop& loop_;
  Handler handler_;
  std::map<uint64_t, Client> clients_;
  uint64_t next_ = 1;
  int64_t last_used_;
};

// systemd's socket when it started us, else a new one at `path` (0600). -1: failed.
int control_socket(const std::string& path);

}  // namespace zerorouter
