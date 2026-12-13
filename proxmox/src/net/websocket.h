#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "net/http.h"

namespace proxzero::net {

// A small WebSocket client (RFC 6455) for the Proxmox console proxies (vncwebsocket). libcurl does
// TCP and TLS (CONNECT_ONLY), so the same certificate pinning applies as for the API.
// Not thread safe: one thread owns it.
class WebSocket {
 public:
  virtual ~WebSocket() = default;
  struct Options {
    std::vector<std::pair<std::string, std::string>> headers;  // Cookie, Authorization, ...
    std::string protocol;  // Sec-WebSocket-Protocol ("binary" for Proxmox)
    TlsPolicy tls;
    long timeout_ms = 8000;
  };
  // url: wss://, ws://, https:// or http://
  virtual bool open(const std::string& url, const Options& options, std::string& error) = 0;
  virtual bool send(uint8_t opcode, const std::string& payload, std::string& error) = 0;
  // Waits up to timeout_ms for the next whole message. Returns 1 with a message, 0 on timeout,
  // -1 when the connection is gone (error says why). Answers pings on the way.
  virtual int recv(std::string& out, long timeout_ms, std::string& error) = 0;
  virtual bool is_open() const = 0;
  virtual void close() = 0;
};

std::unique_ptr<WebSocket> make_websocket();

namespace ws {

enum Opcode : uint8_t { kCont = 0, kText = 1, kBinary = 2, kClose = 8, kPing = 9, kPong = 10 };

struct Frame {
  bool fin = true;
  uint8_t opcode = kText;
  std::string payload;
};

// A client frame (always masked, as RFC 6455 requires).
std::string encode(uint8_t opcode, const std::string& payload, uint32_t mask_key);
// Reads one frame from buf at offset `at`. Returns the bytes used, 0 when buf holds only part of a
// frame, or -1 when the frame is invalid or too big.
long decode(const std::string& buf, size_t at, Frame& out);

struct Url {
  bool tls = false;
  std::string host;
  int port = 0;
  std::string path;         // starts with '/'
  std::string host_header;  // host[:port] as sent in Host:
};
bool parse_url(const std::string& url, Url& out);

}  // namespace ws
}  // namespace proxzero::net
