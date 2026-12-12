#pragma once

#include <cstdint>
#include <functional>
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

  // Called while a download runs with the bytes in the file so far and the expected total (0 when
  // unknown). Return false to stop the download.
  using Progress = std::function<bool(uint64_t done, uint64_t total)>;
  // Downloads `url` into the file `path`. When the file already holds part of it, asks the server for
  // the rest (HTTP Range) and appends; a server that sends the whole file again starts it over. The
  // response body stays empty. The default reads the whole file with get(), for fake networks.
  virtual HttpResponse download(const std::string& url, const std::string& path, const Progress& progress);
};

// libcurl transport.
Http& default_http();

// A short, human sentence for a failed response ("Server said 401", "Could not connect").
std::string describe_failure(const HttpResponse& r);

}  // namespace podshelf
