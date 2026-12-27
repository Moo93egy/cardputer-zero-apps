// A small single-threaded event loop (epoll).
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>

namespace zonekeeper::dns {

class Loop {
 public:
  using Fn = std::function<void(uint32_t events)>;
  Loop();
  ~Loop();
  Loop(const Loop&) = delete;
  Loop& operator=(const Loop&) = delete;
  // Takes the descriptor over. Returns an id; 0 when it could not be added (the descriptor is closed).
  uint64_t add(int fd, uint32_t events, Fn fn);
  void change(uint64_t id, uint32_t events);
  void remove(uint64_t id);  // closes the descriptor; safe inside a callback
  int fd(uint64_t id) const;
  void run_once(int timeout_ms);

 private:
  struct Item {
    int fd;
    std::shared_ptr<Fn> fn;
  };
  int epoll_;
  uint64_t next_ = 1;
  std::map<uint64_t, Item> items_;
};

}  // namespace zonekeeper::dns
