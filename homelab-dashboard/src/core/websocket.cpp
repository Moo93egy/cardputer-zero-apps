#include "core/websocket.h"

#include <curl/curl.h>
#include <poll.h>

#include <chrono>
#include <cstring>
#include <mutex>
#include <random>

namespace labdash {
namespace ws {

constexpr size_t kMaxMessage = 32u << 20;  // 32 MB

std::string encode(uint8_t opcode, const std::string& payload, uint32_t mask_key) {
  std::string out;
  out += static_cast<char>(0x80 | (opcode & 0x0f));
  const uint64_t n = payload.size();
  if (n < 126) {
    out += static_cast<char>(0x80 | n);
  } else if (n <= 0xffff) {
    out += static_cast<char>(0x80 | 126);
    out += static_cast<char>((n >> 8) & 0xff);
    out += static_cast<char>(n & 0xff);
  } else {
    out += static_cast<char>(0x80 | 127);
    for (int i = 7; i >= 0; --i) out += static_cast<char>((n >> (8 * i)) & 0xff);
  }
  const uint8_t mask[4] = {static_cast<uint8_t>(mask_key >> 24), static_cast<uint8_t>(mask_key >> 16),
                           static_cast<uint8_t>(mask_key >> 8), static_cast<uint8_t>(mask_key)};
  out.append(reinterpret_cast<const char*>(mask), 4);
  for (size_t i = 0; i < payload.size(); ++i) out += static_cast<char>(payload[i] ^ mask[i % 4]);
  return out;
}

long decode(const std::string& buf, Frame& out) {
  if (buf.size() < 2) return 0;
  const auto* b = reinterpret_cast<const uint8_t*>(buf.data());
  out.fin = (b[0] & 0x80) != 0;
  out.opcode = b[0] & 0x0f;
  const bool masked = (b[1] & 0x80) != 0;
  uint64_t n = b[1] & 0x7f;
  size_t pos = 2;
  if (n == 126) {
    if (buf.size() < 4) return 0;
    n = (uint64_t(b[2]) << 8) | b[3];
    pos = 4;
  } else if (n == 127) {
    if (buf.size() < 10) return 0;
    n = 0;
    for (int i = 0; i < 8; ++i) n = (n << 8) | b[2 + i];
    pos = 10;
  }
  if (n > kMaxMessage) return -1;
  uint8_t mask[4] = {0, 0, 0, 0};
  if (masked) {
    if (buf.size() < pos + 4) return 0;
    std::memcpy(mask, b + pos, 4);
    pos += 4;
  }
  if (buf.size() < pos + n) return 0;
  out.payload.assign(buf, pos, static_cast<size_t>(n));
  if (masked) {
    for (size_t i = 0; i < out.payload.size(); ++i) out.payload[i] = static_cast<char>(out.payload[i] ^ mask[i % 4]);
  }
  return static_cast<long>(pos + n);
}

bool parse_url(const std::string& url, Url& out) {
  std::string rest;
  auto starts = [&](const char* p) { return url.compare(0, std::strlen(p), p) == 0; };
  if (starts("wss://")) out.tls = true, rest = url.substr(6);
  else if (starts("https://")) out.tls = true, rest = url.substr(8);
  else if (starts("ws://")) out.tls = false, rest = url.substr(5);
  else if (starts("http://")) out.tls = false, rest = url.substr(7);
  else return false;
  const auto slash = rest.find('/');
  std::string hostport = rest.substr(0, slash);
  out.path = slash == std::string::npos ? "/" : rest.substr(slash);
  if (hostport.empty()) return false;
  out.host_header = hostport;
  out.port = out.tls ? 443 : 80;
  if (hostport.front() == '[') {  // [v6]:port
    const auto close = hostport.find(']');
    if (close == std::string::npos) return false;
    out.host = hostport.substr(1, close - 1);
    if (close + 1 < hostport.size() && hostport[close + 1] == ':') out.port = std::atoi(hostport.c_str() + close + 2);
  } else {
    const auto colon = hostport.rfind(':');
    if (colon != std::string::npos) {
      out.host = hostport.substr(0, colon);
      out.port = std::atoi(hostport.c_str() + colon + 1);
    } else {
      out.host = hostport;
    }
  }
  return !out.host.empty() && out.port > 0 && out.port < 65536;
}

}  // namespace ws

namespace {

using Clock = std::chrono::steady_clock;

std::string base64(const unsigned char* data, size_t n) {
  static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = uint32_t(data[i]) << 16;
    if (i + 1 < n) v |= uint32_t(data[i + 1]) << 8;
    if (i + 2 < n) v |= data[i + 2];
    out += tbl[(v >> 18) & 63];
    out += tbl[(v >> 12) & 63];
    out += i + 1 < n ? tbl[(v >> 6) & 63] : '=';
    out += i + 2 < n ? tbl[v & 63] : '=';
  }
  return out;
}

class CurlWebSocket : public WebSocket {
 public:
  CurlWebSocket() : rng_(std::random_device{}()) {
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
  }
  ~CurlWebSocket() override { close(); }

