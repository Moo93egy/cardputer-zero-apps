// What the app and its player process say to each other: one JSON object per message over a SOCK_SEQPACKET pair, and the
// pictures for the small screen in shared memory.
#pragma once

#include <sys/socket.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>

#include "video/app.h"

namespace APP_NAMESPACE::player {

using json = nlohmann::json;

// Three pictures in turn, RGB565 without gaps. The writer never touches the newest one or the one being read.
struct Pictures {
  static constexpr size_t kRoom = 320 * 240 * 2;
  std::atomic<uint32_t> newest;   // number of the picture * 4 + its place; 0: none yet
  std::atomic<uint32_t> reading;  // place + 1; 0: none
  uint8_t pixels[3][kRoom];
};

// False: the other side is gone or takes nothing any more. Never waits.
inline bool tell(int socket, const json& j) {
  const std::string text = j.dump(-1, ' ', false, json::error_handler_t::replace);
  ssize_t n;
  while ((n = send(socket, text.data(), text.size(), MSG_NOSIGNAL | MSG_DONTWAIT)) < 0 && errno == EINTR) {}
  return n == static_cast<ssize_t>(text.size());
}

enum class Heard { Something, Nothing, Gone };
inline Heard hear(int socket, json& j) {
  static thread_local std::string text(1 << 19, '\0');
  ssize_t n;
  while ((n = recv(socket, text.data(), text.size(), MSG_DONTWAIT)) < 0 && errno == EINTR) {}
  if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return Heard::Nothing;
  if (n <= 0) return Heard::Gone;
  j = json::parse(text.data(), text.data() + n, nullptr, false);
  return Heard::Something;
}

}  // namespace APP_NAMESPACE::player
