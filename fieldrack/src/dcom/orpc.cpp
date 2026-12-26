#include "dcom/orpc.h"

#include <arpa/inet.h>
#include <openssl/rand.h>

#include <algorithm>
#include <chrono>

#include "sim/profile.h"

namespace fieldrack::dcom {

const Guid kIUnknown = guid("00000000-0000-0000-C000-000000000046");

namespace {

const Guid kResolver = guid("99fcfec4-5260-101b-bbcb-00aa0021347a"), kActivation = guid("4d9f4ab8-7d1c-11cf-861e-0020af6e7c57"),
           kScmActivator = guid("000001A0-0000-0000-C000-000000000046"), kRemUnknown = guid("00000131-0000-0000-C000-000000000046"),
           kRemUnknown2 = guid("00000143-0000-0000-C000-000000000046"), kPropertiesIn = guid("00000338-0000-0000-C000-000000000046"),
           kPropertiesOut = guid("00000339-0000-0000-C000-000000000046"), kIPropertiesIn = guid("000001A2-0000-0000-C000-000000000046"),
           kIPropertiesOut = guid("000001A3-0000-0000-C000-000000000046"), kInstantiation = guid("000001ab-0000-0000-c000-000000000046"),
           kContextInfo = guid("000001a5-0000-0000-c000-000000000046"), kLocation = guid("000001a4-0000-0000-c000-000000000046"),
           kScmRequest = guid("000001aa-0000-0000-c000-000000000046"), kScmReply = guid("000001b6-0000-0000-c000-000000000046");

constexpr uint32_t kSignature = 0x574f454d;  // "MEOW"
constexpr int kPort = 135, kObjectPort = 49320;
constexpr uint32_t kRefs = 5;
constexpr uint32_t kDisconnected = 0x80010108, kNoObject = 0x80010114, kBadOxid = 1910, kBadSet = 1912;

int64_t seconds() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
uint64_t random64() {
  uint64_t v = 0;
  RAND_bytes(reinterpret_cast<uint8_t*>(&v), sizeof v);
  return v | 1;
}

// COMVERSION 5.7
void write_version(NdrWriter& w) { w.align(4).u16(5).u16(7); }

// "Type serialization": a header with the size around one structure, filled up to 8 bytes.
Bytes serialized(NdrWriter w) {
  w.align(8);
  NdrWriter h;
  h.u8(1).u8(0x10).u16(8).u32(0xcccccccc).u32(static_cast<uint32_t>(w.b.size())).u32(0);
  return h.bytes(w.b).b;
}

// The activation properties: a list of such structures, wrapped into a custom OBJREF.
struct Property {
  Guid id;
  Bytes data;
};
Bytes write_properties(const Guid& iid, const Guid& clsid, const std::vector<Property>& list) {
  Bytes all;
  for (const auto& p : list) all.insert(all.end(), p.data.begin(), p.data.end());
  Bytes head;
  uint32_t head_size = 0;
  for (int i = 0; i < 2; ++i) {  // the size of the header is in the header
    NdrWriter h;
    h.u32(head_size + static_cast<uint32_t>(all.size())).u32(head_size).u32(0).u32(2).u32(static_cast<uint32_t>(list.size())).guid({}).ptr().ptr().ptr(false);
    h.u32(static_cast<uint32_t>(list.size()));
    for (const auto& p : list) h.guid(p.id);
    h.u32(static_cast<uint32_t>(list.size()));
    for (const auto& p : list) h.u32(static_cast<uint32_t>(p.data.size()));
    head = serialized(h);
    head_size = static_cast<uint32_t>(head.size());
  }
  const uint32_t size = head_size + static_cast<uint32_t>(all.size());
  NdrWriter w;
  w.u32(kSignature).u32(4).guid(iid).guid(clsid).u32(0).u32(size + 8 + 8).u32(size).u32(0).bytes(head).bytes(all);
  return w.b;
}
std::vector<Property> read_properties(const Bytes& b) {
  NdrReader r(b);
  if (r.u32() != kSignature || r.u32() != 4) return {};
  r.guid(), r.guid(), r.u32(), r.u32(), r.u32(), r.u32();
  const size_t start = r.pos();
  r.skip(16);
  if (!r.ok()) return {};
  NdrReader h(b.data() + r.pos(), b.size() - r.pos());
  h.u32();
  const uint32_t head = h.u32();
  h.u32(), h.u32();
  const uint32_t n = h.u32();
  h.guid();
  const bool ids = h.ptr(), sizes = h.ptr();
  h.ptr();
  if (!ids || !sizes || n > 64 || h.count(16) != n) return {};
  std::vector<Property> out(n);
  for (auto& p : out) p.id = h.guid();
  if (h.count(4) != n) return {};
  size_t at = start + head;
  for (auto& p : out) {
    const uint32_t size = h.u32();
    if (!h.ok() || at > b.size() || size > b.size() - at) return {};
    // Without the 16 bytes in front of the structure.
    if (size > 16) p.data.assign(b.begin() + static_cast<ptrdiff_t>(at + 16), b.begin() + static_cast<ptrdiff_t>(at + size));
    at += size;
  }
  return out;
}
const Bytes* find(const std::vector<Property>& list, const Guid& id) {
  for (const auto& p : list)
    if (p.id == id) return &p.data;
  return nullptr;
}

// DUALSTRINGARRAY: addresses, then ways to sign in.
std::vector<Binding> read_bindings(NdrReader& r) {
  const size_t n = r.u16();
  r.u16();
  if (n > r.left() / 2) return r.fail(), std::vector<Binding>{};
  std::vector<Binding> out;
  size_t i = 0;
  while (i < n) {
    const uint16_t tower = r.u16();
    ++i;
    if (!tower) break;
    std::u16string s;
    while (i < n) {
      const uint16_t c = r.u16();
      ++i;
      if (!c) break;
      s += static_cast<char16_t>(c);
    }
    if (tower != 7) continue;  // TCP
    Binding b;
    b.host = to_utf8(s);
    if (const auto open = b.host.find('['); open != b.host.npos) {
      b.port = std::atoi(b.host.c_str() + open + 1);
      b.host.resize(open);
    }
    if (b.port >= 0 && b.port < 65536) out.push_back(b);
  }
  while (i++ < n) r.u16();
  return out;
}

Bytes write_objref(const Guid& iid, uint32_t refs, uint64_t oxid, uint64_t oid, const Guid& ipid, const NdrWriter& bindings) {
  NdrWriter w;
  w.u32(kSignature).u32(1).guid(iid).u32(0).u32(refs).u64(oxid).u64(oid).guid(ipid).bytes(bindings.b);
  return w.b;
}

// Which port to call: the entry for the address we already use, or else the first one.
int port_of(const std::vector<Binding>& at, uint32_t ip) {
  for (const auto& b : at)
    if (uint32_t v = 0; sim::parse_ip(b.host, v) && v == ip && b.port) return b.port;
  for (const auto& b : at)
    if (b.port) return b.port;
  return 0;
}

}  // namespace

std::string hresult_text(uint32_t hr) {
  switch (hr) {
    case 0: return "OK";
    case 0x80070005: return "Access denied: check the user name, the password and the Windows permissions";
    case kClassNotRegistered: return "This program is not installed there";
    case 0x80080005: return "The program could not start there";
    case 0x8007000e: return "Not enough memory there";
    case kNoInterface: return "The other side lacks this function";
    case kNotImplemented: return "The other side does not support this";
    case kInvalidArg: return "The other side did not accept the values";
    case kFail: return "The other side reports a failure";
    case 0x800706ba: return "The other computer does not answer";
    default: {
      char b[40];
      std::snprintf(b, sizeof b, "Error %08X", hr);
      return b;
    }
  }
}

void write_this(NdrWriter& w) { w.u16(5).u16(7).u32(0).u32(0).guid(random_guid()).ptr(false); }

namespace {
// Extra data that Windows may add to a call. We need none of it.
void skip_extensions(NdrReader& r) {
  if (!r.ptr()) return;
  r.u32(), r.u32();  // how many, reserved
  if (!r.ptr()) return;
  const size_t n = r.count(4);
  if (n > 16) return r.fail();
  std::vector<bool> there;
  for (size_t i = 0; i < n; ++i) there.push_back(r.ptr());
  for (const bool t : there) {
    if (!t) continue;
    const size_t room = r.count(1);
    r.guid(), r.u32();
    r.skip(room);
  }
}
bool read_this(NdrReader& r) {
  const uint16_t major = r.u16();
  r.u16(), r.u32(), r.u32(), r.guid();
  skip_extensions(r);
  return r.ok() && major == 5;
}
void write_that(NdrWriter& w) { w.u32(0).ptr(false); }
}  // namespace
bool read_that(NdrReader& r) {
  r.u32();
  skip_extensions(r);
  return r.ok();
}

void write_interface(NdrWriter& w, const Bytes& o) {
  const auto n = static_cast<uint32_t>(o.size());
  w.u32(n).u32(n).bytes(o);
}
Bytes read_interface(NdrReader& r) {
  r.u32();
  const uint32_t n = r.u32();
  return r.bytes(n);
}
bool read_objref(const Bytes& b, Ref& o) {
  NdrReader r(b);
  if (r.u32() != kSignature) return false;
  const uint32_t kind = r.u32();
  o.iid = r.guid();
  if (kind != 1 && kind != 2) return false;  // standard, or with a handler that we don't need
  r.u32(), r.u32();
  o.oxid = r.u64(), o.oid = r.u64(), o.ipid = r.guid();
  if (kind == 2) r.guid();
  o.at = read_bindings(r);
  return r.ok();
}

// ---- Our own objects

std::string Exporter::start(uint32_t ip) {
  services_.trusted = server_.trusted = only_from;
  oxid_ = random64();
  rem_unknown_ = random_guid();
  RpcServer::Handler h;
  h.log = log;
  h.knows = [](const Guid& i) { return i == kResolver || i == kActivation || i == kScmActivator; };
  h.call = [this](const Call& c, NdrReader& in, NdrWriter& out) {
    return c.iid == kResolver ? resolver(c, in, out) : !allowed(c) ? kAccessDenied : c.iid == kScmActivator ? activate(c, in, out) : activate_old(c, in, out);
  };
  RpcServer::Handler o;
  o.log = log;
  o.knows = [](const Guid&) { return true; };
  o.call = [this](const Call& c, NdrReader& in, NdrWriter& out) { return allowed(c) ? object_call(c, in, out) : kAccessDenied; };
  std::string e;
  for (port_ = kObjectPort; port_ < kObjectPort + 10; ++port_)
    if (e = server_.start(ip, port_, account_, o); e.empty()) break;
  if (!e.empty()) return e;
  if (e = services_.start(ip, kPort, account_, h); !e.empty()) server_.stop();
  return e;
}

void Exporter::stop() {
  services_.stop();
  server_.stop();
  std::map<uint64_t, Entry> gone;
  std::lock_guard<std::mutex> l(m_);
  gone.swap(entries_);
  owner_.clear();
}

bool Exporter::allowed(const Call& c) const {
  if (only_from) return c.peer == only_from;
  return account_.user.empty() || c.signed_in;
}

void Exporter::write_bindings(NdrWriter& w, uint32_t local, bool with_port) const {
  std::vector<uint16_t> v{7};
  for (const char c : sim::ip_text(local) + (with_port ? "[" + std::to_string(port_) + "]" : "")) v.push_back(static_cast<uint16_t>(c));
  v.push_back(0), v.push_back(0);
  const auto security = static_cast<uint16_t>(v.size());
  for (const uint16_t x : {10, 0xffff, 0, 0}) v.push_back(x);  // NTLM, no authorization service, no name
  w.u16(static_cast<uint16_t>(v.size())).u16(security);
  for (const uint16_t x : v) w.u16(x);
}

Guid Exporter::lend(uint64_t oid, const Guid& iid, uint32_t refs) {
  Entry& e = entries_[oid];
  e.used = seconds();
  for (auto& [ipid, i] : e.interfaces)
    if (i.first == iid) return i.second += refs, ipid;
  const Guid ipid = random_guid();
  e.interfaces[ipid] = {iid, refs};
  owner_[ipid] = oid;
  return ipid;
}

Bytes Exporter::give(const std::shared_ptr<Object>& o, const Guid& iid, uint32_t local) {
  std::lock_guard<std::mutex> l(m_);
  uint64_t oid = 0;
  for (const auto& [id, e] : entries_)
    if (e.object == o) oid = id;
  if (!oid) {
    if (!next_) next_ = random64() >> 8;
    oid = ++next_;
    entries_[oid].object = o;
    entries_[oid].oid = oid;
  }
  const Guid ipid = lend(oid, iid, kRefs);
  NdrWriter b;
  write_bindings(b, local, false);
  return write_objref(iid, kRefs, oxid_, oid, ipid, b);
}

void Exporter::forget(const Object* o) {
  std::shared_ptr<Object> last;
  std::lock_guard<std::mutex> l(m_);
  for (auto i = entries_.begin(); i != entries_.end(); ++i)
    if (i->second.object.get() == o) {
      for (const auto& [ipid, x] : i->second.interfaces) owner_.erase(ipid);
      last = std::move(i->second.object);
      entries_.erase(i);
      return;
    }
}

void Exporter::clean() {
  std::vector<std::shared_ptr<Object>> gone;
  std::lock_guard<std::mutex> l(m_);
  const int64_t now = seconds();
  for (auto i = entries_.begin(); i != entries_.end();) {
    if (now - i->second.used < 600) {
      ++i;
      continue;
    }
    for (const auto& [ipid, x] : i->second.interfaces) owner_.erase(ipid);
    gone.push_back(std::move(i->second.object));
    i = entries_.erase(i);
  }
  for (auto i = pings_.begin(); i != pings_.end();) i = std::none_of(i->second.begin(), i->second.end(), [&](uint64_t o) { return entries_.count(o); }) ? pings_.erase(i) : std::next(i);
}

size_t Exporter::objects() const {
  std::lock_guard<std::mutex> l(m_);
  return entries_.size();
}

uint32_t Exporter::resolver(const Call& c, NdrReader& in, NdrWriter& out) {
  const auto bindings = [&](bool port) {
    NdrWriter b;
    write_bindings(b, c.local, port);
    out.ptr().u32(static_cast<uint32_t>(b.b.size() / 2 - 2)).bytes(b.b).align(4);
  };
  switch (c.opnum) {
    case 0:
    case 4: {  // ResolveOxid, ResolveOxid2
      const bool known = in.u64() == oxid_;
      if (known) bindings(true);
      else out.ptr(false);
      out.guid(known ? rem_unknown_ : Guid{}).u32(static_cast<uint32_t>(Level::Integrity));
      if (c.opnum == 4) write_version(out);
      out.u32(known ? 0 : kBadOxid);
      return 0;
    }
    case 1: {  // SimplePing
      const uint64_t set = in.u64();
      std::lock_guard<std::mutex> l(m_);
      const auto s = pings_.find(set);
      if (s != pings_.end())
        for (const uint64_t o : s->second)
          if (const auto e = entries_.find(o); e != entries_.end()) e->second.used = seconds();
      out.u32(s == pings_.end() ? kBadSet : 0);
      return 0;
    }
    case 2: {  // ComplexPing
      uint64_t set = in.u64();
      in.u16();
      const size_t add = in.u16(), del = in.u16();
      std::vector<uint64_t> lists[2];
      for (const int i : {0, 1}) {
        if (!in.ptr()) continue;
        const size_t n = in.count(8);
        if (n != (i ? del : add)) return kBadStub;
        for (size_t k = 0; k < n; ++k) lists[i].push_back(in.u64());
      }
      if (!in.ok()) return kBadStub;
      std::lock_guard<std::mutex> l(m_);
      if (!set && pings_.size() < 256) set = random64();
      auto& s = pings_[set];
      for (const uint64_t o : lists[0])
        if (entries_.count(o)) s.insert(o);
      for (const uint64_t o : lists[1]) s.erase(o);
      for (const uint64_t o : s)
        if (const auto e = entries_.find(o); e != entries_.end()) e->second.used = seconds();
      out.u64(set).u16(0).u32(0);
      return 0;
    }
    case 3: out.u32(0); return 0;  // ServerAlive
    case 5:                        // ServerAlive2
      write_version(out);
      bindings(false);
      out.u32(0).u32(0);
      return 0;
    default: return kBadOpnum;
  }
}

std::vector<Bytes> Exporter::create(const Call& c, const Guid& clsid, const std::vector<Guid>& iids, std::vector<uint32_t>& results) {
  std::vector<Bytes> out(iids.size());
  results.assign(iids.size(), kClassNotRegistered);
  const auto f = classes.find(clsid);
  const std::shared_ptr<Object> o = f == classes.end() ? nullptr : f->second(c);
  if (!o) return out;
  for (size_t i = 0; i < iids.size(); ++i) {
    results[i] = iids[i] == kIUnknown || o->has(iids[i]) ? kOk : kNoInterface;
    if (!results[i]) out[i] = give(o, iids[i], c.local);
  }
  return out;
}

uint32_t Exporter::activate(const Call& c, NdrReader& in, NdrWriter& out) {
  if (c.opnum != 4) {  // only RemoteCreateInstance; a class object alone is of no use to OPC
    if (c.opnum != 3) return kBadOpnum;
    write_that(out);
    out.ptr(false).u32(kClassNotRegistered);
    return 0;
  }
  if (!read_this(in)) return kBadStub;
  if (in.ptr()) read_interface(in);
  if (!in.ptr()) return kBadStub;
  const auto asked = read_properties(read_interface(in));
  const Bytes* info = find(asked, kInstantiation);
  if (!in.ok() || !info) return kBadStub;
  NdrReader r(*info);
  const Guid clsid = r.guid();
  r.u32(), r.u32(), r.u32(), r.u32(), r.u32();
  std::vector<Guid> iids;
  if (r.ptr()) {
    r.u32(), r.u16(), r.u16();
    const size_t n = r.count(16);
    for (size_t i = 0; i < n && i < 32; ++i) iids.push_back(r.guid());
  }
  if (!r.ok() || iids.empty()) return kBadStub;
  std::vector<uint32_t> results;
  const auto refs = create(c, clsid, iids, results);
  const bool any = std::any_of(refs.begin(), refs.end(), [](const Bytes& b) { return !b.empty(); });
  write_that(out);
  if (!any) {
    out.ptr(false).u32(results[0]);
    return 0;
  }
  NdrWriter props;
  const auto n = static_cast<uint32_t>(iids.size());
  props.u32(n).ptr().ptr().ptr().u32(n);
  for (const auto& i : iids) props.guid(i);
  props.u32(n);
  for (const uint32_t h : results) props.u32(h);
  props.u32(n);
  for (const auto& b : refs) props.ptr(!b.empty());
  for (const auto& b : refs)
    if (!b.empty()) props.align(4), write_interface(props, b);
  NdrWriter reply, b;
  write_bindings(b, c.local, true);
  reply.ptr(false).ptr().u64(oxid_).ptr().guid(rem_unknown_).u32(static_cast<uint32_t>(Level::Integrity));
  write_version(reply);
  reply.u32(static_cast<uint32_t>(b.b.size() / 2 - 2)).bytes(b.b);
  const Bytes o = write_properties(kIPropertiesOut, kPropertiesOut, {{kPropertiesOut, serialized(props)}, {kScmReply, serialized(reply)}});
  out.ptr();
  write_interface(out, o);
  const bool all = std::all_of(results.begin(), results.end(), [](uint32_t h) { return h == kOk; });
  out.u32(all ? 0 : 0x00080012);  // CO_S_NOTALLINTERFACES
  return 0;
}

// The call that computers before Windows 2000 made.
uint32_t Exporter::activate_old(const Call& c, NdrReader& in, NdrWriter& out) {
  if (c.opnum != 0) return kBadOpnum;
  if (!read_this(in)) return kBadStub;
  const Guid clsid = in.guid();
  in.unique_wstr();
  if (in.ptr()) read_interface(in);
  in.u32(), in.u32();
  const uint32_t n = in.u32();
  std::vector<Guid> iids;
  if (in.ptr() && in.count(16) == n && n <= 32)
    for (uint32_t i = 0; i < n; ++i) iids.push_back(in.guid());
  if (!in.ok() || iids.empty()) return kBadStub;
  std::vector<uint32_t> results;
  const auto refs = create(c, clsid, iids, results);
  const bool any = std::any_of(refs.begin(), refs.end(), [](const Bytes& b) { return !b.empty(); });
  write_that(out);
  NdrWriter b;
  write_bindings(b, c.local, true);
  out.u64(oxid_).ptr().u32(static_cast<uint32_t>(b.b.size() / 2 - 2)).bytes(b.b).guid(rem_unknown_).u32(static_cast<uint32_t>(Level::Integrity));
  write_version(out);
  out.u32(any ? 0 : results[0]).u32(n);
  for (const auto& r : refs) out.ptr(!r.empty());
  for (const auto& r : refs)
    if (!r.empty()) out.align(4), write_interface(out, r);
  out.u32(n);
  for (const uint32_t h : results) out.u32(h);
  out.u32(0);
  return 0;
}

uint32_t Exporter::object_call(const Call& c, NdrReader& in, NdrWriter& out) {
  if (!read_this(in)) return kBadStub;
  write_that(out);
  if (c.object == rem_unknown_ || c.iid == kRemUnknown || c.iid == kRemUnknown2) return rem_unknown(c, in, out);
  std::shared_ptr<Object> o;
  Guid iid;
  {
    std::lock_guard<std::mutex> l(m_);
    const auto i = owner_.find(c.object);
    if (i == owner_.end()) return kDisconnected;
    Entry& e = entries_[i->second];
    e.used = seconds();
    o = e.object;
    iid = e.interfaces[c.object].first;
  }
  if (iid != c.iid && !o->has(c.iid)) return kNoInterface;
  return o->call(c.iid, c.opnum, c, in, out);
}

uint32_t Exporter::rem_unknown(const Call& c, NdrReader& in, NdrWriter& out) {
  switch (c.opnum) {
    case 3:
    case 6: {  // RemQueryInterface, RemQueryInterface2
      const Guid from = in.guid();
      if (c.opnum == 3) in.u32();
      const size_t n = in.u16();
      if (in.count(16) != n || n > 64) return kBadStub;
      std::vector<Guid> iids(n);
      for (auto& i : iids) i = in.guid();
      if (!in.ok()) return kBadStub;
      std::lock_guard<std::mutex> l(m_);
      const auto o = owner_.find(from);
      std::vector<std::pair<uint32_t, Guid>> found;
      bool any = false;
      for (const auto& i : iids) {
        const bool has = o != owner_.end() && (i == kIUnknown || entries_[o->second].object->has(i));
        found.push_back({has ? kOk : o == owner_.end() ? kNoObject : kNoInterface, has ? lend(o->second, i, kRefs) : Guid{}});
        any |= has;
      }
      const uint64_t oid = o == owner_.end() ? 0 : o->second;
      if (c.opnum == 3) {
        out.ptr().u32(static_cast<uint32_t>(n)).align(8);
        for (const auto& [hr, ipid] : found) out.u32(hr).align(8).u32(0).u32(hr ? 0 : kRefs).u64(hr ? 0 : oxid_).u64(hr ? 0 : oid).guid(ipid);
      } else {
        out.u32(static_cast<uint32_t>(n));
        for (const auto& f : found) out.u32(f.first);
        out.u32(static_cast<uint32_t>(n));
        for (const auto& f : found) out.ptr(!f.first);
        NdrWriter b;
        write_bindings(b, c.local, false);
        for (size_t i = 0; i < n; ++i)
          if (!found[i].first) out.align(4), write_interface(out, write_objref(iids[i], kRefs, oxid_, oid, found[i].second, b));
      }
      const bool all = std::all_of(found.begin(), found.end(), [](const auto& f) { return !f.first; });
      out.u32(all ? kOk : any ? kFalse : found.empty() ? kInvalidArg : found[0].first);
      return 0;
    }
    case 4:
    case 5: {  // RemAddRef, RemRelease
      const size_t n = in.u16();
      if (in.count(24) != n) return kBadStub;
      std::vector<uint32_t> results;
      std::vector<std::shared_ptr<Object>> gone;  // ends after the lock
      std::unique_lock<std::mutex> l(m_);
      for (size_t k = 0; k < n; ++k) {
        const Guid ipid = in.guid();
        const uint32_t refs = in.u32() + in.u32();
        const auto o = owner_.find(ipid);
        results.push_back(o == owner_.end() ? kNoObject : kOk);
        if (o == owner_.end() || !in.ok()) continue;
        const uint64_t oid = o->second;
        Entry& e = entries_[oid];
        auto& held = e.interfaces[ipid].second;
        if (c.opnum == 4) {
          held += refs;
          continue;
        }
        held -= std::min(held, refs);
        if (std::any_of(e.interfaces.begin(), e.interfaces.end(), [](const auto& i) { return i.second.second > 0; })) continue;
        for (const auto& [id, i] : e.interfaces) owner_.erase(id);
        gone.push_back(std::move(e.object));
        entries_.erase(oid);
      }
      l.unlock();
      gone.clear();
      if (c.opnum == 4) {
        out.u32(static_cast<uint32_t>(n));
        for (const uint32_t r : results) out.u32(r);
      }
      out.u32(0);
      return 0;
    }
    default: return kBadOpnum;
  }
}

// ---- Objects on another computer

Remote::~Remote() { drop(); }

void Remote::drop() {
  rpc_.close();
  pinger_.close();
  oids_.clear();
  set_ = 0, round_ = 0;
}

void Remote::cancel() {
  rpc_.cancel();
  pinger_.cancel();
}

std::string Remote::reach(const std::vector<Binding>& at, uint32_t hint) {
  const int port = port_of(at, ip_);
  if (!port) return "The other computer did not tell its port";
  const Level level = hint == 6 ? Level::Privacy : account_.user.empty() && hint <= 1 ? Level::None : Level::Integrity;
  if (const std::string e = rpc_.connect(ip_, port, account_, level, kRemUnknown, timeout_ms_); !e.empty())
    return e == "No answer" ? "Port " + std::to_string(port) + " does not answer: check the Windows firewall" : e;
  next_ping_ = seconds() + 110;
  return "";
}

std::string Remote::activate(uint32_t ip, const Account& a, const Guid& clsid, const std::vector<Guid>& iids, std::vector<Ref>& refs, int timeout_ms) {
  drop();
  account_ = a;
  ip_ = ip;
  timeout_ms_ = timeout_ms;
  RpcClient scm;
  if (const std::string e = scm.connect(ip, kPort, a, Level::Integrity, kScmActivator, timeout_ms); !e.empty()) return e;
  local_ = scm.local();
  NdrWriter inst;
  const auto n = static_cast<uint32_t>(iids.size());
  inst.guid(clsid).u32(0x10).u32(0).i32(0).u32(n).u32(0).ptr();
  const size_t size_at = inst.b.size();
  inst.u32(0);
  write_version(inst);
  inst.u32(n);
  for (const auto& i : iids) inst.guid(i);
  Bytes first = serialized(inst);
  for (int i = 0; i < 4; ++i) first[16 + size_at + static_cast<size_t>(i)] = static_cast<uint8_t>(first.size() >> 8 * i);
  NdrWriter context, place, request;
  context.u32(0).u32(0).u32(0).u32(0).ptr(false).ptr(false);
  place.ptr(false).u32(0).u32(0).u32(0);
  request.ptr(false).ptr().u32(2).u16(1).ptr().u32(1).u16(7);
  NdrWriter w;
  write_this(w);
  w.ptr(false).ptr();
  write_interface(w, write_properties(kIPropertiesIn, kPropertiesIn, {{kInstantiation, first}, {kContextInfo, serialized(context)}, {kLocation, serialized(place)}, {kScmRequest, serialized(request)}}));
  const Reply r = scm.call(kScmActivator, nullptr, 4, w.b);
  if (!r.error.empty()) return r.error;
  NdrReader in(r.stub);
  read_that(in);
  Bytes o;
  if (in.ptr()) o = read_interface(in);
  const uint32_t hr = in.u32();
  if (!in.ok()) return "An unexpected answer";
  if (failed(hr) || o.empty()) return hresult_text(failed(hr) ? hr : kUnexpected);
  const auto props = read_properties(o);
  const Bytes *data = find(props, kPropertiesOut), *reply = find(props, kScmReply);
  if (!data || !reply) return "An unexpected answer";
  NdrReader p(*data);
  const uint32_t count = p.u32();
  if (count != n) return "An unexpected answer";
  const bool ids = p.ptr(), results = p.ptr(), pointers = p.ptr();
  if (ids) p.skip(4 + 16 * count);
  if (results) p.skip(4 + 4 * count);
  refs.assign(n, Ref{});
  if (pointers && p.count(4) == count) {
    std::vector<bool> there;
    for (uint32_t i = 0; i < count; ++i) there.push_back(p.ptr());
    for (uint32_t i = 0; i < count; ++i) {
      if (!there[i]) continue;
      p.align(4);
      if (read_objref(read_interface(p), refs[i])) oids_.insert(refs[i].oid);
    }
  }
  NdrReader s(*reply);
  s.ptr();
  if (!s.ptr()) return "An unexpected answer";
  oxid_ = s.u64();
  const bool at = s.ptr();
  rem_unknown_ = s.guid();
  const uint32_t hint = s.u32();
  s.u16(), s.u16(), s.u32();
  if (!at || !p.ok()) return "An unexpected answer";
  const auto bindings = read_bindings(s);
  if (!s.ok()) return "An unexpected answer";
  return reach(bindings, hint);
}

std::string Remote::attach(uint32_t ip, const Account& a, const Ref& r, int timeout_ms) {
  drop();
  account_ = a;
  ip_ = ip;
  timeout_ms_ = timeout_ms;
  RpcClient c;
  const int port = port_of(r.at, ip);
  if (const std::string e = c.connect(ip, port ? port : kPort, a, Level::None, kResolver, timeout_ms); !e.empty()) return e;
  local_ = c.local();
  NdrWriter w;
  w.u64(r.oxid).u16(1).u32(1).u16(7);
  const Reply out = c.call(kResolver, nullptr, 4, w.b);
  if (!out.error.empty()) return out.error;
  NdrReader in(out.stub);
  std::vector<Binding> at;
  if (in.ptr()) {
    in.u32();
    at = read_bindings(in);
  }
  rem_unknown_ = in.guid();
  const uint32_t hint = in.u32();
  in.align(4), in.u16(), in.u16();
  const uint32_t e = in.u32();
  if (!in.ok()) return "An unexpected answer";
  if (e) return "The object is gone";
  oxid_ = r.oxid;
  oids_.insert(r.oid);
  return reach(at, hint);
}

Reply Remote::call(const Ref& r, uint16_t opnum, const NdrWriter& args) {
  // The arguments were aligned from their own start, and the header in front is 32 bytes long.
  NdrWriter w;
  write_this(w);
  w.bytes(args.b);
  Reply out = rpc_.call(r.iid, &r.ipid, opnum, w.b);
  if (!out.error.empty()) return out;
  NdrReader in(out.stub);
  if (!read_that(in)) return out.error = "An unexpected answer", out;
  out.from = in.pos();
  return out;
}

bool Remote::query(const Ref& r, const Guid& iid, Ref& found) {
  NdrWriter w;
  w.guid(r.ipid).u32(kRefs).u16(1).u32(1).guid(iid);
  const Reply out = call({kRemUnknown, rem_unknown_, 0, 0, {}}, 3, w);
  if (!out.error.empty()) return false;
  NdrReader in = out.read();
  if (!in.ptr() || in.u32() != 1) return false;
  in.align(8);
  const uint32_t hr = in.u32();
  in.align(8);
  in.u32(), in.u32();
  found.iid = iid;
  found.oxid = in.u64(), found.oid = in.u64(), found.ipid = in.guid();
  return in.ok() && !failed(hr) && found;
}

void Remote::release(const Ref& r) {
  if (!r || !connected()) return;
  NdrWriter w;
  w.u16(1).u32(1).guid(r.ipid).u32(kRefs).u32(0);
  call({kRemUnknown, rem_unknown_, 0, 0, {}}, 5, w);
}

void Remote::keep_alive() {
  if (seconds() < next_ping_ || !connected()) return;
  next_ping_ = seconds() + 110;
  if (!pinger_.connected() && !pinger_.connect(ip_, kPort, account_, Level::None, kResolver, timeout_ms_).empty()) return;
  NdrWriter w;
  if (set_) {
    w.u64(set_);
    const Reply r = pinger_.call(kResolver, nullptr, 1, w.b);
    NdrReader in(r.stub);
    if (r.error.empty() && in.u32() == 0) return;
    set_ = 0;
    w = {};
  }
  w.u64(0).u16(++round_).u16(static_cast<uint16_t>(oids_.size())).u16(0).ptr();
  w.u32(static_cast<uint32_t>(oids_.size()));
  for (const uint64_t o : oids_) w.u64(o);
  w.ptr(false);
  const Reply r = pinger_.call(kResolver, nullptr, 2, w.b);
  NdrReader in(r.stub);
  if (r.error.empty()) set_ = in.u64();
}

}  // namespace fieldrack::dcom
