#pragma once

#include <string>
#include <utility>
#include <vector>

namespace finch::net {

struct HttpRequest {
  std::string method = "GET";
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
  long connect_timeout_ms = 4000;
  long timeout_ms = 12000;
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

}  // namespace finch::net
