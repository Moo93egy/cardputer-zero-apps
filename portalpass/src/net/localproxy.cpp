#include "net/localproxy.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "net/url.h"

namespace portalpass::net {
namespace {

constexpr int kMaxClients = 48;

bool send_all(int fd, const char* p, size_t n) {
  while (n > 0) {
    const ssize_t w = ::send(fd, p, n, MSG_NOSIGNAL);
    if (w <= 0) {
      if (w < 0 && errno == EINTR) continue;
      return false;
    }
    p += w;
    n -= static_cast<size_t>(w);
  }
  return true;
}
bool send_all(int fd, const std::string& s) { return send_all(fd, s.data(), s.size()); }

void set_timeouts(int fd) {
  const timeval t{20, 0};
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof(t));
}

bool same(const std::string& line, const char* name) { return strncasecmp(line.c_str(), name, std::strlen(name)) == 0; }

}  // namespace

bool LocalProxy::start() {
  listener_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (listener_ < 0) return false;
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  socklen_t len = sizeof(a);
  if (::bind(listener_, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0 || ::listen(listener_, 32) != 0 ||
      ::getsockname(listener_, reinterpret_cast<sockaddr*>(&a), &len) != 0) {
    ::close(listener_);
    listener_ = -1;
    return false;
  }
  port_ = ntohs(a.sin_port);
  stopping_ = false;
  thread_ = std::thread([this] { loop(); });
  return true;
}

void LocalProxy::stop() {
  stopping_ = true;
  if (thread_.joinable()) thread_.join();
  if (listener_ >= 0) ::close(listener_);
  listener_ = -1;
  // Connections look at stopping_ twice a second; a name lookup or connect ends by its own timeout.
  while (active_ > 0) ::usleep(20000);
}

void LocalProxy::loop() {
  while (!stopping_) {
    pollfd p{listener_, POLLIN, 0};
    if (::poll(&p, 1, 300) <= 0) continue;
    const int c = ::accept4(listener_, nullptr, nullptr, SOCK_CLOEXEC);
    if (c < 0) continue;
    if (active_ >= kMaxClients) {
      ::close(c);
      continue;
    }
    ++active_;
    try {
      std::thread([this, c] {
        try {
          serve(c);
        } catch (...) {
        }
        ::close(c);
        --active_;
      }).detach();
    } catch (...) {
      ::close(c);
      --active_;
    }
  }
}

int LocalProxy::dial(const std::string& host, int port, std::string& error) {
  const Dns::Answer a = dns_.lookup(host);
  if (a.ip.empty()) {
    error = "name not found: " + a.error;
    return -1;
  }
  // Other programs on this device are none of a web page's business.
  if (a.ip.rfind("127.", 0) == 0 || a.ip.rfind("0.", 0) == 0) {
    error = "points to this device";
    return -1;
  }
  const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0) {
    error = "out of sockets";
    return -1;
  }
  bind_to_interface(fd, dns_.interface());
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_port = htons(static_cast<uint16_t>(port));
  inet_pton(AF_INET, a.ip.c_str(), &to.sin_addr);
  int rc = ::connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof(to));
  if (rc != 0 && errno == EINPROGRESS) {
    for (int waited = 0; waited < 8000 && !stopping_; waited += 250) {
      pollfd p{fd, POLLOUT, 0};
      if (::poll(&p, 1, 250) > 0) {
        int e = 0;
        socklen_t l = sizeof(e);
        ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &l);
        rc = e == 0 ? 0 : -1;
        errno = e;
        break;
      }
      errno = ETIMEDOUT;
    }
  }
  if (rc != 0) {
    error = errno == ECONNREFUSED ? "refuses the connection" : errno == ETIMEDOUT ? "does not answer" : std::strerror(errno);
    ::close(fd);
    return -1;
  }
  ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) & ~O_NONBLOCK);
  const int one = 1;
  ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
  set_timeouts(fd);
  return fd;
}

void LocalProxy::serve(int c) {
  set_timeouts(c);
  std::string head;
  size_t end = std::string::npos;
  char buf[16384];
  for (int waited = 0; end == std::string::npos;) {
    pollfd p{c, POLLIN, 0};
    const int r = ::poll(&p, 1, 500);
    if (stopping_ || (r == 0 && (waited += 500) > 30000)) return;
    if (r <= 0) continue;
    const ssize_t n = ::recv(c, buf, sizeof(buf), 0);
    if (n <= 0 || head.size() > 128 * 1024) return;
    head.append(buf, static_cast<size_t>(n));
    end = head.find("\r\n\r\n");
  }
  const std::string first = head.substr(0, head.find("\r\n"));
  const size_t s1 = first.find(' '), s2 = first.rfind(' ');
  if (s1 == std::string::npos || s2 <= s1) return;
  const std::string method = first.substr(0, s1), target = first.substr(s1 + 1, s2 - s1 - 1);
  const bool tunnel = method == "CONNECT";
  const Url u = parse_url(tunnel ? "https://" + target : target);
  if (!u.ok) {
    send_all(c, "HTTP/1.1 400 Bad Request\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
    return;
  }
  std::string error;
  const int s = dial(u.host, u.port, error);
  if (on_connect) on_connect(u.host + ":" + std::to_string(u.port), error);
  if (s < 0) {
    const std::string body = tunnel ? "" : "<html><body><h3>" + u.host + "</h3><p>" + error + "</p></body></html>";
    send_all(c, "HTTP/1.1 502 Bad Gateway\r\nConnection: close\r\nContent-Type: text/html\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body);
    return;
  }
  bool ok;
  if (tunnel) {
    ok = send_all(c, "HTTP/1.1 200 OK\r\n\r\n") && send_all(s, head.substr(end + 4));
  } else {
    // One request per connection keeps this simple and correct.
    std::string out = method + " " + u.path + " HTTP/1.1\r\n";
    size_t pos = first.size() + 2;
    while (pos < end + 2) {
      const size_t e = head.find("\r\n", pos);
      const std::string line = head.substr(pos, e - pos);
      pos = e + 2;
      if (same(line, "Proxy-") || same(line, "Connection:") || same(line, "Keep-Alive:")) continue;
      out += line + "\r\n";
    }
    out += "Connection: close\r\n\r\n";
    ok = send_all(s, out + head.substr(end + 4));
  }
  bool c_open = true, s_open = true;
  int idle = 0;
  while (ok && s_open && !stopping_) {
    pollfd p[2] = {{c_open ? c : -1, POLLIN, 0}, {s, POLLIN, 0}};
    const int r = ::poll(p, 2, 500);
    if (r == 0) {
      if ((idle += 500) > 120000) break;
      continue;
    }
    if (r < 0) continue;
    idle = 0;
    if (p[0].revents) {
      const ssize_t n = ::recv(c, buf, sizeof(buf), 0);
      if (n <= 0) {
        c_open = false;
        ::shutdown(s, SHUT_WR);
        if (n < 0) break;
      } else if (!send_all(s, buf, static_cast<size_t>(n))) {
        break;
      }
    }
    if (p[1].revents) {
      const ssize_t n = ::recv(s, buf, sizeof(buf), 0);
      if (n <= 0) s_open = false;
      else if (!send_all(c, buf, static_cast<size_t>(n))) break;
    }
  }
  ::close(s);
}

}  // namespace portalpass::net
