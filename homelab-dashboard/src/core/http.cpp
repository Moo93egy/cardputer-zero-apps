#include "core/http.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <deque>
#include <sstream>

#include <nlohmann/json.hpp>

#include "core/format.h"

namespace labdash {

HttpResponse Http::get(const std::string& url, std::vector<std::pair<std::string, std::string>> headers) {
  HttpRequest r;
  r.url = url;
  r.headers = std::move(headers);
  return request(r);
}

std::string join_url(const std::string& base, const std::string& path) {
  if (path.empty()) return base;
  if (base.empty()) return path;
  const bool b = base.back() == '/';
  const bool p = path.front() == '/';
  if (b && p) return base + path.substr(1);
  if (!b && !p) return base + "/" + path;
  return base + path;
}

std::string url_encode(const std::string& s) {
  std::string out;
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += static_cast<char>(c);
    } else {
      char buf[4];
      std::snprintf(buf, sizeof(buf), "%%%02X", c);
      out += buf;
    }
  }
  return out;
}

std::string fixture_name_for_path(const std::string& path) {
  std::string p = path.substr(0, path.find('?'));
  // Home Assistant's history has the start time in its path: name the sample by the sensor instead.
  const std::string history = "/api/history/period/", filter = "filter_entity_id=";
  if (p.rfind(history, 0) == 0 && path.find(filter) != std::string::npos) {
    const size_t at = path.find(filter) + filter.size();
    p = "/api/history/" + path.substr(at, path.find('&', at) - at);
  }
  while (!p.empty() && p.front() == '/') p.erase(0, 1);
  while (!p.empty() && p.back() == '/') p.pop_back();
  std::string out;
  for (char c : p) out += (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '.') ? c : '_';
  return out.empty() ? "index" : out;
}

std::string fill_fixture_times(const std::string& body, int64_t now) {
  std::string out;
  size_t pos = 0;
  for (;;) {
    const size_t n = body.find("\"@now", pos), m = body.find("\"@mil", pos), i = body.find("\"@iso", pos);
    const size_t at = std::min({n, m, i});
    const size_t end = at == std::string::npos ? at : body.find('"', at + 1);
    if (end == std::string::npos) return out + body.substr(pos);
    const int64_t t = now + std::strtoll(body.c_str() + at + 5, nullptr, 10);
    out += body.substr(pos, at - pos) + (at == n ? std::to_string(t) : at == m ? std::to_string(t * 1000) : '"' + fmt::iso(t) + '"');
    pos = end + 1;
  }
}

namespace {

class FixtureHttp : public Http {
 public:
  explicit FixtureHttp(std::string root) : root_(std::move(root)) {}

  std::unique_ptr<WebSocket> websocket() override { return make_fixture_websocket(root_); }

  HttpResponse request(const HttpRequest& req) override {
    HttpResponse r;
    // demo://<service>/<path>
    std::string rest = req.url;
    const auto scheme = rest.find("://");
    if (scheme != std::string::npos) rest = rest.substr(scheme + 3);
    const auto slash = rest.find('/');
    const std::string service = rest.substr(0, slash);
    const std::string path = slash == std::string::npos ? "" : rest.substr(slash);
    const std::string name = fixture_name_for_path(path);
    // A POST can have its own answer (api_auth.POST.json), else the GET file is used.
    for (const std::string& file : {root_ + "/" + service + "/" + name + "." + req.method + ".json",
                                    root_ + "/" + service + "/" + name + ".json"}) {
      std::ifstream in(file);
      if (!in) continue;
      std::stringstream ss;
      ss << in.rdbuf();
      r.body = fill_fixture_times(ss.str(), std::time(nullptr));
      r.status = 200;
      r.elapsed_ms = 4 + static_cast<double>(name.size() % 7);
      return r;
    }
    r.status = 404;
    r.body = "{\"error\":\"no fixture " + service + "/" + name + "\"}";
    return r;
  }

 private:
  std::string root_;
};

bool read_file(const std::string& path, std::string& out) {
  std::ifstream in(path);
  if (!in) return false;
  std::stringstream ss;
  ss << in.rdbuf();
  out = fill_fixture_times(ss.str(), std::time(nullptr));
  return true;
}

class FixtureWebSocket : public WebSocket {
 public:
  explicit FixtureWebSocket(std::string root) : root_(std::move(root)) {}

  bool open(const std::string& url, bool, long, std::string& error) override {
    std::string rest = url;
    const auto scheme = rest.find("://");
    if (scheme != std::string::npos) rest = rest.substr(scheme + 3);
    const auto slash = rest.find('/');
    service_ = rest.substr(0, slash);
    const std::string path = slash == std::string::npos ? "/" : rest.substr(slash);
    open_ = true;
    queue_.clear();
    if (path.find("/api/websocket") != std::string::npos) queue_.push_back(R"({"type":"auth_required"})");
    (void)error;
    return true;
  }

  bool send_text(const std::string& text, std::string& error) override {
    if (!open_) {
      error = "Not connected";
      return false;
    }
    using nlohmann::json;
    const json m = json::parse(text, nullptr, false);
    if (m.is_discarded()) return true;
    std::string body;
    if (m.contains("method")) {  // JSON-RPC 2.0
      const std::string method = m.value("method", std::string());
      json reply = {{"jsonrpc", "2.0"}, {"id", m.value("id", json())}};
      if (read_file(root_ + "/" + service_ + "/rpc_" + method + ".json", body)) {
        reply["result"] = json::parse(body, nullptr, false);
      } else {
        reply["error"] = {{"code", -32601}, {"message", "Method does not exist"}};
      }
      queue_.push_back(reply.dump());
    } else if (m.contains("type")) {  // Home Assistant
      const std::string type = m.value("type", std::string());
      if (type == "auth") {
        queue_.push_back(R"({"type":"auth_ok","ha_version":"demo"})");
        return true;
      }
      std::string name = type;
      for (char& c : name) c = c == '/' ? '_' : c;
      json reply = {{"id", m.value("id", 0)}, {"type", "result"}};
      if (read_file(root_ + "/" + service_ + "/ws_" + name + ".json", body)) {
        reply["success"] = true;
        reply["result"] = json::parse(body, nullptr, false);
      } else {
        reply["success"] = false;
        reply["error"] = {{"code", "unknown_command"}, {"message", "Unknown command."}};
      }
      queue_.push_back(reply.dump());
    }
    return true;
  }

  bool recv_text(std::string& out, long, std::string& error) override {
    if (queue_.empty()) {
      error = "Timed out";
      return false;
    }
    out = queue_.front();
    queue_.pop_front();
    return true;
  }

  bool is_open() const override { return open_; }
  void close() override { open_ = false; }

 private:
  std::string root_, service_;
  bool open_ = false;
  std::deque<std::string> queue_;
};

}  // namespace

std::unique_ptr<WebSocket> make_fixture_websocket(const std::string& root) {
  return std::make_unique<FixtureWebSocket>(root);
}

std::unique_ptr<Http> make_fixture_http(const std::string& root) { return std::make_unique<FixtureHttp>(root); }

}  // namespace labdash
