#include <curl/curl.h>

#include <mutex>

#include "core/http.h"

namespace podshelf {

namespace {

size_t on_body(char* data, size_t size, size_t count, void* user) {
  auto* body = static_cast<std::string*>(user);
  const size_t n = size * count;
  if (body->size() + n > 32u * 1024u * 1024u) return 0;  // 32 MB cap: feeds can be big, not this big
  body->append(data, n);
  return n;
}

class CurlHttp : public Http {
 public:
  CurlHttp() {
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
  }

  HttpResponse get(const std::string& url, const Headers& headers) override {
    return perform(url, nullptr, headers);
  }

  HttpResponse post_json(const std::string& url, const std::string& json, const Headers& headers) override {
    return perform(url, &json, headers);
  }

 private:
  HttpResponse perform(const std::string& url, const std::string* json, const Headers& headers) {
    HttpResponse r;
    CURL* curl = curl_easy_init();
    if (!curl) {
      r.error = "curl init failed";
      return r;
    }
    curl_slist* list = nullptr;
    for (const auto& [k, v] : headers) list = curl_slist_append(list, (k + ": " + v).c_str());
    if (json) list = curl_slist_append(list, "Content-Type: application/json");
    char errbuf[CURL_ERROR_SIZE] = {};
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 45L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "PodShelf/" PODSHELF_VERSION_STRING " (Cardputer Zero)");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &r.body);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
    if (list) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
    if (json) {
      curl_easy_setopt(curl, CURLOPT_POST, 1L);
      curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json->c_str());
      curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(json->size()));
    }
    const CURLcode rc = curl_easy_perform(curl);
    if (rc == CURLE_OK) {
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &r.status);
    } else {
      r.error = errbuf[0] ? errbuf : curl_easy_strerror(rc);
    }
    if (list) curl_slist_free_all(list);
    curl_easy_cleanup(curl);
    return r;
  }
};

}  // namespace

Http& default_http() {
  static CurlHttp http;
  return http;
}

std::string describe_failure(const HttpResponse& r) {
  if (r.status == 0) return r.error.empty() ? "Could not connect" : "Could not connect: " + r.error;
  if (r.status == 401 || r.status == 403) return "Not signed in (server said " + std::to_string(r.status) + ")";
  if (r.status == 404) return "Not found (404)";
  return "Server said " + std::to_string(r.status);
}

}  // namespace podshelf
