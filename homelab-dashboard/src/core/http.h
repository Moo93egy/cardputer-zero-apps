#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/websocket.h"

namespace labdash {

struct HttpRequest {
  std::string method = "GET";
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
  std::string unix_socket;  // talk HTTP over this Unix socket (Docker)
  std::string basic_user;   // HTTP basic auth when not empty
  std::string basic_pass;
  bool verify_tls = true;
  long timeout_ms = 8000;
};

struct HttpResponse {
  long status = 0;          // 0 when the request did not reach the server
  std::string body;
  std::string error;        // transport error, empty on success
  double elapsed_ms = 0;
  bool ok() const { return error.empty() && status >= 200 && status < 300; }
};

// One client per widget. Keeps cookies between requests (qBittorrent sessions).
class Http {
 public:
  virtual ~Http() = default;
  virtual HttpResponse request(const HttpRequest& req) = 0;

  HttpResponse get(const std::string& url, std::vector<std::pair<std::string, std::string>> headers = {});

  // A new websocket for services that only speak that (TrueNAS). nullptr when not supported.
  virtual std::unique_ptr<WebSocket> websocket() { return nullptr; }
};

// libcurl transport.
std::unique_ptr<Http> make_curl_http();

// Serves files instead of the network: "demo://pihole/api/stats/summary?x=1" (or any URL whose
// path starts with /<host>/... when base is set) reads <root>/pihole/api_stats_summary.json.
// Used by the demo mode and the unit tests.
// Its websockets answer from files too: a JSON-RPC call of "app.query" on demo://truenas/api/current
// reads <root>/truenas/rpc_app.query.json (the result), a Home Assistant message of type "x/y" on
// demo://ha/api/websocket reads <root>/ha/ws_x_y.json.
std::unique_ptr<Http> make_fixture_http(const std::string& root);
std::unique_ptr<WebSocket> make_fixture_websocket(const std::string& root);

// Sample data can hold times relative to now: "@now-60" (with its quotes) becomes unix seconds,
// "@mil-60" milliseconds and "@iso-60" an ISO time in quotes. Exposed for the tests.
std::string fill_fixture_times(const std::string& body, int64_t now);

// "/api/stats/summary?x" -> "api_stats_summary". Exposed for the tests and the mock server.
std::string fixture_name_for_path(const std::string& path);

// Joins a base URL and a path without doubling the slash.
std::string join_url(const std::string& base, const std::string& path);

// Percent-encodes a value for a query string or a form body.
std::string url_encode(const std::string& s);

}  // namespace labdash
