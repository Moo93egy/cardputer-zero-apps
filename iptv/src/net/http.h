#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace smartzeros::net {

struct HttpRequest {
  std::string method = "GET";
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
  long connect_timeout_ms = 4000;
  long timeout_ms = 12000;
  size_t max_body = 8 * 1024 * 1024;  // bigger answers are refused (a wrong URL never fills the RAM)
  // When set, the body is handed over in pieces as it arrives instead of being kept (big guides).
  // Return false to stop the download.
  std::function<bool(const char*, size_t)> on_chunk;
  long low_speed_s = 0;  // > 0: give up when under 100 bytes/s for this long (long downloads)
  std::string user_agent;  // empty: "SmartZeros/<version>"
};

struct HttpResponse {
  long status = 0;          // 0: no answer (see error)
  std::string body;
  std::string error;        // set when status is 0
  std::string effective_url;
};

// The transport. Implementations must be safe to call from several threads at once.
class Http {
 public:
  virtual ~Http() = default;
  virtual HttpResponse send(const HttpRequest& request) = 0;
};

// libcurl. One easy handle per thread (thread_local), CURLOPT_NOSIGNAL (no SIGALRM in a threaded
// program), bounded body size, connect and total timeouts.
class CurlHttp : public Http {
 public:
  HttpResponse send(const HttpRequest& request) override;
};

// Call once in main before any thread starts, and the matching cleanup at exit.
void global_init();
void global_cleanup();

}  // namespace smartzeros::net
