// SPDX-License-Identifier: MIT
// HTTPS server for the web console: TLS, request parsing, sign-in and sessions. Requests that
// need the vault are queued and answered by WebConsole::process() on the UI thread (web_api.cpp).
#include "web.h"

#include "crypto.h"
#include "secure.h"

#include <openssl/bn.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace app {

// web_assets.cpp
extern const char* const kWebIndexHtml;
extern const char* const kWebAppJs;
extern const char* const kWebAppCss;

namespace {
namespace fs = std::filesystem;

constexpr std::size_t kMaxHeader = 16 * 1024;
constexpr std::size_t kMaxBody = 2 * 1024 * 1024;
constexpr uint32_t kIdleStopMs = 10 * 60 * 1000;     // whole server
constexpr uint32_t kSessionIdleMs = 30 * 60 * 1000;  // one browser
constexpr int kMaxFailures = 5;
constexpr std::size_t kMaxSessions = 8;

uint32_t now_ms() {
    using namespace std::chrono;
    return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

std::string config_dir() {
    if (const char* x = std::getenv("XDG_CONFIG_HOME"); x && *x) return (fs::path(x) / "keezero").string();
    const char* h = std::getenv("HOME");
    return (fs::path(h && *h ? h : "/tmp") / ".config" / "keezero").string();
}

std::string url_decode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') {
            out.push_back(' ');
        } else if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
                   std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            out.push_back(static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16)));
            i += 2;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

void parse_form(const std::string& s, std::map<std::string, std::string>& out) {
    std::size_t pos = 0;
    while (pos <= s.size()) {
        std::size_t amp = s.find('&', pos);
        if (amp == std::string::npos) amp = s.size();
        const std::string part = s.substr(pos, amp - pos);
        if (!part.empty()) {
            const std::size_t eq = part.find('=');
            std::string k = url_decode(part.substr(0, eq));
            std::string v = eq == std::string::npos ? "" : url_decode(part.substr(eq + 1));
            out[k] = std::move(v);
        }
        pos = amp + 1;
    }
}

const char* status_text(int s) {
    switch (s) {
        case 200: return "OK";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 409: return "Conflict";
        case 413: return "Payload Too Large";
        case 423: return "Locked";
        case 500: return "Internal Server Error";
        case 503: return "Service Unavailable";
        default: return "Error";
    }
}

HttpResponse json_error(int status, const std::string& msg) {
    HttpResponse r;
    r.status = status;
    std::string esc;
    for (char c : msg) {
        if (c == '"' || c == '\\') esc.push_back('\\');
        if (static_cast<unsigned char>(c) >= 0x20) esc.push_back(c);
    }
    r.body = "{\"error\":\"" + esc + "\"}";
    return r;
}

// Makes (once) and loads the self-signed certificate. Returns "" or an error.
std::string load_certificate(SSL_CTX* ctx, std::string& fingerprint) {
    std::error_code ec;
    fs::create_directories(config_dir(), ec);
    const std::string key_path = (fs::path(config_dir()) / "web-key.pem").string();
    const std::string cert_path = (fs::path(config_dir()) / "web-cert.pem").string();
    if (!fs::exists(key_path, ec) || !fs::exists(cert_path, ec)) {
        EVP_PKEY* pkey = EVP_EC_gen("P-256");
        X509* x = X509_new();
        if (!pkey || !x) return "could not create a certificate";
        X509_set_version(x, 2);
        uint8_t serial[16];
        kdbx::crypto::random_bytes(serial, sizeof(serial));
        serial[0] &= 0x7F;
        BIGNUM* bn = BN_bin2bn(serial, sizeof(serial), nullptr);
        BN_to_ASN1_INTEGER(bn, X509_get_serialNumber(x));
        BN_free(bn);
        X509_gmtime_adj(X509_getm_notBefore(x), -24 * 3600);
        X509_gmtime_adj(X509_getm_notAfter(x), 10L * 365 * 24 * 3600);
        X509_set_pubkey(x, pkey);
        X509_NAME* name = X509_get_subject_name(x);
        X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                                   reinterpret_cast<const unsigned char*>("KeeZero on Cardputer Zero"), -1, -1, 0);
        X509_set_issuer_name(x, name);
        X509_sign(x, pkey, EVP_sha256());
        const mode_t old = ::umask(077);
        FILE* kf = std::fopen(key_path.c_str(), "wb");
        FILE* cf = std::fopen(cert_path.c_str(), "wb");
        ::umask(old);
        const bool ok = kf && cf && PEM_write_PrivateKey(kf, pkey, nullptr, nullptr, 0, nullptr, nullptr) == 1 &&
                        PEM_write_X509(cf, x) == 1;
        if (kf) std::fclose(kf);
        if (cf) std::fclose(cf);
        ::chmod(key_path.c_str(), 0600);
        X509_free(x);
        EVP_PKEY_free(pkey);
        if (!ok) return "could not save the certificate in " + config_dir();
    }
    if (SSL_CTX_use_certificate_file(ctx, cert_path.c_str(), SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(ctx, key_path.c_str(), SSL_FILETYPE_PEM) != 1 || SSL_CTX_check_private_key(ctx) != 1)
        return "the web console certificate is damaged; delete " + cert_path;
    X509* cert = SSL_CTX_get0_certificate(ctx);
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    X509_digest(cert, EVP_sha256(), md, &len);
    fingerprint.clear();
    for (unsigned i = 0; i < len && i < 8; ++i) {
        char b[4];
        std::snprintf(b, sizeof(b), "%02X", md[i]);
        fingerprint += (i ? ":" : "") + std::string(b);
    }
    return {};
}

