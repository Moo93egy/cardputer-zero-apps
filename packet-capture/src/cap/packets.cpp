#include "cap/packets.h"

#include <algorithm>
#include <cstdio>

namespace packetzero::cap {

Packet make_packet(uint64_t number, int64_t ts_us, const uint8_t* data, uint32_t caplen, uint32_t len, int linktype,
                   Dissection* decoded) {
  Packet p;
  p.number = number;
  p.ts_us = ts_us;
  p.len = len;
  p.data.assign(data, data + caplen);
  Dissection d = dissect(data, caplen, len, linktype, false);
  p.src = d.src;
  p.dst = d.dst;
  p.info = d.info;
  p.top = d.top;
  const Coloring c = coloring(d);
  p.bg = c.bg;
  p.fg = c.fg;
  if (decoded) *decoded = std::move(d);
  return p;
}

void Stats::add(const Dissection& d, uint32_t len, int64_t ts_us) {
  ++total_.packets;
  total_.bytes += len;
  if (!first_us_ || ts_us < first_us_) first_us_ = ts_us;
  last_us_ = std::max(last_us_, ts_us);
  std::string path;
  for (Proto p : d.stack) {
    if (p == Proto::Frame) continue;
    if (!path.empty()) path += '/';
    path += proto_name(p);
    Counter& c = hierarchy_[path];
    ++c.packets;
    c.bytes += len;
  }
  const std::string& a = d.net_src.empty() ? d.src : d.net_src;
  const std::string& b = d.net_dst.empty() ? d.dst : d.net_dst;
  if (!a.empty()) {
    Counter& c = endpoints_[a];
    ++c.packets;
    c.bytes += len;
  }
  if (!b.empty() && b != a) {
    Counter& c = endpoints_[b];
    ++c.packets;
    c.bytes += len;
  }
  if (!a.empty() && !b.empty()) {
    const std::string key = a < b ? a + "  \xE2\x86\x94  " + b : b + "  \xE2\x86\x94  " + a;
    Counter& c = conversations_[key];
    ++c.packets;
    c.bytes += len;
  }
  const int64_t sec = ts_us / 1000000;
  if (!seconds_.empty() && seconds_.back().first == sec) {
    ++seconds_.back().second;
  } else if (seconds_.empty() || sec > seconds_.back().first) {
    seconds_.emplace_back(sec, 1);
    while (seconds_.size() > 240) seconds_.pop_front();
  } else {
    // Out of order (a file): add to its second when we still have it.
    for (auto& s : seconds_)
      if (s.first == sec) ++s.second;
  }
}

std::vector<uint32_t> Stats::rate(int64_t now_us) const {
  std::vector<uint32_t> out(120, 0);
  const int64_t now = now_us / 1000000;
  for (const auto& [sec, n] : seconds_) {
    const int64_t age = now - sec;
    if (age >= 0 && age < 120) out[static_cast<size_t>(119 - age)] += n;
  }
  return out;
}

void PacketStore::set_limit(size_t limit) {
  limit_ = std::max<size_t>(limit, 100);
  while (packets_.size() > limit_) {
    bytes_ -= packets_.front().data.size() + sizeof(Packet);
    packets_.pop_front();
    ++dropped_;
  }
}

void PacketStore::clear() {
  packets_.clear();
  dropped_ = 0;
  bytes_ = 0;
}

void PacketStore::add(Packet p) {
  bytes_ += p.data.size() + sizeof(Packet);
  packets_.push_back(std::move(p));
  if (packets_.size() > limit_) {
    bytes_ -= packets_.front().data.size() + sizeof(Packet);
    packets_.pop_front();
    ++dropped_;
  }
}

long PacketStore::index_of(uint64_t number) const {
  if (packets_.empty()) return -1;
  const uint64_t first = packets_.front().number;
  if (number < first) return -1;
  // Numbers are consecutive within one capture.
  const uint64_t i = number - first;
  if (i < packets_.size() && packets_[i].number == number) return static_cast<long>(i);
  auto it = std::lower_bound(packets_.begin(), packets_.end(), number,
                             [](const Packet& p, uint64_t n) { return p.number < n; });
  if (it != packets_.end() && it->number == number) return static_cast<long>(it - packets_.begin());
  return -1;
}

std::string human_bytes(uint64_t b) {
  char buf[32];
  if (b < 1024) snprintf(buf, sizeof buf, "%llu B", static_cast<unsigned long long>(b));
  else if (b < 1024ull * 1024) snprintf(buf, sizeof buf, "%.1f kB", b / 1024.0);
  else if (b < 1024ull * 1024 * 1024) snprintf(buf, sizeof buf, "%.1f MB", b / (1024.0 * 1024));
  else snprintf(buf, sizeof buf, "%.2f GB", b / (1024.0 * 1024 * 1024));
  return buf;
}

std::string human_count(uint64_t n) {
  std::string s = std::to_string(n);
  for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), " ");
  return s;
}

}  // namespace packetzero::cap
