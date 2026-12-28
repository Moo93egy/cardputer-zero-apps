#include "net/fetch.h"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <chrono>

#include "net/tls.h"

namespace portalpass::net {
namespace {

constexpr size_t kMaxBody = 1024 * 1024;

size_t on_body(char* p, size_t size, size_t n, void* user) {
  auto* b = static_cast<std::string*>(user);
  const size_t len = size * n;
  // The rest of a huge page is not needed to find its form.
  if (b->size() < kMaxBody) b->append(p, std::min(len, kMaxBody - b->size()));
  return len;
}

size_t on_header(char* p, size_t size, size_t n, void* user) {
  auto* r = static_cast<Response*>(user);
  const size_t len = size * n;
  std::string line(p, len);
  while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
  if (line.rfind("HTTP/", 0) == 0) {  // a new answer (after 100 Continue)
    r->location.clear();
    r->cookie_names.clear();
    return len;
  }
  const size_t c = line.find(':');
  if (c == std::string::npos) return len;
  std::string k = line.substr(0, c), v = line.substr(c + 1);
  for (char& ch : k) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  v.erase(0, std::min(v.find_first_not_of(' '), v.size()));
  if (k == "location") r->location = v;
  else if (k == "content-type") r->type = v;
  else if (k == "server") r->server = v;
  else if (k == "date") r->date = curl_getdate(v.c_str(), nullptr);
  else if (k == "set-cookie") r->cookie_names.push_back(v.substr(0, v.find('=')));
  return len;
}

class CurlFetcher : public Fetcher {
 public:
  explicit CurlFetcher(Dns& dns) : dns_(dns), share_(curl_share_init()) { curl_share_setopt(share_, CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE); }
  ~CurlFetcher() override { curl_share_cleanup(share_); }

  void forget_cookies() override {
    curl_share_cleanup(share_);
    share_ = curl_share_init();
    curl_share_setopt(share_, CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE);
  }

  Response fetch(const Request& q) override {
    Response r = once(q, false);
    if (r.problem == Response::Problem::OldTls) {
      // Old controllers only speak TLS 1.0 or use short keys. The certificate is still checked.
      Response again = once(q, true);
      if (again.status != 0 || again.problem == Response::Problem::Certificate) {
        again.old_tls = true;
        return again;
      }
    }
    return r;
  }