std::string make_code() {
    static const char* alphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";  // no 0/O, 1/I
    std::string code;
    uint8_t b[8];
    kdbx::crypto::random_bytes(b, sizeof(b));
    for (int i = 0; i < 8; ++i) {
        if (i == 4) code.push_back('-');
        code.push_back(alphabet[b[i] & 31]);
    }
    return code;
}

std::string normalize_code(const std::string& s) {
    std::string out;
    for (char c : s)
        if (std::isalnum(static_cast<unsigned char>(c)))
            out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    return out;
}

bool ssl_write_all(SSL* ssl, const char* data, std::size_t n) {
    while (n > 0) {
        const int chunk = static_cast<int>(std::min<std::size_t>(n, 1u << 16));
        const int w = SSL_write(ssl, data, chunk);
        if (w <= 0) return false;
        data += w;
        n -= static_cast<std::size_t>(w);
    }
    return true;
}

}  // namespace

HttpRequest::~HttpRequest() {
    kdbx::wipe_string(body);
    for (auto& kv : query) kdbx::wipe_string(kv.second);
}
HttpResponse::~HttpResponse() { kdbx::wipe_string(body); }

WebConsole::WebConsole() = default;

WebConsole::~WebConsole() { stop(); }

std::string WebConsole::start(int port) {
    stop();
    SSL_CTX* ctx = SSL_CTX_new(TLS_server_method());
    if (!ctx) return "TLS is not available";
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
    SSL_CTX_set_options(ctx, SSL_OP_NO_RENEGOTIATION | SSL_OP_CIPHER_SERVER_PREFERENCE);
    std::string err = load_certificate(ctx, fingerprint_);
    if (!err.empty()) {
        SSL_CTX_free(ctx);
        return err;
    }
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    int one = 1;
    if (fd >= 0) ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (fd < 0 || ::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(fd, 8) != 0) {
        const std::string e = std::strerror(errno);
        if (fd >= 0) ::close(fd);
        SSL_CTX_free(ctx);
        return "cannot listen on port " + std::to_string(port) + ": " + e;
    }
    listen_fd_ = fd;
    port_ = port;
    ssl_ctx_ = ctx;
    code_ = make_code();
#if USE_DESKTOP
    // Desktop simulator only: lets automated browser tests read the access code.
    if (const char* f = std::getenv("KEEZERO_TEST_CODE_FILE")) {
        if (FILE* out = std::fopen(f, "w")) {
            std::fputs(code_.c_str(), out);
            std::fclose(out);
        }
    }
#endif
    {
        std::lock_guard<std::mutex> lock(mutex_);
        sessions_.clear();
        failures_ = 0;
        last_request_ms_ = now_ms();
        event_.clear();
        stop_reason_.clear();
    }
    stopping_ = false;
    running_ = true;
    thread_ = std::thread([this] { serve(); });
    return {};
}

