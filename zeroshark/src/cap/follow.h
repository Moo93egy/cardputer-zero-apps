#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "cap/packets.h"

namespace zeroshark::cap {

// Wireshark's "Follow TCP/UDP stream": the payloads of one conversation, in order, both ways.
struct StreamChunk {
  bool from_client = true;  // client: the side that sent the first packet of the conversation
  uint64_t first_packet = 0;
  std::vector<uint8_t> bytes;
  uint32_t missing = 0;     // > 0: a gap (bytes never captured) instead of data
};

struct Stream {
  Proto l4 = Proto::Unknown;             // Tcp or Udp
  std::string client, server;            // addresses
  uint16_t client_port = 0, server_port = 0;
  std::vector<StreamChunk> chunks;
  uint64_t client_bytes = 0, server_bytes = 0;
  size_t packets = 0;
  size_t retransmissions = 0;            // TCP segments seen twice (left out)
  bool truncated = false;                // stopped at the size limit
  std::string filter;                    // display filter that shows only this conversation
  std::string title() const;             // "TCP 10.0.0.1:50123 <-> 10.0.0.2:502"
};

// Builds the stream that `p` belongs to from the packets kept in memory. Returns false (and why)
// when `p` is not part of a TCP or UDP conversation.
bool follow_stream(const PacketStore& store, int linktype, const Packet& p, Stream& out, std::string& why,
                   size_t max_bytes = 512 * 1024);

}  // namespace zeroshark::cap
