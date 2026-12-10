#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace labdash {

// A small WebSocket client: text messages only, which is all TrueNAS (JSON-RPC 2.0) and the Home
// Assistant websocket API use. Not thread safe; one widget thread or one setup flow owns it.
class WebSocket {
 public:
  virtual ~WebSocket() = default;
  // url: ws://, wss://, http:// or https:// (the last two are read as ws and wss).
  virtual bool open(const std::string& url, bool verify_tls, long timeout_ms, std::string& error) = 0;
  virtual bool send_text(const std::string& text, std::string& error) = 0;
  // Waits up to timeout_ms for the next whole text message. Answers pings on the way.
  virtual bool recv_text(std::string& out, long timeout_ms, std::string& error) = 0;
  virtual bool is_open() const = 0;
  virtual void close() = 0;
};

// libcurl does the TCP and TLS part (CONNECT_ONLY), so the same TLS settings apply as for HTTP and
// no libcurl websocket support is needed.
std::unique_ptr<WebSocket> make_curl_websocket();

// Frame helpers, exposed for the unit tests.
namespace ws {

enum Opcode : uint8_t { kCont = 0, kText = 1, kBinary = 2, kClose = 8, kPing = 9, kPong = 10 };

struct Frame {
  bool fin = true;
  uint8_t opcode = kText;
  std::string payload;
};

// A client frame (always masked, as RFC 6455 requires).
std::string encode(uint8_t opcode, const std::string& payload, uint32_t mask_key);
// Reads one frame from the start of buf. Returns the bytes used, 0 when buf holds only part of a
// frame, or -1 when the frame is invalid or too big.
long decode(const std::string& buf, Frame& out);

// Splits ws[s]://host[:port]/path. Returns false for any other scheme.
struct Url {
  bool tls = false;
  std::string host;  // without brackets for IPv6
  int port = 0;
  std::string path;  // starts with '/'
  std::string host_header;  // host[:port] as sent in Host:
};
bool parse_url(const std::string& url, Url& out);

}  // namespace ws
}  // namespace labdash
