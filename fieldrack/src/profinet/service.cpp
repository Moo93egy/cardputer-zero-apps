#include "profinet/service.h"

#include <arpa/inet.h>
#include <linux/if_packet.h>
#include <net/ethernet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <set>

#include "profinet/engines.h"
#include "profinet/runtime.h"

namespace fieldrack::profinet {

using sim::ip_text;

namespace {

std::string trimmed(std::string s) {
  while (!s.empty() && (s.back() == ' ' || s.back() == 0)) s.pop_back();
  for (char& c : s) if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126) c = '?';
  return s;
}
std::string place(unsigned slot, unsigned subslot) { return "Slot " + std::to_string(slot) + (subslot > 1 ? "." + std::to_string(subslot) : ""); }

// Records may pad between blocks.
bool next(Reader& r, Block& b) {
  for (int i = 0; i < 4 && r.left(); ++i) {
    Reader here = r;
    if (next_block(here, b) && b.type) return r = here, true;
    if (*r.here()) break;
    r.skip(1);
  }
  return false;
}

const char* channel_error(unsigned t) {
  switch (t) {
    case 0x01: return "Short circuit";
    case 0x02: return "Voltage too low";
    case 0x03: return "Voltage too high";
    case 0x04: return "Overload";
    case 0x05: return "Too hot";
    case 0x06: return "Wire break";
    case 0x07: return "Above the upper limit";
    case 0x08: return "Below the lower limit";
    case 0x09: return "Error";
    case 0x0a: return "Simulation active";
    case 0x10: return "Wrong parameters";
    case 0x11: return "Power supply fault";
    case 0x12: return "Fuse blown";
    case 0x13: return "Communication fault";
    case 0x14: return "Ground fault";
    case 0x15: return "Reference point lost";
    case 0x16: return "Sampling error";
    case 0x17: return "Threshold warning";
    case 0x18: return "Output disabled";
    case 0x19: return "Safety event";
    case 0x1a: return "External fault";
    case 0x8000: return "No data transmission at the port";
    case 0x8001: return "Wrong neighbour at the port";
    case 0x8002: return "Media redundancy mismatch";
    case 0x8003: return "Sync mismatch";
    case 0x8007: return "Fibre optic mismatch";
    default: return nullptr;
  }
}

}  // namespace

// ---------- records ----------

bool parse_identity(const Bytes& record, Identity& id) {
  Reader r(record);
  Block b{0, 0, Reader(nullptr, 0)};
  if (!next(r, b)) return false;
  Reader& d = b.body;
  if (b.type == 0x0020) {
    id.vendor = d.u16();
    id.order = trimmed(d.text(20));
    id.serial = trimmed(d.text(16));
    id.hardware = d.u16();
    const char prefix = static_cast<char>(d.u8());
    const unsigned x = d.u8(), y = d.u8(), z = d.u8();
    id.software = trimmed(std::string(1, prefix)) + std::to_string(x) + "." + std::to_string(y) + "." + std::to_string(z);
    d.skip(8);
    id.supported = d.u16();
    return id.known = d.ok();
  }
  if (b.type == 0x0021) id.tag = trimmed(d.text(32)), id.location = trimmed(d.text(22));
  else if (b.type == 0x0022) id.date = trimmed(d.text(16));
  else if (b.type == 0x0023) id.description = trimmed(d.text(54));
  else return false;
  return d.ok();
}

bool parse_plugged(const Bytes& record, std::vector<Plugged>& out) {
  Reader r(record);
  Block b{0, 0, Reader(nullptr, 0)};
  if (!next(r, b) || b.type != 0x0013) return false;
  Reader& d = b.body;
  for (int apis = b.minor ? d.u16() : 1; apis > 0 && d.ok(); --apis) {
    if (b.minor) d.u32();
    for (int slots = d.u16(); slots > 0 && d.ok(); --slots) {
      Plugged p;
      p.slot = d.u16();
      p.module = d.u32();
      for (int subs = d.u16(); subs > 0 && d.ok(); --subs) {
        p.subslot = d.u16();
        p.submodule = d.u32();
        if (d.ok()) out.push_back(p);
      }
    }
  }
  return d.ok();
}

