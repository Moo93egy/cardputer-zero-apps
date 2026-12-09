#include "core/http.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>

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
  while (!p.empty() && p.front() == '/') p.erase(0, 1);
  while (!p.empty() && p.back() == '/') p.pop_back();
  std::string out;
  for (char c : p) out += (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '.') ? c : '_';
  return out.empty() ? "index" : out;
}

namespace {

class FixtureHttp : public Http {
 public:
  explicit FixtureHttp(std::string root) : root_(std::move(root)) {}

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
      r.body = ss.str();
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

}  // namespace

std::unique_ptr<Http> make_fixture_http(const std::string& root) { return std::make_unique<FixtureHttp>(root); }

}  // namespace labdash
