#include <curl/curl.h>

#include <mutex>

#include "core/http.h"

#ifndef LABDASH_UA_VERSION
#define LABDASH_UA_VERSION "0"
#endif

namespace labdash {
namespace {

size_t write_cb(char* data, size_t size, size_t n, void* user) {
  static_cast<std::string*>(user)->append(data, size * n);
  return size * n;
}

class CurlHttp : public Http {
 public:
  CurlHttp() {
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    curl_ = curl_easy_init();
    if (curl_) curl_easy_setopt(curl_, CURLOPT_COOKIEFILE, "");  // keep cookies in memory
  }
  ~CurlHttp() override {
    if (curl_) curl_easy_cleanup(curl_);
  }

  HttpResponse request(const HttpRequest& req) override {
    HttpResponse r;
    if (!curl_) {
      r.error = "curl init failed";
      return r;
    }
    CURL* c = curl_;
    // Reset the per-request options but keep the cookie engine and connections.
    curl_easy_setopt(c, CURLOPT_URL, req.url.c_str());
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 4L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, req.timeout_ms);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, req.timeout_ms < 4000 ? req.timeout_ms : 4000L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, req.verify_tls ? 1L : 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, req.verify_tls ? 2L : 0L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "LabDash/" LABDASH_UA_VERSION " (CardputerZero)");
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, &write_cb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &r.body);
    curl_easy_setopt(c, CURLOPT_UNIX_SOCKET_PATH, req.unix_socket.empty() ? nullptr : req.unix_socket.c_str());

    if (!req.basic_user.empty() || !req.basic_pass.empty()) {
      curl_easy_setopt(c, CURLOPT_HTTPAUTH, CURLAUTH_BASIC);
      curl_easy_setopt(c, CURLOPT_USERNAME, req.basic_user.c_str());
      curl_easy_setopt(c, CURLOPT_PASSWORD, req.basic_pass.c_str());
    } else {
      curl_easy_setopt(c, CURLOPT_HTTPAUTH, CURLAUTH_NONE);
      curl_easy_setopt(c, CURLOPT_USERNAME, nullptr);
      curl_easy_setopt(c, CURLOPT_PASSWORD, nullptr);
    }

    if (req.method == "GET") {
      curl_easy_setopt(c, CURLOPT_HTTPGET, 1L);
      curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, nullptr);
    } else {
      curl_easy_setopt(c, CURLOPT_POST, 1L);
      curl_easy_setopt(c, CURLOPT_POSTFIELDS, req.body.c_str());
      curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(req.body.size()));
      curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, req.method == "POST" ? nullptr : req.method.c_str());
    }

    curl_slist* headers = nullptr;
    bool has_accept = false;
    for (const auto& [k, v] : req.headers) {
      headers = curl_slist_append(headers, (k + ": " + v).c_str());
      if (k == "Accept") has_accept = true;
    }
    if (!has_accept) headers = curl_slist_append(headers, "Accept: application/json");
    headers = curl_slist_append(headers, "Expect:");
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);

    const CURLcode rc = curl_easy_perform(c);
    curl_slist_free_all(headers);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, nullptr);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, nullptr);

    double total = 0;
    curl_easy_getinfo(c, CURLINFO_TOTAL_TIME, &total);
    r.elapsed_ms = total * 1000.0;
    if (rc != CURLE_OK) {
      r.error = curl_easy_strerror(rc);
      return r;
    }
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r.status);
    return r;
  }

  std::unique_ptr<WebSocket> websocket() override { return make_curl_websocket(); }

 private:
  CURL* curl_ = nullptr;
};

}  // namespace

std::unique_ptr<Http> make_curl_http() { return std::make_unique<CurlHttp>(); }

}  // namespace labdash
