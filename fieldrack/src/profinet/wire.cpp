#include "profinet/wire.h"

#include <algorithm>
#include <random>

namespace fieldrack::profinet {

// ---------- frames ----------

bool parse_frame(const uint8_t* p, size_t n, Frame& f) {
  Reader r(p, n);
  for (auto& b : f.dst) b = r.u8();
  for (auto& b : f.src) b = r.u8();
  uint16_t type = r.u16();
  if (type == 0x8100) {
    r.u16();
    type = r.u16();
  }
  f.id = r.u16();
  if (!r.ok() || type != kEtherType) return false;
  f.body = r.bytes(r.left());
  return true;
}

Bytes make_frame(const Mac& dst, const Mac& src, uint16_t id, const Bytes& body, uint16_t tag) {
  Writer w;
  w.bytes(dst.data(), 6).bytes(src.data(), 6);
  if (tag) w.u16(0x8100).u16(tag);
  w.u16(kEtherType).u16(id).bytes(body);
  if (w.size() < 60) w.zeros(60 - w.size());
  return w.b;
}

// ---------- DCP ----------

bool parse_dcp(const Frame& f, Dcp& d) {
  if (f.id < 0xfefc || f.id > 0xfeff) return false;
  Reader r(f.body);
  d = Dcp{};
  d.service = r.u8();
  d.type = r.u8();
  d.xid = r.u32();
  d.delay = r.u16();
  const uint16_t len = r.u16();
  Reader b = r.sub(std::min<size_t>(len, r.left()));
  if (!r.ok()) return false;
  // Set requests carry a qualifier and answers a block info before the value.
  const bool info = d.type != 0 || d.service == 4;
  if (d.service == 3 && d.type == 0) {  // Get: a plain list of options
    while (b.left() >= 2) {
      DcpBlock x;
      x.option = b.u8();
      x.sub = b.u8();
      d.blocks.push_back(x);
    }
    return true;
  }
  while (b.left() >= 4) {
    DcpBlock x;
    x.option = b.u8();
    x.sub = b.u8();
    uint16_t n = b.u16();
    const uint16_t odd = n & 1;
    // The answer to a Set (5/4) has the option it is about and an error byte, no block info.
    if (info && !(x.option == 5 && x.sub == 4) && n >= 2) x.info = b.u16(), n = static_cast<uint16_t>(n - 2);
    x.value = b.bytes(n);
    if (odd && b.left()) b.u8();
    if (!b.ok()) return false;
    d.blocks.push_back(std::move(x));
  }
  return true;
}

Bytes make_dcp(const Dcp& d) {
  Writer b;
  for (const auto& x : d.blocks) {
    b.u8(x.option).u8(x.sub);
    if (d.service == 3 && d.type == 0) continue;
    const bool info = (d.type != 0 || d.service == 4) && !(x.option == 5 && x.sub == 4);
    b.u16(static_cast<unsigned>(x.value.size() + (info ? 2 : 0)));
    if (info) b.u16(x.info);
    b.bytes(x.value).align(2);
  }
  return Writer().u8(d.service).u8(d.type).u32(d.xid).u16(d.delay).u16(static_cast<unsigned>(b.size())).bytes(b.b).b;
}

Station station_from(const Frame& f, const Dcp& d) {
  Station s;
  s.mac = f.src;
  for (const auto& b : d.blocks) {
    Reader r(b.value);
    switch (b.option << 8 | b.sub) {
      case 0x0102: s.ip = r.u32(), s.mask = r.u32(), s.gateway = r.u32(); break;
      case 0x0201: s.type = r.text(r.left()); break;
      case 0x0202: s.name = r.text(r.left()); break;
      case 0x0203: s.vendor = r.u16(), s.device = r.u16(); break;
      case 0x0204: s.role = r.u8(); break;
      default: break;
    }
  }
  return s;
}

namespace {

bool property(const Station& me, uint8_t option, uint8_t sub, DcpBlock& b) {
  Writer v;
  b = DcpBlock{option, sub, 0, {}};
  switch (option << 8 | sub) {
    case 0x0101: v.bytes(me.mac.data(), 6); break;
    case 0x0102: v.u32(me.ip).u32(me.mask).u32(me.gateway), b.info = me.ip ? 1 : 0; break;
    case 0x0201: v.text(me.type); break;
    case 0x0202: v.text(me.name); break;
    case 0x0203: v.u16(me.vendor).u16(me.device); break;
    case 0x0204: v.u8(me.role).u8(0); break;
    case 0x0205: v.u16(0x0102).u16(0x0201).u16(0x0202).u16(0x0203).u16(0x0204).u16(0x0205).u16(0x0207).u16(0x0503).u16(0x0505).u16(0x0506); break;
    case 0x0207: v.u16(0x0001); break;
    default: return false;
  }
  b.value = v.b;
  return true;
}

}  // namespace

Bytes answer_dcp(const Frame& f, const Dcp& d, const Station& me) {
  if (d.type != 0) return {};
  Dcp a;
  a.service = d.service;
  a.type = 1;
  a.xid = d.xid;
  if (d.service == 5 && f.id == kDcpIdentify) {
    if (d.blocks.empty()) return {};
    for (const auto& b : d.blocks) {
      DcpBlock mine;
      if (b.option == 0xff && b.sub == 0xff) continue;
      if (!property(me, b.option, b.sub, mine) || mine.value != b.value) return {};  // another station is meant
    }
    for (const int o : {0x0202, 0x0205, 0x0201, 0x0203, 0x0204, 0x0207, 0x0102}) {
      DcpBlock b;
      property(me, static_cast<uint8_t>(o >> 8), static_cast<uint8_t>(o), b);
      a.blocks.push_back(b);
    }
    return make_frame(f.src, me.mac, kDcpIdentifyAnswer, make_dcp(a));
  }
  if (d.service == 3 && f.id == kDcpGetSet) {
    for (const auto& q : d.blocks) {
      DcpBlock b;
      if (q.option == 0xff && q.sub == 0xff) {
        for (const int o : {0x0202, 0x0201, 0x0203, 0x0204, 0x0102})
          if (property(me, static_cast<uint8_t>(o >> 8), static_cast<uint8_t>(o), b)) a.blocks.push_back(b);
      } else if (property(me, q.option, q.sub, b)) {
        a.blocks.push_back(b);
      } else {
        a.blocks.push_back({5, 4, 0, {q.option, q.sub, 2}});  // suboption not supported
      }
    }
    return make_frame(f.src, me.mac, kDcpGetSet, make_dcp(a));
  }
  return {};
}

Dcp identify_all(uint32_t xid) { return {5, 0, xid, 0x0080, {{0xff, 0xff, 0, {}}}}; }
Dcp identify_name(uint32_t xid, const std::string& n) { return {5, 0, xid, 1, {{2, 2, 0, Bytes(n.begin(), n.end())}}}; }
Dcp set_name(uint32_t xid, const std::string& n, bool permanent) {
  return {4, 0, xid, 0, {{2, 2, static_cast<uint16_t>(permanent), Bytes(n.begin(), n.end())}}};
}
Dcp set_ip(uint32_t xid, uint32_t ip, uint32_t mask, uint32_t gateway, bool permanent) {
  return {4, 0, xid, 0, {{1, 2, static_cast<uint16_t>(permanent), Writer().u32(ip).u32(mask).u32(gateway).b}}};
}
Dcp flash_led(uint32_t xid) { return {4, 0, xid, 0, {{5, 3, 0, {1, 0}}}}; }

std::string set_result(const Dcp& a) {
  if (a.type == 5) return "The device doesn't support this";
  for (const auto& b : a.blocks) {
    if (b.option != 5 || b.sub != 4 || b.value.size() < 3 || b.value[2] == 0) continue;
    static const char* t[] = {"", "option not supported", "suboption not supported", "not accepted", "no resources", "not possible while it runs"};
    return std::string("The device refused: ") + (b.value[2] < 6 ? t[b.value[2]] : "unknown error");
  }
  return "";
}

// ---------- RPC ----------

const Uuid kDeviceInterface{0xDE, 0xA0, 0, 0x01, 0x6C, 0x97, 0x11, 0xD1, 0x82, 0x71, 0, 0xA0, 0x24, 0x42, 0xDF, 0x7D};
const Uuid kControllerInterface{0xDE, 0xA0, 0, 0x02, 0x6C, 0x97, 0x11, 0xD1, 0x82, 0x71, 0, 0xA0, 0x24, 0x42, 0xDF, 0x7D};

Uuid object_uuid(uint16_t instance, uint16_t device, uint16_t vendor) {
  Uuid u{0xDE, 0xA0, 0, 0, 0x6C, 0x97, 0x11, 0xD1, 0x82, 0x71};
  for (int i = 0; i < 2; ++i) {
    const int s = 8 - 8 * i;
    u[static_cast<size_t>(10 + i)] = static_cast<uint8_t>(instance >> s);
    u[static_cast<size_t>(12 + i)] = static_cast<uint8_t>(device >> s);
    u[static_cast<size_t>(14 + i)] = static_cast<uint8_t>(vendor >> s);
  }
  return u;
}

Uuid random_uuid() {
  std::random_device rd;
  Uuid u;
  for (auto& b : u) b = static_cast<uint8_t>(rd());
  u[6] = static_cast<uint8_t>((u[6] & 0x0f) | 0x40);
  u[8] = static_cast<uint8_t>((u[8] & 0x3f) | 0x80);
  return u;
}

namespace {

// The first three fields of a UUID follow the byte order of the call.
Uuid swap_uuid(Uuid u, bool little) {
  if (little) {
    std::reverse(u.begin(), u.begin() + 4);
    std::swap(u[4], u[5]);
    std::swap(u[6], u[7]);
  }
  return u;
}

class Ordered : public Writer {  // integers in the byte order of the call
 public:
  explicit Ordered(bool little) : little_(little) {}
  void n16(unsigned v) { little_ ? u8(v & 0xff).u8(v >> 8 & 0xff) : u16(v); }
  void n32(uint32_t v) { little_ ? (n16(v & 0xffff), n16(v >> 16)) : void(u32(v)); }