bool parse_ports(const Bytes& record, std::vector<Neighbour>& out) {
  Reader r(record);
  Block b{0, 0, Reader(nullptr, 0)};
  bool any = false;
  while (next(r, b)) {
    any = true;
    Reader d = b.body;
    if (b.type == 0x0400) {  // several blocks of one submodule in a wrapper
      d.skip(10);
      if (!d.ok()) return false;
      if (d.left()) parse_ports(d.bytes(d.left()), out);
      continue;
    }
    if (b.type != 0x020f) continue;
    d.u16();
    d.skip(4);
    Neighbour n;
    n.port = trimmed(d.text(d.u8()));
    const int peers = d.u8();
    // The padding counts from the start of the block, whose head has 6 bytes.
    const auto align = [&] { while (d.ok() && (d.pos() + 6) % 4 && d.left()) d.skip(1); };
    align();
    for (int i = 0; i < peers && d.ok(); ++i) {
      const std::string port = trimmed(d.text(d.u8())), chassis = trimmed(d.text(d.u8()));
      align();
      d.u32();
      net::Mac mac{};
      for (auto& x : mac) x = d.u8();
      align();
      if (i) n.station += ", ", n.peer_port += ", ";
      // Newer devices put "port.station" in the port's name.
      const size_t dot = port.find('.');
      n.peer_port += dot != std::string::npos && port.rfind("port-", 0) == 0 ? port.substr(0, dot) : port;
      n.station += dot != std::string::npos && port.rfind("port-", 0) == 0 ? port.substr(dot + 1) : chassis.empty() ? net::mac_text(mac) : chassis;
    }
    const uint16_t mau = d.u16();
    align();
    d.skip(8);
    d.u8();
    const uint8_t link = d.u8();
    if (!d.ok()) return false;
    n.state = link == 1 ? "link up" : link == 2 ? "no link" : "";
    if (link == 1) n.state += mau == 0x0010 ? ", 100 Mb/s" : mau == 0x001e ? ", 1 Gb/s" : mau == 0x000b ? ", 10 Mb/s" : "";
    out.push_back(std::move(n));
  }
  return any;
}

bool parse_problems(const Bytes& record, std::vector<std::string>& out) {
  Reader r(record);
  Block b{0, 0, Reader(nullptr, 0)};
  while (next(r, b)) {
    Reader& d = b.body;
    if (b.type != 0x0010) continue;
    if (b.minor) d.u32();  // API
    const unsigned slot = d.u16(), sub = d.u16();
    d.u16();
    d.u16();
    const unsigned usi = d.u16();
    if (!d.ok()) return false;
    if (usi < 0x8000) {
      out.push_back(place(slot, sub) + ": maker's own message " + std::to_string(usi));
      continue;
    }
    if (usi != 0x8000 && usi != 0x8002 && usi != 0x8003) continue;
    while (d.left() >= 6) {
      const unsigned channel = d.u16(), props = d.u16(), type = d.u16();
      std::string t = place(slot, sub);
      if (channel < 0x8000) t += ", channel " + std::to_string(channel);
      const char* name = channel_error(type);
      t += std::string(": ") + (name ? name : "error " + std::to_string(type));
      if (usi != 0x8000) {
        const unsigned ext = d.u16();
        const uint32_t value = d.u32();
        t += " (detail " + std::to_string(ext) + (value ? ", " + std::to_string(value) : "") + ")";
      }
      if (usi == 0x8003) d.u32();
      if (!d.ok()) return false;
      const unsigned kind = props >> 9 & 3, state = props >> 11 & 3;
      if (kind == 1) t += ", maintenance required";
      if (kind == 2) t += ", maintenance demanded";
      if (state != 2) out.push_back(t);  // 2: gone again
    }
  }
  return r.left() == 0;
}