  bool is_open() const override { return curl_ != nullptr; }

  void close() override {
    if (!curl_) return;
    std::string ignored;
    const std::string frame = ws::encode(ws::kClose, std::string("\x03\xe8", 2), rng_());
    send_raw(frame, 300, ignored);
    curl_easy_cleanup(curl_);
    curl_ = nullptr;
    buf_.clear();
  }

  bool open(const std::string& url, bool verify_tls, long timeout_ms, std::string& error) override {
    close();
    ws::Url u;
    if (!ws::parse_url(url, u)) {
      error = "Bad websocket URL";
      return false;
    }
    curl_ = curl_easy_init();
    if (!curl_) {
      error = "curl init failed";
      return false;
    }
    // CONNECT_ONLY: curl connects (and does TLS), then the socket is ours.
    const std::string target = std::string(u.tls ? "https://" : "http://") + u.host_header + "/";
    curl_easy_setopt(curl_, CURLOPT_URL, target.c_str());
    curl_easy_setopt(curl_, CURLOPT_CONNECT_ONLY, 1L);
    curl_easy_setopt(curl_, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl_, CURLOPT_CONNECTTIMEOUT_MS, timeout_ms);
    curl_easy_setopt(curl_, CURLOPT_SSL_VERIFYPEER, verify_tls ? 1L : 0L);
    curl_easy_setopt(curl_, CURLOPT_SSL_VERIFYHOST, verify_tls ? 2L : 0L);
    const CURLcode rc = curl_easy_perform(curl_);
    if (rc != CURLE_OK) {
      error = curl_easy_strerror(rc);
      curl_easy_cleanup(curl_);
      curl_ = nullptr;
      return false;
    }

    unsigned char key[16];
    for (auto& k : key) k = static_cast<unsigned char>(rng_());
    std::string hs = "GET " + u.path + " HTTP/1.1\r\nHost: " + u.host_header +
                     "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n"
                     "Sec-WebSocket-Key: " + base64(key, sizeof(key)) +
                     "\r\nUser-Agent: LabDash (CardputerZero)\r\n\r\n";
    if (!send_raw(hs, timeout_ms, error)) return fail();

    // Read the answer headers.
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
    size_t end;
    while ((end = buf_.find("\r\n\r\n")) == std::string::npos) {
      if (buf_.size() > 16384) {
        error = "Bad websocket answer";
        return fail();
      }
      if (!read_some(deadline, error)) return fail();
    }
    const std::string head = buf_.substr(0, end);
    buf_.erase(0, end + 4);
    const auto sp = head.find(' ');
    const int status = sp == std::string::npos ? 0 : std::atoi(head.c_str() + sp + 1);
    if (status != 101) {
      error = status ? "HTTP " + std::to_string(status) + " (no websocket here)" : "Not a websocket server";
      if (status == 404) error = "HTTP 404: no websocket API at this URL";
      return fail();
    }
    return true;
  }

