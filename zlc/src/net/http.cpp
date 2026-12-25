#include "net/http.h"

#include <curl/curl.h>

#include <memory>

namespace zlc::net {
namespace {

struct Sink {
  std::string* body;
  size_t max_body;
  const std::function<bool(const char*, size_t)>* on_chunk;
  size_t total = 0;
  bool overflow = false;
};

size_t on_data(char* ptr, size_t size, size_t nmemb, void* user) {
  auto* sink = static_cast<Sink*>(user);
  const size_t n = size * nmemb;
  if (sink->on_chunk && *sink->on_chunk) {
    sink->total += n;
    if (sink->total > sink->max_body) {
      sink->overflow = true;
      return 0;
    }
    return (*sink->on_chunk)(ptr, n) ? n : 0;
  }
  if (sink->body->size() + n > sink->max_body) {
    sink->overflow = true;
    return 0;  // makes curl stop with CURLE_WRITE_ERROR
  }
  sink->body->append(ptr, n);
  return n;
}

struct EasyDeleter {
  void operator()(CURL* c) const { curl_easy_cleanup(c); }
};

CURL* thread_handle() {
  thread_local std::unique_ptr<CURL, EasyDeleter> handle(curl_easy_init());
  return handle.get();
}

}  // namespace

void global_init() { curl_global_init(CURL_GLOBAL_DEFAULT); }
void global_cleanup() { curl_global_cleanup(); }

HttpResponse CurlHttp::send(const HttpRequest& request) {
  HttpResponse res;
  CURL* c = thread_handle();
  if (!c) {
    res.error = "network library failed to start";
    return res;
  }
  curl_easy_reset(c);

  Sink sink{&res.body, request.max_body, &request.on_chunk};
  curl_slist* headers = nullptr;
  for (const auto& h : request.headers) {
    const std::string line = h.first + ": " + h.second;
    headers = curl_slist_append(headers, line.c_str());
  }
  if (!request.body.empty()) headers = curl_slist_append(headers, "Content-Type: application/json");

  curl_easy_setopt(c, CURLOPT_URL, request.url.c_str());
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, request.connect_timeout_ms);
  curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, request.timeout_ms);
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
  curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");  // gzip: playlists shrink a lot
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(c, CURLOPT_USERAGENT, request.user_agent.empty() ? "ZLC/" ZLC_VERSION " (Cardputer Zero)" : request.user_agent.c_str());
  curl_easy_setopt(c, CURLOPT_TCP_KEEPALIVE, 1L);
  if (request.on_chunk) curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);  // an error page is no list
  if (request.low_speed_s > 0) {
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 100L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, request.low_speed_s);
  }
  if (request.method == "POST") {
    curl_easy_setopt(c, CURLOPT_POST, 1L);
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, request.body.c_str());
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(request.body.size()));
  } else if (request.method == "DELETE") {
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, "DELETE");
  }

  const CURLcode rc = curl_easy_perform(c);
  if (rc == CURLE_OK) {
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &res.status);
    char* eff = nullptr;
    if (curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &eff) == CURLE_OK && eff) res.effective_url = eff;
  } else {
    if (rc == CURLE_HTTP_RETURNED_ERROR) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &res.status);
    res.body.clear();
    res.error = sink.overflow ? "answer too big" : curl_easy_strerror(rc);
  }
  // The handle keeps pointers to these until the next reset; clear them now.
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, nullptr);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, nullptr);
  curl_slist_free_all(headers);
  return res;
}

}  // namespace zlc::net