bool parse_log(const Bytes& record, std::vector<std::string>& out) {
  Reader r(record);
  Block b{0, 0, Reader(nullptr, 0)};
  if (!next(r, b) || b.type != 0x0019) return false;
  Reader& d = b.body;
  const auto time = [&] { const uint64_t high = d.u32(); return high << 32 | d.u32(); };
  const uint64_t now = time();
  for (int n = d.u16(); n > 0 && d.ok(); --n) {
    const uint64_t at = time();
    d.skip(16);
    const uint32_t status = d.u32(), detail = d.u32();
    if (!d.ok()) return false;
    // The time counts in units the maker chooses: only the order is certain.
    std::string t = status ? status_text(status) : "Event";
    if (detail) t += ", detail " + std::to_string(detail);
    if (at == now) t += " (now)";
    out.push_back(t);
  }
  return d.ok();
}

bool parse_inputs(const Bytes& record, Bytes& data, bool& good) {
  Reader r(record);
  Block b{0, 0, Reader(nullptr, 0)};
  if (!next(r, b) || b.type != 0x0015) return false;
  b.body.skip(b.body.u8());
  const Bytes status = b.body.bytes(b.body.u8());
  data = b.body.bytes(b.body.u16());
  good = !status.empty() && status[0] & 0x80;
  return b.body.ok();
}

std::string hex_lines(const Bytes& data) {
  std::string out;
  for (size_t i = 0; i < data.size(); i += 8) {
    char b[8];
    snprintf(b, sizeof b, "%04zX  ", i & 0xffff);
    std::string line = b, readable;
    for (size_t k = i; k < i + 8; ++k) {
      if (k >= data.size()) {
        line += "   ";
        continue;
      }
      snprintf(b, sizeof b, "%02X ", data[k]);
      line += b;
      readable += data[k] >= 32 && data[k] < 127 ? static_cast<char>(data[k]) : '.';
    }
    out += line + " " + readable + "\n";
  }
  return out;
}

// ---------- the connection ----------

Visit::Visit(std::string iface, Station s) : iface_(net::resolve(iface)), s_(std::move(s)), activity_(random_uuid()), session_(static_cast<uint16_t>(now_us() | 1)) {}

Visit::~Visit() {
  release();
  if (fd_ >= 0) close(fd_);
}

bool Visit::reachable() const {
  net::Interface i;
  if (!s_.ip || !net::find(iface_, i)) return false;
  return std::any_of(i.addresses.begin(), i.addresses.end(), [&](const net::Address& a) {
    const uint32_t m = ~0u << (32 - a.prefix);
    return a.ip != s_.ip && (a.ip & m) == (s_.ip & m);
  });
}

uint32_t Visit::free_address() const {
  net::Interface i;
  if (!s_.ip || !s_.mask || !net::find(iface_, i)) return 0;
  const int fd = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, htons(ETH_P_ARP));
  if (fd < 0) return 0;
  sockaddr_ll a{};
  a.sll_family = AF_PACKET;
  a.sll_protocol = htons(ETH_P_ARP);
  a.sll_ifindex = i.index;
  uint32_t found = 0;
  const uint32_t net = s_.ip & s_.mask, last = net | ~s_.mask;
  if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) {
    // From the top of the network down: PLCs and devices usually sit at the bottom.
    int tries = 0;
    for (uint32_t ip = std::min(last - 1, net + 250); ip > net && tries < 20 && !found; --ip) {
      if (ip == s_.ip || ip == s_.gateway) continue;
      ++tries;
      Writer w;
      const Mac all{255, 255, 255, 255, 255, 255}, none{};
      w.bytes(all.data(), 6).bytes(i.mac.data(), 6).u16(ETH_P_ARP).u16(1).u16(0x0800).u8(6).u8(4).u16(1);
      w.bytes(i.mac.data(), 6).u32(0).bytes(none.data(), 6).u32(ip).zeros(18);  // a probe: it claims nothing
      bool taken = false;
      for (int k = 0; k < 2 && !taken; ++k) {
        if (::send(fd, w.b.data(), w.b.size(), 0) < 0) break;
        for (const int64_t end = now_us() + 250000; now_us() < end && !taken;) {
          pollfd p{fd, POLLIN, 0};
          if (poll(&p, 1, static_cast<int>((end - now_us()) / 1000) + 1) <= 0) break;
          uint8_t b[128];
          const ssize_t n = recv(fd, b, sizeof b, 0);
          if (n < 42) continue;
          Reader r(b + 28, 4);
          if (r.u32() == ip && memcmp(b + 22, i.mac.data(), 6) != 0) taken = true;
        }
      }
      if (!taken) found = ip;
    }
  }
  close(fd);
  return found;
}