void WebConsole::stop(const std::string& reason) {
    const bool was_running = running_;
    if (thread_.joinable()) {
        stopping_ = true;
        cv_.notify_all();
        thread_.join();
    }
    if (listen_fd_ >= 0) ::close(listen_fd_);
    listen_fd_ = -1;
    if (ssl_ctx_) SSL_CTX_free(static_cast<SSL_CTX*>(ssl_ctx_));
    ssl_ctx_ = nullptr;
    std::lock_guard<std::mutex> lock(mutex_);
    sessions_.clear();
    if (!reason.empty() && was_running) stop_reason_ = reason;
    running_ = false;
    kdbx::wipe_string(code_);
}

std::vector<std::string> WebConsole::urls() const {
    std::vector<std::string> out;
    ifaddrs* list = nullptr;
    if (::getifaddrs(&list) != 0) return out;
    for (ifaddrs* a = list; a; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET) continue;
        if ((a->ifa_flags & IFF_LOOPBACK) || !(a->ifa_flags & IFF_UP)) continue;
        const std::string name = a->ifa_name ? a->ifa_name : "";
        if (name.rfind("docker", 0) == 0 || name.rfind("br-", 0) == 0 || name.rfind("veth", 0) == 0) continue;
        char ip[INET_ADDRSTRLEN];
        ::inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(a->ifa_addr)->sin_addr, ip, sizeof(ip));
        std::string url = "https://" + std::string(ip) + ":" + std::to_string(port_);
        if (name.rfind("wlan", 0) == 0) out.insert(out.begin(), url);  // Wi-Fi first
        else out.push_back(url);
    }
    ::freeifaddrs(list);
    return out;
}

int WebConsole::sessions() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<int>(sessions_.size());
}

std::string WebConsole::take_event() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string e;
    e.swap(event_);
    return e;
}

std::string WebConsole::take_stop_reason() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string e;
    e.swap(stop_reason_);
    return e;
}

void WebConsole::event(const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex_);
    event_ = text;
}

void WebConsole::serve() {
    while (!stopping_) {
        pollfd p{listen_fd_, POLLIN, 0};
        const int n = ::poll(&p, 1, 500);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const uint32_t now = now_ms();
            for (auto it = sessions_.begin(); it != sessions_.end();)
                it = now - it->second > kSessionIdleMs ? sessions_.erase(it) : std::next(it);
            if (now - last_request_ms_ > kIdleStopMs) {
                stop_reason_ = "not used for 10 minutes";
                break;
            }
            if (failures_ >= kMaxFailures) {
                stop_reason_ = "too many wrong access codes";
                break;
            }
        }
        if (n <= 0 || !(p.revents & POLLIN)) continue;
        sockaddr_in peer{};
        socklen_t len = sizeof(peer);
        const int fd = ::accept4(listen_fd_, reinterpret_cast<sockaddr*>(&peer), &len, SOCK_CLOEXEC);
        if (fd < 0) continue;
        char ip[INET_ADDRSTRLEN] = "?";
        ::inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip));
        timeval tv{10, 0};
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        handle_connection(fd, ip);
        ::close(fd);
    }
    // Stopped by itself (idle, failures) or by stop(): running() turns false at once.
    std::lock_guard<std::mutex> lock(mutex_);
    sessions_.clear();
    running_ = false;
}

