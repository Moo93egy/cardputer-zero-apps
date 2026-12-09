// Generic checks: "http" (any URL, optional JSON value) and "tcp" (a port answers).
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstring>

#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

// "http": GET a URL. Options: expect_status (default: any 2xx/3xx), warn_ms (slow = warn),
// json_path + label (show a value from a JSON answer), headers {..}, contains "text".
class HttpCheck : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    HttpRequest r = req(cfg_.str("method", "GET"), "");
    r.url = cfg_.str("url");
    r.headers.push_back({"Accept", "*/*"});
    if (cfg_.opts.contains("headers") && cfg_.opts["headers"].is_object()) {
      for (const auto& [k, v] : cfg_.opts["headers"].items()) r.headers.push_back({k, fmt::text(v)});
    }
    r.basic_user = cfg_.str("username");
    r.basic_pass = cfg_.str("password");
    HttpResponse resp = http.request(r);
    if (!resp.error.empty()) return error_state(resp.error);

    WidgetState s;
    const int expect = cfg_.num("expect_status", 0);
    const bool status_ok = expect ? resp.status == expect : (resp.status >= 200 && resp.status < 400);
    const std::string contains = cfg_.str("contains");
    const bool text_ok = contains.empty() || resp.body.find(contains) != std::string::npos;
    const int warn_ms = cfg_.num("warn_ms", 0);

    s.metric = resp.elapsed_ms;
    s.health = !status_ok || !text_ok ? Health::Down : (warn_ms && resp.elapsed_ms > warn_ms) ? Health::Warn : Health::Ok;
    s.value = std::to_string(resp.status) + " · " + fmt::ms(resp.elapsed_ms);
    s.caption = !status_ok ? "unexpected status" : !text_ok ? "text not found" : host_of(r.url);
    s.lines = {{s.health, "Status", std::to_string(resp.status)},
               {Health::Unknown, "Response time", fmt::ms(resp.elapsed_ms)},
               {Health::Unknown, "URL", r.url}};

    const std::string path = cfg_.str("json_path");
    if (!path.empty()) {
      const json j = json::parse(resp.body, nullptr, false);
      const json v = j.is_discarded() ? json(nullptr) : fmt::at_path(j, path);
      const std::string label = cfg_.str("label", path);
      const std::string unit = cfg_.str("unit");
      s.value = fmt::text(v) + (unit.empty() ? "" : " " + unit);
      s.caption = label + " · " + fmt::ms(resp.elapsed_ms);
      if (v.is_number()) s.metric = v.get<double>();
      s.lines.insert(s.lines.begin(), {v.is_null() ? Health::Warn : Health::Ok, label, s.value});
      if (v.is_null() && s.health == Health::Ok) s.health = Health::Warn;
    }
    return s;
  }

 private:
  static std::string host_of(const std::string& url) {
    std::string h = url;
    const auto p = h.find("://");
    if (p != std::string::npos) h = h.substr(p + 3);
    return h.substr(0, h.find('/'));
  }
};

// Connects to host:port with a timeout. Returns milliseconds, or -1 and sets err.
double tcp_connect(const std::string& host, int port, int timeout_ms, std::string& err) {
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  const auto start = std::chrono::steady_clock::now();
  const int g = getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res);
  if (g != 0) {
    err = gai_strerror(g);
    return -1;
  }
  double result = -1;
  err = "no address";
  for (addrinfo* a = res; a; a = a->ai_next) {
    const int fd = socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC, a->ai_protocol);
    if (fd < 0) continue;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    int rc = connect(fd, a->ai_addr, a->ai_addrlen);
    if (rc != 0 && errno == EINPROGRESS) {
      pollfd p{fd, POLLOUT, 0};
      rc = poll(&p, 1, timeout_ms);
      if (rc == 1) {
        int so = 0;
        socklen_t len = sizeof(so);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &so, &len);
        rc = so == 0 ? 0 : -1;
        if (so) err = std::strerror(so);
      } else {
        rc = -1;
        err = "timeout";
      }
    } else if (rc != 0) {
      err = std::strerror(errno);
    }
    close(fd);
    if (rc == 0) {
      result = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
      err.clear();
      break;
    }
  }
  freeaddrinfo(res);
  return result;
}

class TcpCheck : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http&) override {
    const std::string host = cfg_.str("host");
    const int port = cfg_.num("port", 0);
    std::string err;
    const double t = tcp_connect(host, port, cfg_.num("timeout_ms", 3000), err);
    const std::string where = host + ":" + std::to_string(port);
    if (t < 0) {
      WidgetState s = error_state(err);
      s.caption = where + " · " + err;
      s.lines = {{Health::Down, where, err}};
      return s;
    }
    WidgetState s;
    s.health = Health::Ok;
    s.value = "open · " + fmt::ms(t);
    s.caption = where;
    s.metric = t;
    s.lines = {{Health::Ok, where, "open in " + fmt::ms(t)}};
    return s;
  }
};

}  // namespace

std::unique_ptr<Widget> make_http_check(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty()) {
    error = "http needs \"url\"";
    return nullptr;
  }
  return std::make_unique<HttpCheck>(cfg);
}

std::unique_ptr<Widget> make_tcp_check(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("host").empty() || cfg.num("port", 0) <= 0) {
    error = "tcp needs \"host\" and \"port\"";
    return nullptr;
  }
  return std::make_unique<TcpCheck>(cfg);
}

}  // namespace labdash::widgets
