#include "net/http.h"
#include "net/tls.h"

#include <curl/curl.h>

#include <memory>

namespace proxzero::net {
namespace {

struct Sink {
  std::string* body;
  size_t max_body;
  bool overflow = false;
};

size_t on_data(char* ptr, size_t size, size_t nmemb, void* user) {
  auto* sink = static_cast<Sink*>(user);
  const size_t n = size * nmemb;
  if (sink->body->size() + n > sink->max_body) {
    sink->overflow = true;
    return 0;  // makes curl stop with CURLE_WRITE_ERROR
  }
  sink->body->append(ptr, n);
  return n;
}

size_t on_header(char* ptr, size_t size, size_t nmemb, void* user) {
  auto* reason = static_cast<std::string*>(user);
  const size_t n = size * nmemb;
  std::string line(ptr, n);
  if (line.rfind("HTTP/", 0) == 0) {
    // "HTTP/1.1 500 VM 100 not running\r\n": keep the text after the code (the last status line wins,
    // after redirects and 100 Continue).
    const auto a = line.find(' ');
    const auto b = a == std::string::npos ? a : line.find(' ', a + 1);
    reason->clear();
    if (b != std::string::npos) {
      *reason = line.substr(b + 1);
      while (!reason->empty() && (reason->back() == '\r' || reason->back() == '\n')) reason->pop_back();
    }
  }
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

void apply_tls(void* handle, const TlsPolicy& tls) {
  CURL* c = static_cast<CURL*>(handle);
  if (tls.insecure || !tls.pinned_key.empty()) {
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
  }
  // libcurl checks the pinned key even with VERIFYPEER off, so a pinned self-signed certificate is
  // as safe as a CA-signed one: any other key fails with CURLE_SSL_PINNEDPUBKEYNOTMATCH.
  if (!tls.insecure && !tls.pinned_key.empty()) curl_easy_setopt(c, CURLOPT_PINNEDPUBLICKEY, tls.pinned_key.c_str());
}

HttpResponse CurlHttp::send(const HttpRequest& request) {
  HttpResponse res;
  CURL* c = thread_handle();
  if (!c) {
    res.error = "network library failed to start";
    return res;
  }
  curl_easy_reset(c);

  Sink sink{&res.body, request.max_body};
  curl_slist* headers = nullptr;
  for (const auto& h : request.headers) {
    const std::string line = h.first + ": " + h.second;
    headers = curl_slist_append(headers, line.c_str());
  }
  if (request.method == "POST" || request.method == "PUT") {
    const std::string ct = "Content-Type: " + request.content_type;
    headers = curl_slist_append(headers, ct.c_str());
  }

  curl_easy_setopt(c, CURLOPT_URL, request.url.c_str());
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, request.connect_timeout_ms);
  curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, request.timeout_ms);
  curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header);
  curl_easy_setopt(c, CURLOPT_HEADERDATA, &res.reason);
  curl_easy_setopt(c, CURLOPT_USERAGENT,
                   request.user_agent.empty() ? "ProxZero/" PROXZERO_VERSION " (Cardputer Zero)" : request.user_agent.c_str());
  curl_easy_setopt(c, CURLOPT_TCP_KEEPALIVE, 1L);
  apply_tls(c, request.tls);
  if (request.want_certificate) curl_easy_setopt(c, CURLOPT_CERTINFO, 1L);
  if (request.method == "POST" || request.method == "PUT") {
    if (request.method == "PUT") curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, "PUT");
    else curl_easy_setopt(c, CURLOPT_POST, 1L);
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, request.body.c_str());
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(request.body.size()));
  } else if (request.method == "DELETE") {
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, "DELETE");
  }

  const CURLcode rc = curl_easy_perform(c);
  if (rc == CURLE_OK) {
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &res.status);
  } else {
    res.status = 0;
    res.body.clear();
    res.error = sink.overflow ? "answer too big" : curl_easy_strerror(rc);
    res.pin_mismatch = rc == CURLE_SSL_PINNEDPUBKEYNOTMATCH;
    res.tls_untrusted = rc == CURLE_PEER_FAILED_VERIFICATION || res.pin_mismatch
#if defined(CURLE_SSL_CACERT) && CURLE_SSL_CACERT != CURLE_PEER_FAILED_VERIFICATION
                        || rc == CURLE_SSL_CACERT
#endif
        ;
  }
  if (request.want_certificate) {
    curl_certinfo* ci = nullptr;
    if (curl_easy_getinfo(c, CURLINFO_CERTINFO, &ci) == CURLE_OK && ci && ci->num_of_certs > 0) {
      for (curl_slist* s = ci->certinfo[0]; s; s = s->next) {
        const std::string line = s->data ? s->data : "";
        if (line.rfind("Cert:", 0) == 0) res.certificate_pem = line.substr(5);
      }
    }
  }
  // The handle keeps pointers to these until the next reset; clear them now.
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, nullptr);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, nullptr);
  curl_easy_setopt(c, CURLOPT_HEADERDATA, nullptr);
  curl_slist_free_all(headers);
  return res;
}

}  // namespace proxzero::net
