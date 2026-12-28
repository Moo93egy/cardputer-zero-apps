#include "box/clock.h"

#include <sys/epoll.h>

#include <algorithm>
#include <ctime>

#include "net/sock.h"

namespace sitebox {
using namespace net;
namespace {
constexpr int64_t kNtpToUnix = 2208988800LL;
constexpr int64_t kOldest = 1767225600;  // 2026-01-01: a clock before this was never set
void put64(std::string& s, uint64_t v) { put32(s, static_cast<uint32_t>(v >> 32)), put32(s, static_cast<uint32_t>(v)); }
}  // namespace

uint64_t ntp_now() {
  timespec t{};
  clock_gettime(CLOCK_REALTIME, &t);
  return static_cast<uint64_t>(t.tv_sec + kNtpToUnix) << 32 | ((static_cast<uint64_t>(t.tv_nsec) << 32) / 1000000000u);
}

bool TimeServer::start(const std::string& iface, std::string& error) {
  if (io_ && iface == iface_) return true;
  stop();
  const int fd = open_udp(iface, 0, 123, error);
  if (fd < 0) return false;
  iface_ = iface;
  io_ = loop_.add(fd, EPOLLIN, [this](uint32_t) {
    Packet p;
    for (int i = 0; i < 64 && receive(loop_.fd(io_), p); ++i) {
      const std::string a = answer(p.data, p.from, ntp_now(), 0);
      if (!a.empty()) send_to(loop_.fd(io_), a, p.from, p.from_port, p.local);
    }
  });
  return io_ != 0;
}

void TimeServer::stop() {
  if (io_) loop_.remove(io_), io_ = 0;
}

Quality TimeServer::quality() const {
  const int64_t now = env_.unix_time(), checked = env_.clock().checked;
  if (now < kOldest) return {"wrong", 0};
  if (checked && checked >= by_hand_) return {"internet", std::min(checked, now)};
  if (by_hand_) return {"hand", by_hand_};
  return {"unknown", 0};
}

std::string TimeServer::answer(const std::string& q, uint32_t from, uint64_t received, uint64_t now) {
  if (q.size() < 48) return "";
  const auto* d = reinterpret_cast<const uint8_t*>(q.data());
  const int version = d[0] >> 3 & 7, mode = d[0] & 7;
  if (version < 1 || version > 4 || (mode != 3 && mode != 1)) return "";
  const Quality how = quality();
  if (askers_.size() < 500 || askers_.count(from)) {
    Asker& a = askers_[from];
    a.last = env_.unix_time(), ++a.count, a.set = how.source != "wrong";
  }
  const int64_t unix_now = env_.unix_time(), age = how.since ? std::max<int64_t>(unix_now - how.since, 0) : 0;
  const bool good = how.source == "internet" && age < 86400;
  std::string r;
  // A clock that is plainly wrong is marked "not synchronised", which devices ignore.
  const bool wrong = how.source == "wrong";
  r += static_cast<char>((wrong ? 3 << 6 : 0) | version << 3 | (mode == 1 ? 2 : 4));
  r += static_cast<char>(wrong ? 16 : good ? 5 : 10);  // stratum: how far from a real reference
  r += q[2];                                           // poll
  r += static_cast<char>(-20);                         // precision
  put32(r, 0);                                         // root delay
  // A crystal drifts about 50 millionths. More than a second would make some programs refuse the answer.
  put32(r, static_cast<uint32_t>(std::min(1.0, 0.01 + (good ? 5e-5 * static_cast<double>(age) : 1.0)) * 65536));
  r += wrong ? "INIT" : std::string("\x7F\x7F\x01\x01", 4);  // 127.127.1.1: a local clock
  put64(r, static_cast<uint64_t>((how.since ? how.since : unix_now) + kNtpToUnix) << 32);
  r += q.substr(40, 8);
  put64(r, received);
  put64(r, now ? now : ntp_now());
  return r;
}

nlohmann::json TimeServer::askers() const {
  nlohmann::json out = nlohmann::json::array();
  for (const auto& [ip, a] : askers_) out.push_back({{"ip", ip_to_text(ip)}, {"last", a.last}, {"count", a.count}, {"set", a.set}});
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a["last"] > b["last"]; });
  return out;
}

}  // namespace sitebox