  bool send_text(const std::string& text, std::string& error) override {
    if (!curl_) {
      error = "Not connected";
      return false;
    }
    if (!send_raw(ws::encode(ws::kText, text, rng_()), 10000, error)) return fail();
    return true;
  }

  bool recv_text(std::string& out, long timeout_ms, std::string& error) override {
    if (!curl_) {
      error = "Not connected";
      return false;
    }
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
    std::string message;
    bool in_message = false;
    for (;;) {
      ws::Frame f;
      const long used = ws::decode(buf_, f);
      if (used < 0) {
        error = "Bad websocket frame";
        return fail();
      }
      if (used == 0) {
        if (!read_some(deadline, error)) {
          if (error != "Timed out") fail();
          return false;
        }
        continue;
      }
      buf_.erase(0, static_cast<size_t>(used));
      switch (f.opcode) {
        case ws::kPing: {
          std::string e;
          send_raw(ws::encode(ws::kPong, f.payload, rng_()), 2000, e);
          continue;
        }
        case ws::kPong: continue;
        case ws::kClose:
          error = "Server closed the connection";
          return fail();
        case ws::kText: case ws::kBinary:
          message = f.payload;
          in_message = true;
          break;
        case ws::kCont:
          if (!in_message) continue;
          message += f.payload;
          break;
        default: continue;
      }
      if (message.size() > ws::kMaxMessage) {
        error = "Message too big";
        return fail();
      }
      if (f.fin) {
        out = std::move(message);
        return true;
      }
    }
  }

 private:
  bool fail() {
    if (curl_) {
      curl_easy_cleanup(curl_);
      curl_ = nullptr;
    }
    buf_.clear();
    return false;
  }

  curl_socket_t sock() const {
    curl_socket_t s = CURL_SOCKET_BAD;
    curl_easy_getinfo(curl_, CURLINFO_ACTIVESOCKET, &s);
    return s;
  }

  bool wait(short events, long ms) const {
    pollfd p{static_cast<int>(sock()), events, 0};
    return ::poll(&p, 1, static_cast<int>(ms < 0 ? 0 : ms)) > 0;
  }

  bool send_raw(const std::string& data, long timeout_ms, std::string& error) {
    if (!curl_) return false;
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
    size_t off = 0;
    while (off < data.size()) {
      size_t n = 0;
      const CURLcode rc = curl_easy_send(curl_, data.data() + off, data.size() - off, &n);
      if (rc == CURLE_AGAIN) {
        const long left = static_cast<long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count());
        if (left <= 0 || !wait(POLLOUT, left)) {
          error = "Timed out";
          return false;
        }
        continue;
      }
      if (rc != CURLE_OK) {
        error = curl_easy_strerror(rc);
        return false;
      }
      off += n;
    }
    return true;
  }

  // Appends what is there to buf_, waiting until the deadline for at least one byte.
  bool read_some(Clock::time_point deadline, std::string& error) {
    char tmp[16384];
    for (;;) {
      size_t n = 0;
      const CURLcode rc = curl_easy_recv(curl_, tmp, sizeof(tmp), &n);
      if (rc == CURLE_OK) {
        if (n == 0) {
          error = "Connection closed";
          return false;
        }
        buf_.append(tmp, n);
        return true;
      }
      if (rc != CURLE_AGAIN) {
        error = curl_easy_strerror(rc);
        return false;
      }
      const long left = static_cast<long>(
          std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count());
      if (left <= 0) {
        error = "Timed out";
        return false;
      }
      wait(POLLIN, left);
    }
  }

  CURL* curl_ = nullptr;
  std::string buf_;
  std::mt19937 rng_;
};

}  // namespace

std::unique_ptr<WebSocket> make_curl_websocket() { return std::make_unique<CurlWebSocket>(); }

}  // namespace labdash
