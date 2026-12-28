#include "ui/link.h"

#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>

namespace zerorouter::ui {
namespace {

nlohmann::json failed(const std::string& e) { return {{"ok", false}, {"unreachable", true}, {"error", e}}; }

class SocketLink : public Link {
 public:
  SocketLink(std::string path, int seconds) : path_(std::move(path)), seconds_(seconds) {}
  nlohmann::json call(const nlohmann::json& request) override {
    const char* e = std::getenv("ZEROROUTER_SOCKET");
    const std::string path = !path_.empty() ? path_ : e && *e ? e : "/run/zerorouter.sock";
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (path.size() >= sizeof(a.sun_path)) return failed("The socket's path is too long");
    std::strcpy(a.sun_path, path.c_str());
    struct Fd {
      int v;
      ~Fd() { if (v >= 0) close(v); }
    } s{socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)};
    if (s.v < 0) return failed(std::strerror(errno));
    const timeval t{seconds_, 0};
    setsockopt(s.v, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof(t));
    setsockopt(s.v, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof(t));
    if (connect(s.v, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
      return failed(errno == EACCES ? "Only the device's own user may manage the server" : "The service zerorouter is not running");
    }
    const std::string q = request.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
    for (size_t at = 0; at < q.size();) {
      const ssize_t n = send(s.v, q.data() + at, q.size() - at, MSG_NOSIGNAL);
      if (n <= 0) return failed("The service does not listen");
      at += static_cast<size_t>(n);
    }
    std::string in;
    char buf[16384];
    while (in.empty() || in.back() != '\n') {
      const ssize_t n = recv(s.v, buf, sizeof(buf), 0);
      if (n <= 0) return failed("The service does not answer");
      in.append(buf, static_cast<size_t>(n));
    }
    auto j = nlohmann::json::parse(in, nullptr, false);
    return j.is_object() ? j : failed("The service gave an unreadable answer");
  }

 private:
  std::string path_;
  int seconds_;
};

}  // namespace

std::shared_ptr<Link> make_socket_link(const std::string& path, int seconds) { return std::make_shared<SocketLink>(path, seconds); }

}  // namespace zerorouter::ui