std::string Visit::borrow(uint32_t ip) { return address_.add(iface_, ip, __builtin_popcount(s_.mask)); }

std::string Visit::open() {
  if (fd_ >= 0) return "";
  if (!s_.ip) return "The device has no IP address yet";
  if (!reachable()) return "The Zero has no address in the network of " + ip_text(s_.ip);
  fd_ = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd_ < 0) return strerror(errno);
  if (const std::string e = net::bind_to(fd_, iface_); !e.empty()) return close(fd_), fd_ = -1, e;
  return "";
}

std::string Visit::call(uint16_t op, const Bytes& blocks, uint32_t& status, Bytes& answer) {
  if (const std::string e = open(); !e.empty()) return e;
  Rpc q;
  q.flags = kIdempotent;
  q.object = object_uuid(1, s_.device, s_.vendor);
  q.interface = kDeviceInterface;
  q.activity = activity_;
  q.seq = seq_++;
  q.op = op;
  q.body = request_body(blocks, false, 32768);
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = htonl(s_.ip);
  to.sin_port = htons(kRpcPort);
  Reassembly join;
  for (int attempt = 0; attempt < (silent_ ? 1 : 3); ++attempt) {
    for (const auto& d : make_rpc_fragments(q))
      if (sendto(fd_, d.data(), d.size(), 0, reinterpret_cast<sockaddr*>(&to), sizeof to) < 0 && errno != ECONNREFUSED) return std::string("Sending failed: ") + strerror(errno);
    for (int64_t end = now_us() + 1500000; now_us() < end;) {
      pollfd p{fd_, POLLIN, 0};
      if (poll(&p, 1, static_cast<int>((end - now_us()) / 1000) + 1) <= 0) continue;
      uint8_t buf[2048];
      sockaddr_in from{};
      socklen_t len = sizeof from;
      const ssize_t n = recvfrom(fd_, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &len);
      if (n < 0 && errno == ECONNREFUSED) return "The device has no PROFINET service port";
      Rpc part, whole;
      if (n <= 0 || from.sin_addr.s_addr != to.sin_addr.s_addr || !parse_rpc(buf, static_cast<size_t>(n), part) || part.activity != q.activity || part.seq != q.seq) continue;
      silent_ = false;
      if (part.ptype == kWorking) {
        end = now_us() + 1500000;
        continue;
      }
      if (part.ptype == kFault || part.ptype == kRpcReject) return "The device refused the call";
      if (part.ptype != kResponse) continue;
      Bytes fack;
      const bool done = join.feed(part, whole, fack);
      if (!fack.empty()) sendto(fd_, fack.data(), fack.size(), 0, reinterpret_cast<sockaddr*>(&from), len);
      if (!done) continue;
      return parse_response_body(whole, status, answer) ? "" : "The device sent an answer that can't be read";
    }
  }
  silent_ = true;
  return "The device doesn't answer";
}