void WebConsole::handle_connection(int fd, const std::string& peer) {
    SSL* ssl = SSL_new(static_cast<SSL_CTX*>(ssl_ctx_));
    if (!ssl) return;
    SSL_set_fd(ssl, fd);
    if (SSL_accept(ssl) != 1) {  // e.g. the browser refusing the self-signed certificate the first time
        SSL_free(ssl);
        ERR_clear_error();
        return;
    }
    char buf[4096];
    // Keep-alive: answer requests on this connection until the browser stops sending. Only one
    // connection is served at a time, so idle keep-alive connections are closed after 2 s.
    timeval short_tv{2, 0};
    for (int served = 0; served < 100 && !stopping_; ++served) {
        if (served == 1) ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &short_tv, sizeof(short_tv));
        HttpRequest req;
        req.peer = peer;
        std::string raw;
        std::size_t header_end = std::string::npos;
        bool closed = false;
        while ((header_end = raw.find("\r\n\r\n")) == std::string::npos) {
            const int r = SSL_read(ssl, buf, sizeof(buf));
            if (r <= 0 || raw.size() > kMaxHeader) {
                closed = true;
                break;
            }
            raw.append(buf, static_cast<std::size_t>(r));
        }
        if (closed) {
            kdbx::wipe_string(raw);
            break;
        }
        // Request line and headers.
        const std::string head = raw.substr(0, header_end);
        const std::size_t line_end = head.find("\r\n");
        const std::string first = head.substr(0, line_end);
        const std::size_t sp1 = first.find(' '), sp2 = first.rfind(' ');
        if (sp1 == std::string::npos || sp2 == sp1) break;
        req.method = first.substr(0, sp1);
        const std::string target = first.substr(sp1 + 1, sp2 - sp1 - 1);
        const std::size_t q = target.find('?');
        req.path = target.substr(0, q);
        if (q != std::string::npos) parse_form(target.substr(q + 1), req.query);
        std::size_t pos = line_end == std::string::npos ? head.size() : line_end + 2;
        while (pos < head.size()) {
            std::size_t e = head.find("\r\n", pos);
            if (e == std::string::npos) e = head.size();
            const std::string line = head.substr(pos, e - pos);
            const std::size_t c = line.find(':');
            if (c != std::string::npos) {
                std::string k = line.substr(0, c);
                std::transform(k.begin(), k.end(), k.begin(), [](unsigned char ch) { return std::tolower(ch); });
                std::string v = line.substr(c + 1);
                while (!v.empty() && v.front() == ' ') v.erase(0, 1);
                req.headers[k] = v;
            }
            pos = e + 2;
        }
        std::size_t length = 0;
        if (auto it = req.headers.find("content-length"); it != req.headers.end())
            length = std::strtoul(it->second.c_str(), nullptr, 10);
        if (length > kMaxBody) {
            const std::string out = "HTTP/1.1 413 Payload Too Large\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            ssl_write_all(ssl, out.data(), out.size());
            kdbx::wipe_string(raw);
            break;
        }
        req.body = raw.substr(header_end + 4);
        kdbx::wipe_string(raw);
        while (req.body.size() < length) {
            const int r = SSL_read(ssl, buf, sizeof(buf));
            if (r <= 0) break;
            req.body.append(buf, static_cast<std::size_t>(r));
        }
        if (req.body.size() > length) req.body.resize(length);
        const auto ct = req.headers.find("content-type");
        if (req.method == "POST" && ct != req.headers.end() && ct->second.find("x-www-form-urlencoded") != std::string::npos)
            parse_form(req.body, req.query);

        const bool keep = req.headers["connection"] != "close";
        HttpResponse res = dispatch(req);
        std::string out = "HTTP/1.1 " + std::to_string(res.status) + " " + status_text(res.status) + "\r\n";
        out += "Content-Type: " + res.type + "\r\n";
        out += "Content-Length: " + std::to_string(res.body.size()) + "\r\n";
        out += "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n";
        out += "Referrer-Policy: no-referrer\r\n";
        out += "Content-Security-Policy: default-src 'self'; img-src 'self' data:; frame-ancestors 'none'; "
               "form-action 'self'\r\n";
        for (const auto& h : res.headers) out += h + "\r\n";
        out += keep ? "Connection: keep-alive\r\n\r\n" : "Connection: close\r\n\r\n";
        const bool ok = ssl_write_all(ssl, out.data(), out.size()) && ssl_write_all(ssl, res.body.data(), res.body.size());
        if (!ok || !keep) break;
    }
    kdbx::secure_wipe(buf, sizeof(buf));
    SSL_shutdown(ssl);
    SSL_free(ssl);
    ERR_clear_error();
}

std::string WebConsole::session_of(const HttpRequest& req) const {
    auto it = req.headers.find("cookie");
    if (it == req.headers.end()) return {};
    const std::string& c = it->second;
    std::size_t p = c.find("kz=");
    while (p != std::string::npos && p > 0 && c[p - 1] != ' ' && c[p - 1] != ';') p = c.find("kz=", p + 1);
    if (p == std::string::npos) return {};
    const std::size_t e = c.find(';', p);
    return c.substr(p + 3, e == std::string::npos ? std::string::npos : e - p - 3);
}