 private:
  Response once(const Request& q, bool old_tls) {
    Response r;
    const auto start = std::chrono::steady_clock::now();
    auto finish = [&]() -> Response& {
      r.ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
      return r;
    };
    const Url u = parse_url(q.url);
    if (!u.ok) {
      r.problem = Response::Problem::Other;
      r.error = "not a web address";
      return finish();
    }
    const Dns::Answer a = dns_.lookup(u.host);
    if (a.ip.empty()) {
      r.problem = Response::Problem::Name;
      r.error = "cannot find " + u.host + ": " + a.error;
      return finish();
    }
    r.ip = a.ip;
    CURL* c = curl_easy_init();
    if (!c) {
      r.problem = Response::Problem::Other;
      r.error = "network library failed to start";
      return finish();
    }
    curl_slist* resolve = curl_slist_append(nullptr, (u.host + ":" + std::to_string(u.port) + ":" + a.ip).c_str());
    curl_slist* headers = nullptr;
    auto header = [&headers](const std::string& h) { headers = curl_slist_append(headers, h.c_str()); };
    header("Accept: text/html,application/xhtml+xml,*/*;q=0.8");
    header("Accept-Language: en-US,en;q=0.9,de;q=0.7");
    header("Expect:");
    if (q.method == "POST") {
      const Url from = parse_url(q.referer);
      if (from.ok) header("Origin: " + from.origin());
      curl_easy_setopt(c, CURLOPT_POST, 1L);
      curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(q.body.size()));
      curl_easy_setopt(c, CURLOPT_POSTFIELDS, q.body.c_str());
    }
    const std::string full = u.str();
    curl_easy_setopt(c, CURLOPT_URL, full.c_str());
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_PROXY, "");
    curl_easy_setopt(c, CURLOPT_RESOLVE, resolve);
    curl_easy_setopt(c, CURLOPT_IPRESOLVE, static_cast<long>(CURL_IPRESOLVE_V4));
    std::string bind;
    if (!dns_.interface().empty()) {
      bind = "if!" + dns_.interface();
      curl_easy_setopt(c, CURLOPT_INTERFACE, bind.c_str());
    }
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(c, CURLOPT_USERAGENT, q.user_agent.c_str());
    if (!q.referer.empty()) curl_easy_setopt(c, CURLOPT_REFERER, q.referer.c_str());
    if (q.cookies) {
      curl_easy_setopt(c, CURLOPT_SHARE, share_);
      curl_easy_setopt(c, CURLOPT_COOKIEFILE, "");
    }
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, std::min(q.timeout_ms, 7000L));
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, q.timeout_ms);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &r.body);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &r);
    TlsPolicy tls;
    tls.pinned_key = q.pin;
    apply_tls(c, tls);
    if (old_tls) {
      curl_easy_setopt(c, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_0));
      curl_easy_setopt(c, CURLOPT_SSL_CIPHER_LIST, "DEFAULT:@SECLEVEL=0");
    }
    const CURLcode rc = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r.status);
    // Some portals cut the connection without a proper end; the page is there all the same.
    if (rc != CURLE_OK && !(r.status > 0 && (rc == CURLE_PARTIAL_FILE || rc == CURLE_RECV_ERROR))) {
      r.status = 0;
      r.body.clear();
      explain(rc, u, r);
    }
    if (r.problem == Response::Problem::Certificate) fetch_certificate(c, r);
    curl_easy_cleanup(c);
    curl_slist_free_all(resolve);
    curl_slist_free_all(headers);
    if (!r.location.empty()) r.location = net::resolve(full, r.location);
    return finish();
  }

  static void explain(CURLcode rc, const Url& u, Response& r) {
    using P = Response::Problem;
    switch (rc) {
      case CURLE_COULDNT_CONNECT:
        r.problem = P::Connect;
        r.error = u.host_port() + " refuses the connection";
        break;
      case CURLE_OPERATION_TIMEDOUT:
        r.problem = P::Timeout;
        r.error = u.host_port() + " does not answer";
        break;
      case CURLE_PEER_FAILED_VERIFICATION:
      case CURLE_SSL_PINNEDPUBKEYNOTMATCH:
        r.problem = P::Certificate;
        r.error = "the certificate of " + u.host + " is not trusted";
        break;
      case CURLE_SSL_CONNECT_ERROR:
      case CURLE_SSL_CIPHER:
        r.problem = P::OldTls;
        r.error = u.host_port() + ": no common encryption";
        break;
      default:
        r.problem = P::Other;
        r.error = u.host_port() + ": " + curl_easy_strerror(rc);
    }
  }

  // Asks once more without checks, only to show the certificate. Nothing of the request is sent.
  static void fetch_certificate(CURL* c, Response& r) {
    Response dummy;
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &dummy.body);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &dummy);
    curl_easy_setopt(c, CURLOPT_SHARE, nullptr);
    curl_easy_setopt(c, CURLOPT_CONNECT_ONLY, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(c, CURLOPT_PINNEDPUBLICKEY, nullptr);
    curl_easy_setopt(c, CURLOPT_CERTINFO, 1L);
    curl_easy_setopt(c, CURLOPT_FRESH_CONNECT, 1L);
    if (curl_easy_perform(c) != CURLE_OK) return;
    curl_certinfo* ci = nullptr;
    if (curl_easy_getinfo(c, CURLINFO_CERTINFO, &ci) == CURLE_OK && ci && ci->num_of_certs > 0) {
      for (curl_slist* s = ci->certinfo[0]; s; s = s->next) {
        const std::string line = s->data ? s->data : "";
        if (line.rfind("Cert:", 0) == 0) r.certificate_pem = line.substr(5);
      }
    }
  }

  Dns& dns_;
  CURLSH* share_;
};

}  // namespace

void apply_tls(void* handle, const TlsPolicy& tls) {
  CURL* c = static_cast<CURL*>(handle);
  if (tls.pinned_key.empty()) return;
  // libcurl checks the pinned key even with VERIFYPEER off: any other key fails.
  curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
  curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
  curl_easy_setopt(c, CURLOPT_PINNEDPUBLICKEY, tls.pinned_key.c_str());
}

std::unique_ptr<Fetcher> make_fetcher(Dns& dns) { return std::make_unique<CurlFetcher>(dns); }
void global_init() { curl_global_init(CURL_GLOBAL_DEFAULT); }
void global_cleanup() { curl_global_cleanup(); }

}  // namespace portalpass::net