std::string Visit::read(uint16_t slot, uint16_t subslot, uint16_t index, Bytes& data) {
  data.clear();
  Record rec;
  rec.sequence = record_++;
  rec.slot = slot, rec.subslot = subslot, rec.index = index;
  rec.length = 16384;
  std::string error;
  uint32_t status = 0;
  Bytes answer;
  // Without a connection first; a device that wants one gets one.
  for (int with = connected_; with < 2; ++with) {
    if (with && !connected_)
      if (!connect().empty()) return error;
    if (with) rec.ar = ar_;
    Writer w;
    put_record(w, 0x0009, rec);
    status = 0;
    error = call(with ? kRead : kReadImplicit, w.b, status, answer);
    if (silent_) return error;
    if (error.empty() && status) error = status_text(status);
    if (error.empty()) break;
    if (status && (status >> 8 & 255) != 0xC0) return error;  // the record isn't there: a connection doesn't change that
  }
  if (!error.empty()) return error;
  Reader r(answer);
  Block b{0, 0, Reader(nullptr, 0)};
  Record got;
  if (!next_block(r, b) || b.type != 0x8009 || !get_record(b, got) || got.length > r.left()) return "The device sent an answer that can't be read";
  data = r.bytes(got.length);
  return "";
}

std::string Visit::connect() {
  if (connected_) return "";
  Connect c;
  net::Interface i;
  net::find(iface_, i);
  c.ar_type = 6;               // a supervisor
  c.properties = 0x00000111;   // that only reads and writes records: no cyclic data, no alarms
  c.ar = ar_ = random_uuid();
  c.session = ++session_;
  c.initiator = i.mac;
  c.initiator_object = object_uuid(1, kDeviceId, kVendorId);
  c.name = "fieldrack-service";
  uint32_t status = 0;
  Bytes answer;
  if (const std::string e = call(kConnect, make_connect(c), status, answer); !e.empty()) return e;
  if (status) return status_text(status);
  connected_ = true;
  return "";
}

void Visit::release() {
  if (!connected_) return;
  connected_ = false;
  uint32_t status = 0;
  Bytes answer;
  call(kRelease, make_control({0x0114, ar_, session_, 4}), status, answer);
}

std::string Visit::write_identity(const Identity& now, const Identity& wanted) {
  std::vector<std::pair<uint16_t, Bytes>> todo;
  const auto put = [&](uint16_t n, const Bytes& body) {
    Writer w;
    begin_block(w, static_cast<uint16_t>(0x0020 + n));
    w.bytes(body);
    end_block(w, 0);
    todo.push_back({static_cast<uint16_t>(0xaff0 + n), w.b});
  };
  if (now.tag != wanted.tag || now.location != wanted.location) put(1, Writer().padded(wanted.tag, 32).padded(wanted.location, 22).b);
  if (now.date != wanted.date) put(2, Writer().padded(wanted.date, 16).b);
  if (now.description != wanted.description) put(3, Writer().padded(wanted.description, 54).b);
  if (todo.empty()) return "";
  std::string error = connect();
  for (const auto& [index, data] : todo) {
    if (!error.empty()) break;
    Record rec;
    rec.sequence = record_++;
    rec.ar = ar_;
    rec.slot = 0, rec.subslot = 1, rec.index = index;
    rec.length = static_cast<uint32_t>(data.size());
    Writer w;
    put_record(w, 0x0008, rec);
    uint32_t status = 0;
    Bytes answer;
    error = call(kWrite, w.bytes(data).b, status, answer);
    if (error.empty() && status) error = status_text(status);
  }
  release();
  return error;
}

