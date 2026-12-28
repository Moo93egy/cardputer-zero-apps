#include "net/loop.h"

#include <sys/epoll.h>
#include <unistd.h>

namespace zerorouter::net {

Loop::Loop() : epoll_(epoll_create1(EPOLL_CLOEXEC)) {}
Loop::~Loop() {
  for (auto& [id, i] : items_) close(i.fd);
  if (epoll_ >= 0) close(epoll_);
}

uint64_t Loop::add(int fd, uint32_t events, Fn fn) {
  epoll_event e{};
  e.events = events;
  e.data.u64 = next_;
  if (fd < 0 || epoll_ctl(epoll_, EPOLL_CTL_ADD, fd, &e) != 0) {
    if (fd >= 0) close(fd);
    return 0;
  }
  items_[next_] = {fd, std::make_shared<Fn>(std::move(fn))};
  return next_++;
}

void Loop::change(uint64_t id, uint32_t events) {
  const auto it = items_.find(id);
  if (it == items_.end()) return;
  epoll_event e{};
  e.events = events;
  e.data.u64 = id;
  epoll_ctl(epoll_, EPOLL_CTL_MOD, it->second.fd, &e);
}

void Loop::remove(uint64_t id) {
  const auto it = items_.find(id);
  if (it == items_.end()) return;
  epoll_ctl(epoll_, EPOLL_CTL_DEL, it->second.fd, nullptr);
  close(it->second.fd);
  items_.erase(it);
}

int Loop::fd(uint64_t id) const {
  const auto it = items_.find(id);
  return it == items_.end() ? -1 : it->second.fd;
}

void Loop::run_once(int timeout_ms) {
  epoll_event ev[32];
  const int n = epoll_wait(epoll_, ev, 32, timeout_ms);
  for (int i = 0; i < n; ++i) {
    const auto it = items_.find(ev[i].data.u64);  // an earlier callback may have removed it
    if (it == items_.end()) continue;
    const auto fn = it->second.fn;
    (*fn)(ev[i].events);
  }
}

}  // namespace zerorouter::net