 private:
  bool little_;
};

Uuid read_uuid(Reader& r) {
  Uuid u{};
  for (auto& b : u) b = r.u8();
  return u;
}

}  // namespace

bool parse_rpc(const uint8_t* p, size_t n, Rpc& h) {
  if (n < 80 || p[0] != 4) return false;
  h.ptype = p[1];
  h.flags = p[2];
  h.flags2 = p[3];
  h.little = (p[4] & 0xf0) == 0x10;
  Reader r(p, n, h.little);
  r.skip(8);
  h.object = swap_uuid(read_uuid(r), h.little);
  h.interface = swap_uuid(read_uuid(r), h.little);
  h.activity = swap_uuid(read_uuid(r), h.little);
  h.boot = r.u32();
  h.version = r.u32();
  h.seq = r.u32();
  h.op = r.u16();
  h.ihint = r.u16();
  h.ahint = r.u16();
  const uint16_t len = r.u16();
  h.frag = r.u16();
  h.serial = static_cast<uint16_t>(p[7] << 8 | p[79]);
  r.skip(2);
  h.body = r.bytes(len);
  return r.ok();
}

Bytes make_rpc(const Rpc& h) {
  Ordered w(h.little);
  w.u8(4).u8(h.ptype).u8(h.flags).u8(h.flags2).u8(h.little ? 0x10 : 0).u8(0).u8(0).u8(h.serial >> 8);
  for (const Uuid* u : {&h.object, &h.interface, &h.activity}) {
    const Uuid s = swap_uuid(*u, h.little);
    w.bytes(s.data(), s.size());
  }
  w.n32(h.boot);
  w.n32(h.version);
  w.n32(h.seq);
  w.n16(h.op);
  w.n16(h.ihint);
  w.n16(h.ahint);
  w.n16(static_cast<unsigned>(h.body.size()));
  w.n16(h.frag);
  w.u8(0).u8(h.serial & 0xff).bytes(h.body);
  return w.b;
}

std::vector<Bytes> make_rpc_fragments(const Rpc& r) {
  constexpr size_t kMax = 1392;  // a multiple of 8 that fits with the UDP and RPC headers
  if (r.body.size() <= kMax) return {make_rpc(r)};
  std::vector<Bytes> out;
  for (size_t at = 0; at < r.body.size(); at += kMax) {
    Rpc f = r;
    const size_t end = std::min(at + kMax, r.body.size());
    f.body.assign(r.body.begin() + static_cast<long>(at), r.body.begin() + static_cast<long>(end));
    f.frag = static_cast<uint16_t>(out.size());
    f.serial = f.frag;
    f.flags = static_cast<uint8_t>(r.flags | kFrag | kNoFack | (end == r.body.size() ? kLastFrag : 0));
    out.push_back(make_rpc(f));
  }
  return out;
}

bool Reassembly::feed(const Rpc& part, Rpc& whole, Bytes& fack) {
  fack.clear();
  if (!(part.flags & kFrag)) {
    whole = part;
    return true;
  }
  if (part.frag == 0) {
    head_ = part;
    next_ = 1;
  } else if (part.activity == head_.activity && part.seq == head_.seq && part.frag == next_ && head_.body.size() + part.body.size() <= 65536) {
    head_.body.insert(head_.body.end(), part.body.begin(), part.body.end());
    ++next_;
  }
  const bool done = part.flags & kLastFrag && part.activity == head_.activity && part.seq == head_.seq && part.frag + 1 == next_;
  if (!(part.flags & kNoFack)) {
    Rpc a = part;
    a.ptype = kFack;
    a.flags = 0;
    a.frag = static_cast<uint16_t>(next_ - 1);
    // Body: version, window size (KiB), largest datagram, largest fragment, serial, no selective acks.
    Ordered w(part.little);
    w.u8(0).u8(0);
    w.n16(32);
    w.n32(65536);
    w.n32(1464);
    w.n16(part.serial);
    w.n16(0);
    a.body = w.b;
    fack = make_rpc(a);
  }
  if (!done) return false;
  whole = head_;
  whole.flags = static_cast<uint8_t>(whole.flags & ~(kFrag | kLastFrag | kNoFack));
  next_ = 0;
  head_ = Rpc{};
  return true;
}

Bytes request_body(const Bytes& blocks, bool little, uint32_t max) {
  Ordered w(little);
  const uint32_t n = static_cast<uint32_t>(blocks.size());
  max = std::max(max, n);
  w.n32(max);
  w.n32(n);
  w.n32(max);
  w.n32(0);
  w.n32(n);
  return w.bytes(blocks).b;
}

bool parse_request_body(const Rpc& h, Bytes& blocks, uint32_t& max) {
  Reader r(h.body.data(), h.body.size(), h.little);
  max = r.u32();
  const uint32_t len = r.u32();
  r.u32();
  const uint32_t offset = r.u32(), count = r.u32();
  if (!r.ok() || offset != 0 || count != len || count > r.left()) return false;
  blocks = r.bytes(count);
  return true;
}

Bytes response_body(uint32_t status, const Bytes& blocks, uint32_t max, bool little) {
  Ordered w(little);
  const uint32_t n = static_cast<uint32_t>(blocks.size());
  w.n32(status);
  w.n32(n);
  w.n32(max);
  w.n32(0);
  w.n32(n);
  return w.bytes(blocks).b;
}

bool parse_response_body(const Rpc& h, uint32_t& status, Bytes& blocks) {
  Reader r(h.body.data(), h.body.size(), h.little);
  status = r.u32();
  const uint32_t len = r.u32();
  r.u32();
  const uint32_t offset = r.u32(), count = r.u32();
  if (!r.ok() || offset != 0 || count != len || count > r.left()) return false;
  blocks = r.bytes(count);
  return true;
}

std::string status_text(uint32_t s) {
  if (s == 0) return "OK";
  char hex[40];
  snprintf(hex, sizeof hex, " (%02X %02X %02X %02X)", s >> 24, s >> 16 & 255, s >> 8 & 255, s & 255);
  const unsigned decode = s >> 16 & 255, c1 = s >> 8 & 255, c2 = s & 255;
  std::string t = "The device refused";
  if (decode == 0x80) {
    t = c1 == 0xB0 ? "Record not available" : c1 == 0xB2 ? "No such slot or subslot" : c1 == 0xA9 ? "Feature not supported" : c1 == 0xC0 ? "Access denied, in use" : t;
  } else if (decode == 0x81) {
    static const char* blocks[] = {"", "the connection block", "the cyclic data block", "the expected modules", "the alarm block"};
    if (c1 >= 1 && c1 <= 4) t = std::string("The device doesn't accept ") + blocks[c1] + ", field " + std::to_string(c2);
    else if (c1 == 0x40 && c2 == 4) t = "Another controller already uses the device";
    else if (c1 == 0xFD) {
      static const char* why[] = {"", "sequence error", "instance closed", "AR out of memory", "AR add failed", "consumer watchdog expired", "cyclic data problem",
                                  "device not ready", "module missing", "parameter error", "RPC error", "alarm error", "alarm send failed", "alarm ack failed",
                                  "alarm data too long", "alarm indication error", "RPC client call failed", "aborted", "RUN to STOP", "device replaced", "released",
                                  "name of station not found", "IP address not found"};
      t = std::string("The connection was aborted") + (c2 > 0 && c2 < 23 ? std::string(": ") + why[c2] : "");
    }
  }
  return t + hex;
}

// ---------- blocks ----------

void begin_block(Writer& w, uint16_t type, uint8_t minor) { w.u16(type).u16(0).u8(1).u8(minor); }
void end_block(Writer& w, size_t start) { w.set16(start + 2, static_cast<unsigned>(w.size() - start - 4)); }

bool next_block(Reader& r, Block& b) {
  if (r.left() < 6) return false;
  const uint16_t type = r.u16(), len = r.u16();
  const uint8_t major = r.u8(), minor = r.u8();
  if (len < 2 || major != 1 || static_cast<size_t>(len - 2) > r.left()) return false;
  b = Block{type, minor, r.sub(static_cast<size_t>(len - 2))};
  return true;
}

namespace {

void put_objects(Writer& w, const std::vector<IoObject>& v) {
  w.u16(static_cast<unsigned>(v.size()));
  for (const auto& o : v) w.u16(o.slot).u16(o.subslot).u16(o.offset);
}
void get_objects(Reader& r, std::vector<IoObject>& v) {
  for (int n = r.u16(); n > 0 && r.ok(); --n) {
    IoObject o{};
    o.slot = r.u16(), o.subslot = r.u16(), o.offset = r.u16();
    v.push_back(o);
  }
}

}  // namespace

Bytes make_connect(const Connect& c) {
  Writer w;
  size_t at = w.size();
  begin_block(w, 0x0101);
  w.u16(c.ar_type).bytes(c.ar.data(), 16).u16(c.session).bytes(c.initiator.data(), 6).bytes(c.initiator_object.data(), 16);
  w.u32(c.properties).u16(c.activity_timeout).u16(kEtherType).u16(static_cast<unsigned>(c.name.size())).text(c.name);
  end_block(w, at);
  for (const auto& i : c.iocrs) {
    at = w.size();
    begin_block(w, 0x0102);
    w.u16(i.type).u16(i.reference).u16(kEtherType).u32(i.properties).u16(i.data_length).u16(i.frame_id).u16(i.send_clock).u16(i.reduction);
    w.u16(i.phase).u16(i.sequence).u32(i.send_offset).u16(i.watchdog).u16(i.hold).u16(i.tag).zeros(6).u16(1).u32(0);
    put_objects(w, i.data);
    put_objects(w, i.iocs);
    end_block(w, at);
  }
  for (size_t i = 0; i < c.expected.size();) {  // one block per slot
    size_t end = i;
    while (end < c.expected.size() && c.expected[end].slot == c.expected[i].slot) ++end;
    at = w.size();
    begin_block(w, 0x0104);
    w.u16(1).u32(0).u16(c.expected[i].slot).u32(c.expected[i].module).u16(0).u16(static_cast<unsigned>(end - i));
    for (; i < end; ++i) {
      const auto& s = c.expected[i];
      const unsigned type = (s.in ? 1u : 0u) | (s.out ? 2u : 0u);
      w.u16(s.subslot).u32(s.submodule).u16(type);
      if (type != 2) w.u16(1).u16(s.in).u8(1).u8(1);  // without data there is still an empty input
      if (type & 2) w.u16(2).u16(s.out).u8(1).u8(1);
    }
    end_block(w, at);
  }
  if (access_only(c)) return w.b;
  at = w.size();
  begin_block(w, 0x0103);
  w.u16(1).u16(kEtherType).u32(0).u16(c.rta_timeout).u16(c.rta_retries).u16(c.alarm_ref).u16(c.max_alarm).u16(0xc000).u16(0xa000);
  end_block(w, at);
  return w.b;
}

uint32_t parse_connect(const Bytes& blocks, Connect& c) {
  c = Connect{};
  Reader r(blocks);
  Block b{0, 0, Reader(nullptr, 0)};
  int ars = 0, alarms = 0;
  while (next_block(r, b)) {
    Reader& d = b.body;
    switch (b.type) {
      case 0x0101: {
        ++ars;
        c.ar_type = d.u16();
        c.ar = read_uuid(d);
        c.session = d.u16();
        for (auto& x : c.initiator) x = d.u8();
        c.initiator_object = read_uuid(d);
        c.properties = d.u32();
        c.activity_timeout = d.u16();
        d.u16();
        c.name = d.text(d.u16());
        if (!d.ok()) return reject(1, 0);
        break;
      }
      case 0x0102: {
        Iocr i;
        i.type = d.u16();
        i.reference = d.u16();
        d.u16();
        i.properties = d.u32();
        i.data_length = d.u16();
        i.frame_id = d.u16();
        i.send_clock = d.u16();
        i.reduction = d.u16();
        i.phase = d.u16();
        i.sequence = d.u16();
        i.send_offset = d.u32();
        i.watchdog = d.u16();
        i.hold = d.u16();
        i.tag = d.u16();
        d.skip(6);
        for (int n = d.u16(); n > 0 && d.ok(); --n) {
          if (d.u32() != 0) return reject(2, 15);  // only API 0
          get_objects(d, i.data);
          get_objects(d, i.iocs);
        }
        if (!d.ok()) return reject(2, 0);
        c.iocrs.push_back(std::move(i));
        break;
      }
      case 0x0104: {
        for (int n = d.u16(); n > 0 && d.ok(); --n) {
          if (d.u32() != 0) return reject(3, 1);
          ExpectedSub s{};
          s.slot = d.u16();
          s.module = d.u32();
          d.u16();
          for (int k = d.u16(); k > 0 && d.ok(); --k) {
            s.subslot = d.u16();
            s.submodule = d.u32();
            const unsigned type = d.u16() & 3;
            s.in = s.out = 0;
            for (int q = type == 3 ? 2 : 1; q > 0; --q) {
              const uint16_t which = d.u16(), len = d.u16();
              const uint8_t iops = d.u8(), iocs = d.u8();
              if (d.ok() && (which < 1 || which > 2 || iops != 1 || iocs != 1)) return reject(3, 11);
              (which == 2 ? s.out : s.in) = len;
            }
            if (d.ok()) c.expected.push_back(s);
          }
        }
        if (!d.ok()) return reject(3, 0);
        break;
      }
      case 0x0103:
        ++alarms;
        d.skip(8);
        c.rta_timeout = d.u16();
        c.rta_retries = d.u16();
        c.alarm_ref = d.u16();
        c.max_alarm = d.u16();
        if (!d.ok()) return reject(4, 0);
        break;
      default: break;  // optional blocks (PrmServer, multicast, IR info): not used here
    }
  }
  if (r.left() || ars != 1) return reject(1, 0);
  if (alarms != 1 && !access_only(c)) return reject(4, 0);
  return 0;
}

Bytes make_control(const Control& c) {
  Writer w;
  begin_block(w, c.type);
  w.u16(0).bytes(c.ar.data(), 16).u16(c.session).u16(0).u16(c.command).u16(0);
  end_block(w, 0);
  return w.b;
}

bool parse_control(const Bytes& blocks, Control& c) {
  Reader r(blocks);
  Block b{0, 0, Reader(nullptr, 0)};
  if (!next_block(r, b)) return false;
  c.type = b.type;
  b.body.u16();
  c.ar = read_uuid(b.body);
  c.session = b.body.u16();
  b.body.u16();
  c.command = b.body.u16();
  return b.body.ok();
}

void put_record(Writer& w, uint16_t type, const Record& r, uint32_t status) {
  const size_t at = w.size();
  begin_block(w, type);
  w.u16(r.sequence).bytes(r.ar.data(), 16).u32(r.api).u16(r.slot).u16(r.subslot).u16(0).u16(r.index).u32(r.length);
  if (type == 0x8008) w.u32(0).u32(status).zeros(16);
  else w.zeros(24);
  end_block(w, at);
}

bool get_record(Block& b, Record& r) {
  Reader& d = b.body;
  r.sequence = d.u16();
  r.ar = read_uuid(d);
  r.api = d.u32();
  r.slot = d.u16();
  r.subslot = d.u16();
  d.u16();
  r.index = d.u16();
  r.length = d.u32();
  return d.ok();
}

// ---------- alarms ----------

bool parse_alarm(const Bytes& body, Alarm& a) {
  Reader r(body);
  a.dst_ref = r.u16();
  a.src_ref = r.u16();
  const uint8_t t = r.u8();
  r.u8();
  a.type = t & 0x0f;
  a.send_seq = r.u16();
  a.ack_seq = r.u16();
  a.data = r.bytes(r.u16());
  return r.ok() && t >> 4 == 1;
}

Bytes make_alarm(const Alarm& a) {
  // Window size 1; "acknowledge me" only on data.
  return Writer().u16(a.dst_ref).u16(a.src_ref).u8(0x10u | a.type).u8(a.type == 1 ? 0x11 : 0x01).u16(a.send_seq).u16(a.ack_seq)
      .u16(static_cast<unsigned>(a.data.size())).bytes(a.data).b;
}

const char* alarm_name(uint16_t t) {
  static const char* n[] = {"", "Diagnosis", "Process alarm", "Module pulled", "Module plugged", "Status", "Update", "Redundancy", "Controlled by supervisor",
                            "Released by supervisor", "Wrong module plugged", "Submodule returned", "Diagnosis cleared", "Neighbour mismatch", "Port data changed",
                            "Sync data changed"};
  return t >= 1 && t <= 15 ? n[t] : "Alarm";
}

}  // namespace fieldrack::profinet