std::string Visit::read_all(Service& out, const std::function<bool(const std::string&)>& progress) {
  out = Service{};
  Bytes d;
  progress("Identity");
  std::string e;
  // The head's submodule 1 has it. A device may use the interface's number instead.
  uint16_t at = 1;
  for (const uint16_t sub : {uint16_t{1}, uint16_t{0x8000}}) {
    e = read(0, sub, 0xaff0, d);
    if (silent_ || (!e.empty() && fd_ < 0)) return e;
    if (e.empty() && parse_identity(d, out.id)) {
      at = sub;
      break;
    }
  }
  if (!out.id.known) out.missing.push_back("Identity: " + (e.empty() ? "not readable" : e));
  for (uint16_t n = 1; out.id.known && n <= 3; ++n)
    if (out.id.supported & 1u << n)
      if (read(0, at, static_cast<uint16_t>(0xaff0 + n), d).empty()) parse_identity(d, out.id);
  if (!progress("Modules")) return "";
  e = read(0, 1, 0xf000, d);
  if (!e.empty() || !parse_plugged(d, out.plugged)) out.missing.push_back("Modules: " + (e.empty() ? "not readable" : e));
  std::set<uint16_t> slots;
  for (auto& p : out.plugged) {
    if (p.slot == 0 || !slots.insert(p.slot).second || slots.size() > 64) continue;
    if (!progress("Module in slot " + std::to_string(p.slot))) return "";
    Identity id;
    if (read(p.slot, p.subslot, 0xaff0, d).empty() && parse_identity(d, id)) p.order = id.order, p.serial = id.serial;
    if (silent_) return "The device stopped answering";
  }
  if (!progress("Neighbours")) return "";
  e = read(0, 1, 0xf841, d);
  if (!e.empty() || !parse_ports(d, out.ports) || out.ports.empty()) {
    out.ports.clear();
    // Port by port, for devices without the summary.
    for (const auto& p : out.plugged)
      if (p.slot == 0 && p.subslot > 0x8000 && p.subslot < 0x9000 && p.subslot & 0xff && read(0, p.subslot, 0x802a, d).empty()) parse_ports(d, out.ports);
  }
  if (out.ports.empty()) out.missing.push_back("Neighbours: " + (e.empty() ? "none told" : e));
  if (!progress("Diagnosis")) return "";
  e = read(0, 1, 0xf80c, d);
  if (!e.empty()) e = read(0, 1, 0xf00c, d);
  if (!e.empty() || !parse_problems(d, out.problems)) out.missing.push_back("Diagnosis: " + (e.empty() ? "not readable" : e));
  if (!progress("Log")) return "";
  e = read(0, 1, 0xf830, d);
  if (!e.empty() || !parse_log(d, out.log)) out.missing.push_back("Log: " + (e.empty() ? "not readable" : e));
  return "";
}

std::string report(const Station& s, const Service& d) {
  char ids[16];
  std::string t = "PROFINET device, read with FieldRack\r\n\r\n";
  const auto line = [&](const std::string& what, const std::string& v) { if (!v.empty()) t += what + ": " + v + "\r\n"; };
  line("Station name", s.name.empty() ? "(none)" : s.name);
  line("Type", s.type);
  line("IP address", s.ip ? ip_text(s.ip) + "/" + std::to_string(__builtin_popcount(s.mask)) : "(none)");
  line("MAC address", net::mac_text(s.mac));
  snprintf(ids, sizeof ids, "0x%04X", s.vendor);
  line("Vendor ID", ids);
  snprintf(ids, sizeof ids, "0x%04X", s.device);
  line("Device ID", ids);
  if (d.id.known) {
    line("Order number", d.id.order);
    line("Serial number", d.id.serial);
    line("Hardware", std::to_string(d.id.hardware));
    line("Software", d.id.software);
    line("Tag", d.id.tag);
    line("Location", d.id.location);
    line("Installed", d.id.date);
    line("Description", d.id.description);
  }
  t += "\r\nModules\r\n";
  for (const auto& p : d.plugged) {
    char b[64];
    snprintf(b, sizeof b, "  slot %u.%u  module 0x%08X  submodule 0x%08X", p.slot, p.subslot, p.module, p.submodule);
    t += b + (p.order.empty() ? "" : "  " + p.order + ", serial " + p.serial) + "\r\n";
  }
  t += "\r\nPorts\r\n";
  for (const auto& p : d.ports) t += "  " + p.port + ": " + p.state + (p.station.empty() ? "" : ", to " + p.station + " " + p.peer_port) + "\r\n";
  t += "\r\nDiagnosis\r\n";
  for (const auto& p : d.problems) t += "  " + p + "\r\n";
  if (d.problems.empty()) t += "  no problem reported\r\n";
  if (!d.log.empty()) t += "\r\nLog\r\n";
  for (const auto& p : d.log) t += "  " + p + "\r\n";
  if (!d.missing.empty()) t += "\r\nNot told by the device\r\n";
  for (const auto& p : d.missing) t += "  " + p + "\r\n";
  return t;
}

