#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "cap/dissect.h"

namespace packetzero::cap {

// One captured frame and its packet-list columns (decoded once, when it arrives).
struct Packet {
  uint64_t number = 0;  // 1-based, like Wireshark's "No."
  int64_t ts_us = 0;    // capture time, microseconds since the epoch
  uint32_t len = 0;     // length on the wire
  std::vector<uint8_t> data;  // the captured bytes (caplen = data.size())
  std::string src, dst, info;
  Proto top = Proto::Unknown;
  uint32_t bg = 0xFFFFFF, fg = 0x12272E;  // colouring rule
};

// Decodes the packet-list columns. `decoded` (optional) gets the whole summary, for the statistics.
Packet make_packet(uint64_t number, int64_t ts_us, const uint8_t* data, uint32_t caplen, uint32_t len, int linktype,
                   Dissection* decoded = nullptr);

struct Counter {
  uint64_t packets = 0;
  uint64_t bytes = 0;
};

// Statistics > Protocol Hierarchy, Endpoints, Conversations, I/O graph, over every packet captured
// (also the ones no longer kept in memory).
class Stats {
 public:
  void add(const Dissection& d, uint32_t len, int64_t ts_us);
  void clear() { *this = Stats(); }

  uint64_t packets() const { return total_.packets; }
  uint64_t bytes() const { return total_.bytes; }
  int64_t first_us() const { return first_us_; }
  int64_t last_us() const { return last_us_; }
  // "Ethernet/IPv4/TCP/TLS" -> count (every prefix is counted too, as in Wireshark's tree).
  const std::map<std::string, Counter>& hierarchy() const { return hierarchy_; }
  const std::unordered_map<std::string, Counter>& endpoints() const { return endpoints_; }
  // "a <-> b" (sorted so both directions are one conversation) -> count.
  const std::unordered_map<std::string, Counter>& conversations() const { return conversations_; }
  // Packets per second for the last 120 seconds, oldest first (the last entry is the current second).
  std::vector<uint32_t> rate(int64_t now_us) const;

 private:
  Counter total_;
  int64_t first_us_ = 0, last_us_ = 0;
  std::map<std::string, Counter> hierarchy_;
  std::unordered_map<std::string, Counter> endpoints_;
  std::unordered_map<std::string, Counter> conversations_;
  std::deque<std::pair<int64_t, uint32_t>> seconds_;  // (second, packets)
};

// The packets kept in memory: the newest `limit`. Packet numbers keep counting when old ones go.
class PacketStore {
 public:
  explicit PacketStore(size_t limit = 50000) : limit_(limit) {}
  void set_limit(size_t limit);
  void clear();
  void add(Packet p);
  size_t size() const { return packets_.size(); }
  bool empty() const { return packets_.empty(); }
  const Packet& at(size_t i) const { return packets_[i]; }
  // Index of packet number `n`, or -1 when it is not kept.
  long index_of(uint64_t number) const;
  uint64_t dropped() const { return dropped_; }  // removed to stay under the limit
  size_t memory_bytes() const { return bytes_; }

 private:
  std::deque<Packet> packets_;
  size_t limit_;
  uint64_t dropped_ = 0;
  size_t bytes_ = 0;
};

std::string human_bytes(uint64_t b);       // "1.4 MB"
std::string human_count(uint64_t n);       // "12 345"

}  // namespace packetzero::cap
