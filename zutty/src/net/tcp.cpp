// Telnet and raw TCP connections.
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <system_error>

#include "net/link.h"

namespace zutty::net {
namespace {

int dial(const std::string& host, int port, const std::atomic<bool>& quit, std::string& error) {
  addrinfo hints{}, *list = nullptr;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_ADDRCONFIG;
  std::string h = host;
  if (h.size() > 2 && h.front() == '[' && h.back() == ']') h = h.substr(1, h.size() - 2);
  if (const int e = getaddrinfo(h.c_str(), std::to_string(port).c_str(), &hints, &list); e != 0) {
    error = e == EAI_NONAME || e == EAI_AGAIN ? "\"" + host + "\" was not found on the network" : gai_strerror(e);
    return -1;
  }
  int fd = -1, err = ETIMEDOUT;
  for (addrinfo* a = list; a && !quit; a = a->ai_next) {
    fd = socket(a->ai_family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
      err = errno;
      continue;
    }
    int r = connect(fd, a->ai_addr, a->ai_addrlen);
    if (r != 0 && errno == EINPROGRESS) {
      pollfd p{fd, POLLOUT, 0};
      for (int i = 0; i < 100 && !quit && (r = poll(&p, 1, 150)) == 0; ++i) {}
      socklen_t n = sizeof err;
      if (r <= 0) err = ETIMEDOUT;
      else getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &n);
      r = err ? -1 : 0;
    } else if (r != 0) {
      err = errno;
    }
    if (r == 0) break;
    close(fd);
    fd = -1;
  }
  freeaddrinfo(list);
  if (fd < 0) {
    const std::string where = host + " port " + std::to_string(port);
    error = err == ECONNREFUSED ? where + " refused the connection" : err == ETIMEDOUT ? "No answer from " + where
            : err == EHOSTUNREACH || err == ENETUNREACH ? "There is no way to " + host + " from this network" : where + ": " + std::generic_category().message(err);
    return -1;
  }
  int one = 1;
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
  return fd;
}

void keep_alive(int fd, int seconds) {
  if (seconds <= 0) return;
  int one = 1, tries = 4;
  setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &seconds, sizeof seconds);
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &seconds, sizeof seconds);
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &tries, sizeof tries);
}

class TcpLink : public Link {
 public:
  TcpLink(const Profile& p, int cols, int rows) : p_(p), telnet_(p.term, cols, rows) {
    cols_ = cols;
    rows_ = rows;
    start();
  }
  ~TcpLink() override { stop(); }
  bool remote_echo() const override { return p_.kind == Kind::Telnet && telnet_.echo(); }

 protected:
  int open_fd(std::string& error) override {
    const int fd = dial(p_.host, p_.port, quit_, error);
    if (fd >= 0) keep_alive(fd, p_.keepalive);
    return fd;
  }
  std::string decode(const std::string& in) override {
    if (p_.kind == Kind::Raw) return in;
    std::string reply;
    std::string text = telnet_.decode(in, reply);
    raw_send(reply);
    return text;
  }
  std::string encode(const std::string& in) override { return p_.kind == Kind::Raw ? in : telnet_.encode(in); }
  void on_resize(int c, int r) override {
    if (p_.kind == Kind::Telnet) raw_send(telnet_.resize(c, r));
  }
  void on_break() override {
    if (p_.kind == Kind::Telnet) raw_send("\xFF\xF3");
  }
  void on_idle() override {
    if (p_.kind == Kind::Telnet && p_.keepalive && ++idle_ >= p_.keepalive) idle_ = 0, raw_send("\xFF\xF1");
  }

 private:
  Profile p_;
  Telnet telnet_;
  int idle_ = 0;
};

}  // namespace

std::unique_ptr<Link> open_link(const Profile& p, const std::string& user, int cols, int rows) {
  switch (p.kind) {
    case Kind::Ssh: return run_program(ssh_command(p, user), p.term, cols, rows);
    case Kind::Serial: return std::make_unique<SerialLink>(p);
    default: return std::make_unique<TcpLink>(p, cols, rows);
  }
}

}  // namespace zutty::net