std::string factory_reset(const std::string& iface, const Mac& to) {
  // Mode 2 resets the communication settings. Devices from before 2010 know only the older request.
  const std::string e = configure(iface, to, {4, 0, 0, 0, {{5, 6, 0x0004, {}}}});
  if (e.find("not supported") == std::string::npos && e.find("doesn't support") == std::string::npos) return e;
  return configure(iface, to, {4, 0, 0, 0, {{5, 5, 0, {}}}});
}

// ---------- the GSDML file ----------

namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// One plain HTTP request. "" or the error; `code` is the server's answer.
std::string http_get(const std::string& iface, uint32_t ip, const std::string& path, int& code, std::string& head, std::string& body) {
  const int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0) return strerror(errno);
  struct Closer { int fd; ~Closer() { close(fd); } } closer{fd};
  if (const std::string e = net::bind_to(fd, iface); !e.empty()) return e;
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = htonl(ip);
  to.sin_port = htons(80);
  if (connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof to) < 0 && errno != EINPROGRESS) return "The device has no web page";
  pollfd p{fd, POLLOUT, 0};
  int err = 0;
  socklen_t len = sizeof err;
  if (poll(&p, 1, 2500) <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err) return "The device has no web page";
  const std::string q = "GET " + path + " HTTP/1.0\r\nHost: " + ip_text(ip) + "\r\nConnection: close\r\n\r\n";
  if (::send(fd, q.data(), q.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(q.size())) return "The web page doesn't answer";
  std::string all;
  p.events = POLLIN;
  const int64_t end = now_us() + 20000000;
  while (now_us() < end && all.size() < (16u << 20)) {
    if (poll(&p, 1, 4000) <= 0) break;
    char b[8192];
    const ssize_t n = recv(fd, b, sizeof b, 0);
    if (n <= 0) break;
    all.append(b, static_cast<size_t>(n));
  }
  const size_t split = all.find("\r\n\r\n");
  if (all.rfind("HTTP/", 0) != 0 || split == std::string::npos || sscanf(all.c_str(), "HTTP/%*s %d", &code) != 1) return "The web page can't be read";
  head = all.substr(0, split);
  body = all.substr(split + 4);
  if (lower(head).find("transfer-encoding: chunked") != std::string::npos) {
    std::string whole;
    for (size_t at = 0; at < body.size();) {
      const unsigned long n = strtoul(body.c_str() + at, nullptr, 16);
      at = body.find("\r\n", at);
      if (!n || at == std::string::npos || n > body.size()) break;
      whole += body.substr(at + 2, n);
      at += 2 + n + 2;
    }
    body = whole;
  }
  return "";
}

// The paths on this device that a page links to.
std::vector<std::string> links(const std::string& page, const std::string& base, uint32_t ip) {
  std::vector<std::string> out;
  const std::string low = lower(page), host = "http://" + ip_text(ip);
  for (const char* what : {"href", "src"})
    for (size_t at = 0; (at = low.find(what, at)) != std::string::npos;) {
      at += strlen(what);
      size_t i = at;
      while (i < page.size() && (page[i] == ' ' || page[i] == '=')) ++i;
      if (i == at || i >= page.size() || (page[i] != '"' && page[i] != '\'')) continue;
      const size_t end = page.find(page[i], i + 1);
      if (end == std::string::npos) break;
      std::string l = page.substr(i + 1, end - i - 1);
      if (l.rfind(host, 0) == 0) l = l.substr(host.size());
      l = l.substr(0, l.find('#'));
      if (l.empty() || l.size() > 300 || l.find_first_of(" \r\n") != std::string::npos || l.rfind("//", 0) == 0 || l.find(':') != std::string::npos) continue;
      if (l[0] != '/') l = base.substr(0, base.rfind('/') + 1) + l;
      out.push_back(l);
    }
  return out;
}

}  // namespace

