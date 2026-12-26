#include "net/dns.h"

#include <arpa/inet.h>
#include <net/if.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <random>

#include "net/url.h"

namespace portalpass::net {
namespace {
long long now_s() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
constexpr int kTimeoutMs = 2000;
}  // namespace

bool bind_to_interface(int fd, const std::string& interface) {
  if (interface.empty()) return true;
  return ::setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, interface.c_str(), static_cast<socklen_t>(interface.size())) == 0;
}

namespace dns {

std::string query(uint16_t id, const std::string& host) {
  std::string p;
  auto u16 = [&p](unsigned v) {
    p += static_cast<char>(v >> 8);
    p += static_cast<char>(v & 255);
  };
  u16(id);
  u16(0x0100);  // recursion desired
  u16(1);
  u16(0);
  u16(0);
  u16(0);
  size_t pos = 0;
  while (pos < host.size()) {
    size_t dot = host.find('.', pos);
    if (dot == std::string::npos) dot = host.size();
    const size_t n = dot - pos;
    if (n == 0 || n > 63) return "";
    p += static_cast<char>(n);
    p += host.substr(pos, n);
    pos = dot + 1;
  }
  p += '\0';
  u16(1);  // A
  u16(1);  // IN
  return p;
}

int parse(const std::string& s, uint16_t id, std::string& ip, int& rcode) {
  auto at = [&s](size_t i) { return static_cast<unsigned>(static_cast<unsigned char>(s[i])); };
  if (s.size() < 12 || (at(0) << 8 | at(1)) != id || !(at(2) & 0x80)) return -1;
  rcode = static_cast<int>(at(3) & 15);
  unsigned questions = at(4) << 8 | at(5), answers = at(6) << 8 | at(7);
  size_t i = 12;
  auto skip_name = [&]() {
    while (i < s.size()) {
      const unsigned n = at(i);
      if (n == 0) return ++i, true;
      if (n >= 0xC0) return i += 2, true;
      i += n + 1;
    }
    return false;
  };
  while (questions--) {
    if (!skip_name()) return 0;
    i += 4;
  }
  while (answers--) {
    if (!skip_name() || i + 10 > s.size()) return 0;
    const unsigned type = at(i) << 8 | at(i + 1), len = at(i + 8) << 8 | at(i + 9);
    i += 10;
    if (i + len > s.size()) return 0;
    if (type == 1 && len == 4) {
      ip = std::to_string(at(i)) + "." + std::to_string(at(i + 1)) + "." + std::to_string(at(i + 2)) + "." + std::to_string(at(i + 3));
      return 1;
    }
    i += len;
  }
  return 0;
}

}  // namespace dns

void Dns::configure(std::vector<std::string> servers, std::string interface) {
  std::lock_guard<std::mutex> lock(mutex_);
  servers_ = std::move(servers);
  interface_ = std::move(interface);
  cache_.clear();
}

void Dns::forget() {
  std::lock_guard<std::mutex> lock(mutex_);
  cache_.clear();
}

Dns::Answer Dns::lookup(const std::string& host) {
  Answer a;
  if (is_ipv4(host)) {
    a.ip = host;
    return a;
  }
  if (host == "localhost") {
    a.error = "refers to this device";
    return a;
  }
  std::vector<std::string> servers;
  std::string interface;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = cache_.find(host);
    if (it != cache_.end() && it->second.second > now_s()) {
      a.ip = it->second.first;
      return a;
    }
    servers = servers_;
    interface = interface_;
  }
  if (servers.empty()) {
    a.error = "the network gave no name server";
    return a;
  }
  static thread_local std::mt19937 rng{std::random_device{}()};
  const auto id = static_cast<uint16_t>(rng());
  const std::string q = dns::query(id, host);
  if (q.empty()) {
    a.error = "not a valid name";
    return a;
  }
  a.error = "no answer from the name server";
  for (int round = 0; round < 2; ++round) {
    for (const auto& server : servers) {
      sockaddr_in to{};
      to.sin_family = AF_INET;
      to.sin_port = htons(53);
      if (inet_pton(AF_INET, server.c_str(), &to.sin_addr) != 1) continue;
      const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
      if (fd < 0) continue;
      bind_to_interface(fd, interface);
      std::string ip;
      int rcode = 0, got = -1;
      if (::connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof(to)) == 0 && ::send(fd, q.data(), q.size(), MSG_NOSIGNAL) > 0) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(kTimeoutMs);
        while (got < 0) {
          const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()).count();
          pollfd p{fd, POLLIN, 0};
          if (left <= 0 || ::poll(&p, 1, static_cast<int>(left)) <= 0) break;
          char buf[1500];
          const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
          if (n <= 0) break;
          got = dns::parse(std::string(buf, static_cast<size_t>(n)), id, ip, rcode);
        }
      }
      ::close(fd);
      if (got < 0) continue;
      a.server = server;
      if (got == 1) {
        a.ip = ip;
        a.error.clear();
        std::lock_guard<std::mutex> lock(mutex_);
        cache_[host] = {ip, now_s() + 30};
        return a;
      }
      a.error = rcode == 3 ? "no such name" : rcode == 0 ? "the name has no IPv4 address" : "the name server refused (code " + std::to_string(rcode) + ")";
    }
    if (!a.server.empty()) break;  // it answered; asking again changes nothing
  }
  return a;
}

}  // namespace portalpass::net
