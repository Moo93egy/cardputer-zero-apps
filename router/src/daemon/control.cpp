#include "daemon/control.h"

#include <fcntl.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>

namespace zerorouter {
namespace {
constexpr size_t kMaxRequest = 2 * 1024 * 1024;
int64_t steady_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace

Control::Control(net::Loop& loop, Handler handler, int listen_fd) : loop_(loop), handler_(std::move(handler)), last_used_(steady_ms()) {
  loop_.add(listen_fd, EPOLLIN, [this, listen_fd](uint32_t) {
    const int fd = accept4(listen_fd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) return;
    if (clients_.size() >= 8) {
      close(fd);
      return;
    }
    const uint64_t key = next_++;
    const uint64_t io = loop_.add(fd, EPOLLIN, [this, key](uint32_t e) { on_client(key, e); });
    if (io) clients_[key].io = io;
    last_used_ = steady_ms();
  });
}

void Control::drop(uint64_t key) {
  const auto it = clients_.find(key);
  if (it == clients_.end()) return;
  loop_.remove(it->second.io);
  clients_.erase(it);
}

void Control::on_client(uint64_t key, uint32_t events) {
  auto it = clients_.find(key);
  if (it == clients_.end()) return;
  if (events & EPOLLOUT) flush(key);
  it = clients_.find(key);
  if (it == clients_.end() || !(events & (EPOLLIN | EPOLLHUP | EPOLLERR))) return;
  char buf[16384];
  const ssize_t n = recv(loop_.fd(it->second.io), buf, sizeof(buf), 0);
  if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
  if (n <= 0) return drop(key);
  it->second.in.append(buf, static_cast<size_t>(n));
  if (it->second.in.size() > kMaxRequest) return drop(key);
  last_used_ = steady_ms();
  size_t end;
  while ((it = clients_.find(key)) != clients_.end() && (end = it->second.in.find('\n')) != std::string::npos) {
    const std::string line = it->second.in.substr(0, end);
    it->second.in.erase(0, end + 1);
    const auto j = nlohmann::json::parse(line, nullptr, false);
    if (!j.is_object()) return drop(key);
    handler_(j, [this, key](const nlohmann::json& a) { answer(key, a); });
  }
}

void Control::answer(uint64_t key, const nlohmann::json& j) {
  const auto it = clients_.find(key);
  if (it == clients_.end()) return;
  it->second.out += j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
  flush(key);
}

void Control::flush(uint64_t key) {
  Client& c = clients_[key];
  while (!c.out.empty()) {
    const ssize_t n = send(loop_.fd(c.io), c.out.data(), c.out.size(), MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EAGAIN) break;
      return drop(key);
    }
    c.out.erase(0, static_cast<size_t>(n));
  }
  loop_.change(c.io, EPOLLIN | (c.out.empty() ? 0u : static_cast<uint32_t>(EPOLLOUT)));
}

int control_socket(const std::string& path) {
  const char *pid = std::getenv("LISTEN_PID"), *fds = std::getenv("LISTEN_FDS");
  if (pid && fds && std::atoi(pid) == getpid() && std::atoi(fds) >= 1) {
    fcntl(3, F_SETFD, FD_CLOEXEC);
    fcntl(3, F_SETFL, fcntl(3, F_GETFL) | O_NONBLOCK);
    return 3;
  }
  sockaddr_un a{};
  a.sun_family = AF_UNIX;
  if (path.size() >= sizeof(a.sun_path)) return -1;
  std::strcpy(a.sun_path, path.c_str());
  unlink(path.c_str());
  const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0) return -1;
  const mode_t old = umask(0177);
  const bool ok = bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0 && listen(fd, 8) == 0;
  umask(old);
  if (!ok) {
    close(fd);
    return -1;
  }
  return fd;
}

}  // namespace zerorouter