std::string web_gsdml(const std::string& iface, uint32_t ip, std::string& name, std::string& content) {
  std::vector<std::string> todo{"/"};
  std::set<std::string> seen{"/"};
  const std::string port = net::resolve(iface);
  for (size_t i = 0; i < todo.size() && i < 25; ++i) {
    int code = 0;
    std::string head, body;
    const std::string path = todo[i], e = http_get(port, ip, path, code, head, body);
    if (!e.empty()) {
      if (i == 0) return e;
      continue;
    }
    const std::string low = lower(path);
    if (code == 200 && low.find("gsdml") != std::string::npos && (low.find(".xml") != std::string::npos || low.find(".zip") != std::string::npos)) {
      name = path.substr(path.rfind('/') + 1);
      name = name.substr(0, name.find('?'));
      for (char& c : name) if (!isalnum(static_cast<unsigned char>(c)) && !strchr("-_.", c)) c = '_';
      content = body;
      return "";
    }
    if (code == 401 || code == 403) return "The device's web page wants a password";
    const size_t moved = lower(head).find("\r\nlocation:");
    if (code >= 300 && code < 400 && moved != std::string::npos) {
      std::string l = head.substr(moved + 11);
      l = l.substr(0, l.find('\r'));
      l.erase(0, l.find_first_not_of(' '));
      if (lower(l).rfind("https:", 0) == 0) return "The device's web page is encrypted. Open it on a computer: " + ip_text(ip);
      body = "href=\"" + l + "\"";
    }
    for (const auto& l : links(body, path, ip)) {
      const std::string k = lower(l);
      const bool file = k.find("gsd") != std::string::npos;
      const bool page = i == 0 || k.find("down") != std::string::npos || k.find("serv") != std::string::npos || k.find("supp") != std::string::npos || k.find("doc") != std::string::npos;
      const bool useless = k.find(".png") != std::string::npos || k.find(".gif") != std::string::npos || k.find(".jpg") != std::string::npos || k.find(".css") != std::string::npos ||
                           k.find(".ico") != std::string::npos || k.find(".svg") != std::string::npos || k.find("logout") != std::string::npos || k.find('?') != std::string::npos;
      if ((!file && (!page || useless)) || !seen.insert(l).second) continue;
      todo.insert(file ? todo.begin() + static_cast<long>(i) + 1 : todo.end(), l);
    }
  }
  return "No GSDML file on the device's web page. The maker's site has it.";
}

bool describes(const Gsdml& g, const Station& s) { return !g.heads.empty() && g.heads[0].station.vendor == s.vendor && g.heads[0].station.device == s.device; }

std::string station_from_plugged(const Gsdml& g, const std::vector<Plugged>& plugged, sim::PnStation& out, std::vector<sim::Signal>& signals) {
  uint32_t head = 0;
  for (const auto& p : plugged) if (p.slot == 0) head = p.module;
  const auto h = std::find_if(g.heads.begin(), g.heads.end(), [&](const GsdHead& x) { return !x.station.modules.empty() && x.station.modules[0].ident == head; });
  if (h == g.heads.end()) return "This GSDML file doesn't know the device's version";
  out = h->station;
  std::string missing;
  std::set<uint16_t> done{0};
  for (const auto& p : plugged) {
    if (!done.insert(p.slot).second || std::any_of(out.modules.begin(), out.modules.end(), [&](const sim::PnModule& m) { return m.slot == p.slot; })) continue;
    const auto m = std::find_if(h->modules.begin(), h->modules.end(), [&](const GsdModule& x) { return x.module.ident == p.module; });
    if (m == h->modules.end() || !m->unsupported.empty()) {
      missing += (missing.empty() ? "" : ", ") + std::to_string(p.slot);
      continue;
    }
    out.modules.push_back(m->module);
    out.modules.back().slot = p.slot;
  }
  std::sort(out.modules.begin(), out.modules.end(), [](const sim::PnModule& a, const sim::PnModule& b) { return a.slot < b.slot; });
  signals = signals_for(*h, out.modules);
  return missing.empty() ? "" : "Not usable here: the modules in slot " + missing;
}

}  // namespace fieldrack::profinet
