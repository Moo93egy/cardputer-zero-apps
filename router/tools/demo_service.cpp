// The demo's made-up ports behind a socket, as the real service has it: for tools/page-demo.py, which shows the web page.
// Only in the desktop build. Usage: zerorouter-demo <socket>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <chrono>
#include <cstring>

#include "platform/platform.h"
#include "ui/link.h"

namespace zerorouter::platform {
uint32_t tick_ms() {
  static const auto start = std::chrono::steady_clock::now();
  return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}
}  // namespace zerorouter::platform

int main(int argc, char** argv) {
  sockaddr_un a{};
  a.sun_family = AF_UNIX;
  if (argc < 2 || std::strlen(argv[1]) >= sizeof(a.sun_path)) return 2;
  std::strcpy(a.sun_path, argv[1]);
  const int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  unlink(argv[1]);
  if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0 || listen(s, 16) != 0) return 1;
  const auto demo = zerorouter::ui::make_demo_link();
  for (;;) {
    const int c = accept(s, nullptr, nullptr);
    std::string in;
    char b[16384];
    for (ssize_t n; in.find('\n') == std::string::npos && (n = read(c, b, sizeof(b))) > 0;) in.append(b, static_cast<size_t>(n));
    const std::string out = demo->call(nlohmann::json::parse(in, nullptr, false)).dump() + "\n";
    if (write(c, out.data(), out.size()) < 0) std::perror("write");
    close(c);
  }
}