HttpResponse WebConsole::dispatch(HttpRequest& req) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        last_request_ms_ = now_ms();
    }
    auto asset = [](const char* type, const char* body) {
        HttpResponse r;
        r.type = type;
        r.body = body;
        return r;
    };
    if (req.method == "GET" && (req.path == "/" || req.path == "/index.html")) return asset("text/html; charset=utf-8", kWebIndexHtml);
    if (req.method == "GET" && req.path == "/app.js") return asset("text/javascript; charset=utf-8", kWebAppJs);
    if (req.method == "GET" && req.path == "/app.css") return asset("text/css; charset=utf-8", kWebAppCss);
    if (req.path.rfind("/api/", 0) != 0) {
        HttpResponse r;
        r.status = req.path == "/favicon.ico" ? 204 : 404;
        r.type = "text/plain";
        return r;
    }
    // Every API call must come from our page: a custom header needs CORS, which we never allow.
    if (req.headers["x-keezero"] != "1") return json_error(403, "missing header");
    if (req.method != "GET" && req.method != "POST") return json_error(405, "method not allowed");

    if (req.path == "/api/login") {
        if (req.method != "POST") return json_error(405, "use POST");
        std::unique_lock<std::mutex> lock(mutex_);
        const std::string want = normalize_code(code_);
        const std::string got = normalize_code(req.query["code"]);
        const bool ok = !want.empty() && got.size() == want.size() &&
                        kdbx::crypto::equal(reinterpret_cast<const uint8_t*>(got.data()),
                                            reinterpret_cast<const uint8_t*>(want.data()), want.size());
        if (!ok) {
            ++failures_;
            const int f = failures_;
            event_ = "Wrong access code from " + req.peer + " (" + std::to_string(f) + "/" + std::to_string(kMaxFailures) + ")";
            lock.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(800));
            return json_error(401, f >= kMaxFailures ? "Too many wrong codes. The web console has stopped."
                                                     : "Wrong access code. Look at the Cardputer screen.");
        }
        if (sessions_.size() >= kMaxSessions) sessions_.erase(sessions_.begin());
        uint8_t t[32];
        kdbx::crypto::random_bytes(t, sizeof(t));
        const std::string token = kdbx::crypto::hex_encode(t, sizeof(t));
        sessions_[token] = now_ms();
        event_ = "Browser signed in from " + req.peer;
        HttpResponse r;
        r.body = "{\"ok\":true}";
        r.headers.push_back("Set-Cookie: kz=" + token + "; Path=/; Secure; HttpOnly; SameSite=Strict");
        return r;
    }
    const std::string token = session_of(req);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = token.empty() ? sessions_.end() : sessions_.find(token);
        if (it == sessions_.end()) return json_error(401, "signin");
        if (req.path == "/api/logout") {
            sessions_.erase(it);
            HttpResponse r;
            r.body = "{\"ok\":true}";
            r.headers.push_back("Set-Cookie: kz=; Path=/; Secure; HttpOnly; SameSite=Strict; Max-Age=0");
            return r;
        }
        it->second = now_ms();
    }
    // Hand the request to the UI thread and wait for the answer.
    Pending p;
    p.req = std::move(req);
    std::unique_lock<std::mutex> lock(mutex_);
    queue_.push_back(&p);
    cv_.wait_for(lock, std::chrono::seconds(20), [&] { return p.done || stopping_.load(); });
    if (!p.done) {
        auto it = std::find(queue_.begin(), queue_.end(), &p);
        if (it != queue_.end()) {  // not picked up: safe to give up
            queue_.erase(it);
            return json_error(503, "the device is busy, try again");
        }
        cv_.wait(lock, [&] { return p.done; });  // being answered right now
    }
    return std::move(p.res);
}

bool WebConsole::process(App& app) {
    std::deque<Pending*> work;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        work.swap(queue_);
    }
    if (work.empty()) return false;
    for (Pending* p : work) {
        HttpResponse r = api(app, p->req);
        std::lock_guard<std::mutex> lock(mutex_);
        p->res = std::move(r);
        p->done = true;
    }
    cv_.notify_all();
    return true;
}

}  // namespace app
