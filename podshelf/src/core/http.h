#pragma once

#include <string>
#include <utility>
#include <vector>

namespace podshelf {

struct HttpResponse {
  long status = 0;      // 0 when the request did not reach a server
  std::string body;
  std::string error;    // network error text when status is 0
  bool ok() const { return status >= 200 && status < 300; }
};

using Headers = std::vector<std::pair<std::string, std::string>>;

// Blocking HTTP client. Safe to call from any thread. Follows redirects.
class Http {
 public:
  virtual ~Http() = default;
  virtual HttpResponse get(const std::string& url, const Headers& headers = {}) = 0;
  virtual HttpResponse post_json(const std::string& url, const std::string& json, const Headers& headers = {}) = 0;
};

// libcurl transport.
Http& default_http();

// A short, human sentence for a failed response ("Server said 401", "Could not connect").
std::string describe_failure(const HttpResponse& r);

}  // namespace podshelf
