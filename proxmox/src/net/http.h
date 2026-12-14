#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace proxzero::net {

// How the server's TLS certificate is checked.
struct TlsPolicy {
  // Pinned key ("sha256//<base64 of the SPKI hash>") of a certificate the person accepted. When set,
  // the normal CA check is skipped and only this exact key is accepted (self-signed Proxmox certs).
  std::string pinned_key;
  // Accept anything (only used to fetch an unknown certificate so it can be shown to the person).
  bool insecure = false;
};

struct HttpRequest {
  std::string method = "GET";  // GET, POST, PUT, DELETE
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
  std::string content_type = "application/x-www-form-urlencoded";
  long connect_timeout_ms = 5000;
  long timeout_ms = 15000;
  size_t max_body = 8 * 1024 * 1024;  // bigger answers are refused (a wrong URL never fills the RAM)
  TlsPolicy tls;
  bool want_certificate = false;  // fill HttpResponse::certificate_pem
  std::string user_agent;         // empty: "ProxZero/<version>"
};

struct HttpResponse {
  long status = 0;          // 0: no answer (see error)
  std::string body;
  std::string error;        // set when status is 0
  std::string reason;       // text of the status line ("VM 100 not running"): Proxmox puts its errors there
  bool tls_untrusted = false;  // the certificate is not trusted (unknown CA, self-signed, pin mismatch)
  bool pin_mismatch = false;   // a pinned key was set and the server showed another one
  std::string certificate_pem;  // the server's leaf certificate, when asked for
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

}  // namespace proxzero::net
