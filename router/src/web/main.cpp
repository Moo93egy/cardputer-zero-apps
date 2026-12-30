// zerorouter-web: the web page. It has none of the router's rights: it reads requests from the network, checks the
// sign-in, and passes them on to zerorouterd over its socket. The listening socket is descriptor 3.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <set>
#include <vector>

#include "core/log.h"
#include "ui/link.h"
#include "web/auth.h"
#include "web/files.h"
#include "web/http.h"

namespace {
using nlohmann::json;
using namespace zerorouter;
using namespace zerorouter::web;

struct Client {
  int fd;
  std::string in, out, who;
  int64_t began;
};
int64_t seconds() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

class Site {
 public:
  explicit Site(const std::string& socket) : link_(ui::make_socket_link(socket)) {}

  std::string handle(const Request& r, const std::string& who) {
    if (r.method == "GET") {
      const std::string path = r.path.substr(0, r.path.find('?'));
      for (const auto& f : kFiles) if (path == f.path) return answer(200, f.type, std::string(reinterpret_cast<const char*>(f.data), f.size));
      return answer(404, "text/plain", "Not here");
    }
    // A page of somebody else can't send this header, so it can't act in the person's name.
    if (r.method != "POST" || r.path != "/api" || !r.headers.count("x-zerorouter")) return answer(400, "text/plain", "Bad request");
    const json q = json::parse(r.body, nullptr, false);
    if (!q.is_object() || !q.value("do", json()).is_string()) return answer(400, "text/plain", "Bad request");
    const std::string what = q["do"], token = r.cookie("zerorouter");
    const int64_t now = seconds();
    if (what == "login") return login(q, who, now);
    if (!sessions_.valid(token, now)) return answer(401, "application/json", R"({"ok":false,"error":"Sign in first"})");
    if (what == "logout") return sessions_.close(token), answer(200, "application/json", R"({"ok":true})", cookie("", 0));
    static const std::set<std::string> allowed{"status", "config", "set", "machines", "routes", "rules", "switch", "password", "history", "setup", "fix", "scan", "events", "wake", "ping", "remote", "remote_switch"};
    if (!allowed.count(what)) return answer(403, "application/json", R"({"ok":false,"error":"Not from the web page"})");
    json a = link_->call(q);
    if (a.contains("config")) a["config"]["web"].erase("password");
    std::string more;
    if (what == "password" && a.value("ok", false)) sessions_.close_all(), more = cookie(sessions_.open(now), 86400);
    return answer(200, "application/json", a.dump(-1, ' ', false, json::error_handler_t::replace), more);
  }

 private:
  static std::string cookie(const std::string& v, int age) { return "Set-Cookie: zerorouter=" + v + "; HttpOnly; SameSite=Strict; Path=/; Max-Age=" + std::to_string(age) + "\r\n"; }
  std::string login(const json& q, const std::string& who, int64_t now) {
    if (const int s = sessions_.wait(who, now)) return answer(429, "application/json", json{{"ok", false}, {"error", "Too many wrong passwords. Try again in " + std::to_string(s) + " seconds"}}.dump());
    const json c = link_->call({{"do", "config"}});
    if (!c.value("ok", false)) return answer(200, "application/json", R"({"ok":false,"error":"The router does not answer"})");
    const std::string hash = c["config"]["web"].value("password", ""), p = q.value("password", "");
    if (p.size() > 100 || !check_password(p, hash)) {
      sessions_.failed(who, now);
      log::warn("wrong password from %s", who.c_str());
      return answer(401, "application/json", R"({"ok":false,"error":"Wrong password"})");
    }
    sessions_.worked(who);
    return answer(200, "application/json", R"({"ok":true})", cookie(sessions_.open(now), 86400));
  }
  std::shared_ptr<ui::Link> link_;
  Sessions sessions_;
};
}  // namespace

int main(int argc, char** argv) {
  std::signal(SIGPIPE, SIG_IGN);
  Site site(argc > 1 ? argv[1] : "");
  std::vector<Client> clients;
  while (true) {
    std::vector<pollfd> p{{3, static_cast<short>(clients.size() < 32 ? POLLIN : 0), 0}};
    for (const auto& c : clients) p.push_back({c.fd, static_cast<short>(c.out.empty() ? POLLIN : POLLOUT), 0});
    if (poll(p.data(), p.size(), clients.empty() ? -1 : 5000) < 0 && errno != EINTR) return 1;
    const int64_t now = seconds();
    for (size_t i = clients.size(); i-- > 0;) {
      Client& c = clients[i];
      bool gone = now - c.began > 30;
      if (p[i + 1].revents && c.out.empty()) {
        char b[16384];
        const ssize_t n = recv(c.fd, b, sizeof(b), MSG_DONTWAIT);
        if (n > 0) {
          c.in.append(b, static_cast<size_t>(n));
          Request r;
          try {
            const Parsed s = parse(c.in, r);
            if (s == Parsed::Bad) c.out = answer(400, "text/plain", "Bad request");
            if (s == Parsed::Done) c.out = site.handle(r, c.who);
          } catch (const std::exception& e) {
            log::error("web: %s", e.what());
            c.out = answer(400, "text/plain", "Bad request");
          }
        } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) gone = true;
      }
      if (!gone && !c.out.empty()) {
        const ssize_t n = send(c.fd, c.out.data(), c.out.size(), MSG_DONTWAIT | MSG_NOSIGNAL);
        if (n > 0) c.out.erase(0, static_cast<size_t>(n));
        if (c.out.empty() || (n < 0 && errno != EAGAIN && errno != EINTR)) gone = true;
      }
      if (gone) shutdown(c.fd, SHUT_RDWR), close(c.fd), clients.erase(clients.begin() + static_cast<long>(i));
    }
    if (p[0].revents) {
      sockaddr_in a{};
      socklen_t len = sizeof(a);
      const int fd = accept4(3, reinterpret_cast<sockaddr*>(&a), &len, SOCK_CLOEXEC | SOCK_NONBLOCK);
      char who[INET_ADDRSTRLEN] = "";
      inet_ntop(AF_INET, &a.sin_addr, who, sizeof(who));
      if (fd >= 0) clients.push_back({fd, "", "", who, now});
    }
  }
}
