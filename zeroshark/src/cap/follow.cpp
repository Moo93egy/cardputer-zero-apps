#include "cap/follow.h"

#include <algorithm>

namespace zeroshark::cap {

std::string Stream::title() const {
  const bool v6 = client.find(':') != std::string::npos;
  const auto ep = [v6](const std::string& a, uint16_t port) {
    return (v6 ? "[" + a + "]" : a) + ":" + std::to_string(port);
  };
  return std::string(l4 == Proto::Tcp ? "TCP " : "UDP ") + ep(client, client_port) + " \xE2\x86\x94 " + ep(server, server_port);
}

namespace {

struct Side {
  bool started = false;
  uint32_t next = 0;  // next expected sequence number
};

void append(Stream& s, bool from_client, uint64_t number, const uint8_t* p, size_t n, size_t max_bytes) {
  if (n == 0) return;
  const size_t total = static_cast<size_t>(s.client_bytes + s.server_bytes);
  if (total >= max_bytes) {
    s.truncated = true;
    return;
  }
  if (total + n > max_bytes) {
    n = max_bytes - total;
    s.truncated = true;
  }
  if (!s.chunks.empty() && s.chunks.back().from_client == from_client && s.chunks.back().missing == 0) {
    s.chunks.back().bytes.insert(s.chunks.back().bytes.end(), p, p + n);
  } else {
    StreamChunk c;
    c.from_client = from_client;
    c.first_packet = number;
    c.bytes.assign(p, p + n);
    s.chunks.push_back(std::move(c));
  }
  (from_client ? s.client_bytes : s.server_bytes) += n;
}

}  // namespace

bool follow_stream(const PacketStore& store, int linktype, const Packet& p, Stream& out, std::string& why,
                   size_t max_bytes) {
  out = Stream{};
  const Dissection d0 = dissect(p.data.data(), p.data.size(), p.len, linktype, false);
  if ((d0.l4 != Proto::Tcp && d0.l4 != Proto::Udp) || d0.net_src.empty()) {
    why = "Follow works on TCP and UDP conversations; this packet is " + std::string(proto_name(d0.top));
    return false;
  }
  out.l4 = d0.l4;
  // The client is whoever sent the first packet of the conversation that is still in memory.
  bool have_first = false;
  Side sides[2];
  for (size_t i = 0; i < store.size(); ++i) {
    const Packet& q = store.at(i);
    const Dissection d = q.number == p.number ? d0 : dissect(q.data.data(), q.data.size(), q.len, linktype, false);
    if (d.l4 != d0.l4) continue;
    const bool same = d.net_src == d0.net_src && d.net_dst == d0.net_dst && d.sport == d0.sport && d.dport == d0.dport;
    const bool rev = d.net_src == d0.net_dst && d.net_dst == d0.net_src && d.sport == d0.dport && d.dport == d0.sport;
    if (!same && !rev) continue;
    if (!have_first) {
      have_first = true;
      out.client = d.net_src;
      out.server = d.net_dst;
      out.client_port = d.sport;
      out.server_port = d.dport;
    }
    ++out.packets;
    const bool from_client = d.net_src == out.client && d.sport == out.client_port;
    const uint8_t* pl = q.data.data() + std::min<size_t>(d.payload_off, q.data.size());
    size_t n = std::min<size_t>(d.payload_len, q.data.size() - std::min<size_t>(d.payload_off, q.data.size()));
    if (d.l4 == Proto::Udp) {
      append(out, from_client, q.number, pl, n, max_bytes);
      continue;
    }
    Side& sd = sides[from_client ? 0 : 1];
    uint32_t seq = d.tcp_seq;
    if (d.tcp_syn) {
      sd.started = true;
      sd.next = seq + 1;
      if (n == 0) continue;
      ++seq;
    }
    if (n == 0) continue;
    if (!sd.started) {
      sd.started = true;
      sd.next = seq;
    }
    const int32_t ahead = static_cast<int32_t>(seq - sd.next);
    if (ahead < 0) {
      const uint32_t old = static_cast<uint32_t>(-static_cast<int64_t>(ahead));
      if (old >= n) {  // all of it was seen already
        ++out.retransmissions;
        continue;
      }
      pl += old;
      n -= old;
      seq = sd.next;
    } else if (ahead > 0) {
      StreamChunk gap;
      gap.from_client = from_client;
      gap.first_packet = q.number;
      gap.missing = static_cast<uint32_t>(ahead);
      out.chunks.push_back(std::move(gap));
    }
    append(out, from_client, q.number, pl, n, max_bytes);
    sd.next = seq + static_cast<uint32_t>(n);
  }
  const bool v6 = out.client.find(':') != std::string::npos;
  const std::string ip = v6 ? "ipv6" : "ip", l4 = out.l4 == Proto::Tcp ? "tcp" : "udp";
  const auto one = [&](const std::string& a, uint16_t ap, const std::string& b, uint16_t bp) {
    return ip + ".src==" + a + " && " + l4 + ".srcport==" + std::to_string(ap) + " && " + ip + ".dst==" + b + " && " + l4 +
           ".dstport==" + std::to_string(bp);
  };
  out.filter = "(" + one(out.client, out.client_port, out.server, out.server_port) + ") || (" +
               one(out.server, out.server_port, out.client, out.client_port) + ")";
  return true;
}

}  // namespace zeroshark::cap
