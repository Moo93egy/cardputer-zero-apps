#include "opcda/common.h"

#include <sys/time.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <limits>

namespace fieldrack::opcda {

using namespace dcom;

namespace iid {
const Guid kServer = guid("39c13a4d-011e-11d0-9675-0020afd8adb3"), kBrowse = guid("39c13a4f-011e-11d0-9675-0020afd8adb3"),
           kGroupState = guid("39c13a50-011e-11d0-9675-0020afd8adb3"), kSyncIo = guid("39c13a52-011e-11d0-9675-0020afd8adb3"),
           kItemMgt = guid("39c13a54-011e-11d0-9675-0020afd8adb3"), kItemAttributes = guid("39c13a55-011e-11d0-9675-0020afd8adb3"),
           kDataCallback = guid("39c13a70-011e-11d0-9675-0020afd8adb3"), kAsyncIo2 = guid("39c13a71-011e-11d0-9675-0020afd8adb3"),
           kProperties = guid("39c13a72-011e-11d0-9675-0020afd8adb3"), kCommon = guid("F31DFDE2-07B6-11d2-B2D8-0060083BA1FB"),
           kShutdown = guid("F31DFDE1-07B6-11d2-B2D8-0060083BA1FB"), kServerList = guid("13486D50-4821-11D2-A494-3CB306C10000"),
           kServerList2 = guid("9DD0B56C-AD9E-43EE-8305-487F3188BF7A"), kPointContainer = guid("B196B284-BAB4-101A-B69C-00AA00341D07"),
           kPoint = guid("B196B286-BAB4-101A-B69C-00AA00341D07"), kEnumString = guid("00000101-0000-0000-C000-000000000046"),
           kEnumGuid = guid("0002E000-0000-0000-C000-000000000046"), kOpcEnumGuid = guid("55C382C8-21C7-4E88-96C1-BECFB1E3F483"),
           kEventServer = guid("65168851-5783-11D1-84A0-00608CB8A7E9"), kSubscription = guid("65168855-5783-11D1-84A0-00608CB8A7E9"),
           kAreaBrowser = guid("65168857-5783-11D1-84A0-00608CB8A7E9"), kEventSink = guid("6516885F-5783-11D1-84A0-00608CB8A7E9");
}  // namespace iid
const Guid kOpcEnum = guid("13486D51-4821-11D2-A494-3CB306C10000"), kCategoryDa1 = guid("63D5F430-CFE4-11d1-B2C8-0060083BA1FB"),
           kCategoryDa2 = guid("63D5F432-CFE4-11d1-B2C8-0060083BA1FB"), kCategoryDa3 = guid("CC603642-66D7-48f1-B69A-B625E73652D7"),
           kCategoryAe = guid("58E13251-AC87-11d1-84D5-00608CB8A7E9");

std::string error_text(uint32_t hr) {
  switch (hr) {
    case kInvalidHandle: return "The server forgot this item";
    case kBadType: return "The server can't convert this value";
    case kBadRights: return "The server does not allow this access";
    case kUnknownItem: return "The server does not know this item";
    case kInvalidItem: return "The server does not accept this item ID";
    case kRange: return "The value is out of range";
    case kInvalidFilter: return "The server does not accept this filter";
    case kDuplicateName: return "This name is taken";
    case 0x00040200: return "Somebody acknowledged it before";
    case 0xC0040204: return "The alarm has changed since";
    case kNoConnection: return "No connection for the answers";
    case kAdviseLimit: return "The server takes no more connections";
    case kCannotConnect: return "The server could not call back";
    default: return hresult_text(hr);
  }
}

std::string quality_text(uint16_t q) {
  switch (q & 0xfc) {
    case 0x04: return "Bad: configuration error";
    case 0x08: return "Bad: not connected";
    case 0x0c: return "Bad: device failure";
    case 0x10: return "Bad: sensor failure";
    case 0x14: return "Bad: last known value";
    case 0x18: return "Bad: no communication";
    case 0x1c: return "Bad: out of service";
    default: return (q & 0xc0) == 0xc0 ? "Good" : (q & 0xc0) == 0x40 ? "Uncertain" : "Bad";
  }
}

bool Variant::number() const {
  switch (type) {
    case kI2: case kI4: case kR4: case kR8: case kCurrency: case kBool: case kI1: case kUi1: case kUi2: case kUi4: case kI8: case kUi8: case kInt: case kUint: return true;
    default: return false;
  }
}

uint16_t variant_type(sim::Type t) {
  constexpr uint16_t kTypes[] = {kBool, kUi1, kI1, kUi2, kI2, kUi4, kI4, kR4, kR8};
  return kTypes[static_cast<int>(t)];
}
bool signal_type(uint16_t type, sim::Type& out) {
  using sim::Type;
  switch (type) {
    case kBool: return out = Type::Bool, true;
    case kUi1: return out = Type::U8, true;
    case kI1: return out = Type::I8, true;
    case kUi2: return out = Type::U16, true;
    case kI2: return out = Type::I16, true;
    case kUi4: case kUint: return out = Type::U32, true;
    case kI4: case kInt: return out = Type::I32, true;
    case kR4: return out = Type::F32, true;
    case kR8: case kCurrency: case kI8: case kUi8: return out = Type::F64, true;
    default: return false;
  }
}

std::string text_of(const Variant& v) {
  if (!v.number()) return v.text;
  sim::Signal s;
  signal_type(v.type, s.type);
  return sim::value_text(s, v.v);
}
Variant from_text(const std::string& s) { return {kBstr, 0, s}; }

bool convert(double v, uint16_t type, Variant& out) {
  double lo = 0, hi = 0;
  out = {type, v, ""};
  switch (type) {
    case kBool: return out.v = v != 0, true;
    case kR4: return out.v = std::clamp<double>(v, -std::numeric_limits<float>::max(), std::numeric_limits<float>::max()), true;
    case kR8: return true;
    case kBstr: {
      char b[40];
      std::snprintf(b, sizeof b, "%.12g", v);
      return out.text = b, true;
    }
    case kI1: lo = -128, hi = 127; break;
    case kUi1: hi = 255; break;
    case kI2: lo = -32768, hi = 32767; break;
    case kUi2: hi = 65535; break;
    case kI4: case kInt: lo = -2147483648.0, hi = 2147483647.0; break;
    case kUi4: case kUint: hi = 4294967295.0; break;
    case kI8: lo = -9007199254740992.0, hi = 9007199254740992.0; break;
    case kUi8: hi = 9007199254740992.0; break;
    case kCurrency: return out.v = std::clamp(v, -9e14, 9e14), true;
    default: return false;
  }
  out.v = std::isnan(v) ? 0 : std::clamp(std::round(v), lo, hi);
  return true;
}

namespace {

void write_bstr(NdrWriter& w, const std::string& s) {
  const std::u16string u = to_utf16(s);
  const auto n = static_cast<uint32_t>(u.size());
  w.u32(n).u32(2 * n).u32(n);
  for (const char16_t c : u) w.u16(c);
}
std::string read_bstr(NdrReader& r) {
  r.u32();
  r.u32();
  const size_t n = r.count(2);
  std::u16string s;
  for (size_t i = 0; i < n; ++i) s += static_cast<char16_t>(r.u16());
  return to_utf8(s);
}

std::string number_text(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.7g", v);
  return b;
}
std::string date_text(double days) {
  if (!(std::fabs(days) < 3e6)) return "no date";
  const auto t = static_cast<time_t>(std::llround((days - 25569) * 86400));  // days since 30 December 1899
  tm d{};
  gmtime_r(&t, &d);
  char b[40];
  std::strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &d);
  return b;
}

double scalar(NdrReader& r, uint16_t type) {
  switch (type) {
    case kI2: return static_cast<int16_t>(r.u16());
    case kBool: return r.u16() ? 1 : 0;
    case kUi2: return r.u16();
    case kI4: case kInt: case kError: return r.i32();
    case kUi4: case kUint: return r.u32();
    case kR4: return r.f32();
    case kR8: case kDate: return r.f64();
    case kCurrency: return static_cast<double>(static_cast<int64_t>(r.u64())) / 10000;
    case kI1: return static_cast<int8_t>(r.u8());
    case kUi1: return r.u8();
    case kI8: return static_cast<double>(static_cast<int64_t>(r.u64()));
    case kUi8: return static_cast<double>(r.u64());
    default: return r.fail(), 0;
  }
}

// A SAFEARRAY as text: "[1, 2, 3]".
std::string read_array(NdrReader& r, uint16_t type, int depth) {
  if (!r.ptr() || !r.ptr()) return "[]";
  const size_t dims = r.u32();
  r.u16(), r.u16(), r.u32(), r.u32();
  const uint32_t kind = r.u32();
  const size_t n = r.u32();
  const bool there = r.ptr();
  r.align(4);
  if (dims > 16) return r.fail(), "";
  for (size_t i = 0; i < dims; ++i) r.u32(), r.u32();
  if (!there) return "[]";
  std::string out = "[";
  const auto put = [&](size_t i, const std::string& s) {
    if (i < 8) out += (i ? ", " : "") + s;
    else if (i == 8) out += ", ...";
  };
  if (kind == 8 || kind == 12) {  // texts, VARIANTs
    if (r.count(4) != n) return r.fail(), "";
    std::vector<bool> ptrs;
    for (size_t i = 0; i < n && r.ok(); ++i) ptrs.push_back(r.ptr());
    for (size_t i = 0; i < ptrs.size() && r.ok(); ++i) {
      if (!ptrs[i]) put(i, "");
      else if (kind == 8) put(i, read_bstr(r));
      else if (depth > 3) return r.fail(), "";
      else {
        const Variant v = read_body(r);
        put(i, v.number() ? number_text(v.v) : v.text);
      }
    }
  } else if (kind == 16 || kind == 2 || kind == 3 || kind == 20) {
    if (r.count(kind == 16 ? 1 : kind == 2 ? 2 : kind == 3 ? 4 : 8) != n) return r.fail(), "";
    for (size_t i = 0; i < n && r.ok(); ++i) {
      const double v = scalar(r, type);
      put(i, type == kDate ? date_text(v) : number_text(v));
    }
  } else {
    r.fail();
  }
  return out + "]";
}

}  // namespace

void write_body(NdrWriter& w, const Variant& v) {
  w.align(8);
  const size_t start = w.b.size();
  w.u32(0).u32(0).u16(v.type).u16(0).u16(0).u16(0).u32(v.type);
  switch (v.type) {
    case kI2: w.u16(static_cast<uint16_t>(static_cast<int16_t>(v.v))); break;
    case kBool: w.u16(v.v != 0 ? 0xffff : 0); break;
    case kUi2: w.u16(static_cast<uint16_t>(v.v)); break;
    case kI4: case kInt: case kError: w.i32(static_cast<int32_t>(v.v)); break;
    case kUi4: case kUint: w.u32(static_cast<uint32_t>(v.v)); break;
    case kR4: w.f32(static_cast<float>(v.v)); break;
    case kR8: case kDate: w.f64(v.v); break;
    case kCurrency: w.u64(static_cast<uint64_t>(std::llround(v.v * 10000))); break;
    case kI1: w.u8(static_cast<uint8_t>(static_cast<int8_t>(v.v))); break;
    case kUi1: w.u8(static_cast<uint8_t>(v.v)); break;
    case kI8: w.u64(static_cast<uint64_t>(static_cast<int64_t>(v.v))); break;
    case kUi8: w.u64(static_cast<uint64_t>(v.v)); break;
    case kBstr: w.ptr(), write_bstr(w, v.text); break;
    default: break;
  }
  w.set32(start, static_cast<uint32_t>((w.b.size() - start + 7) / 8));
}

Variant read_body(NdrReader& r) {
  static thread_local int depth = 0;
  r.align(8);
  r.u32(), r.u32();
  Variant v;
  v.type = r.u16();
  r.u16(), r.u16(), r.u16();
  r.u32();
  if (v.type & kArray) {
    ++depth;
    v.text = read_array(r, v.type & 0xfff, depth);
    --depth;
  } else if (v.type == kBstr) {
    if (r.ptr()) v.text = read_bstr(r);
  } else if (v.type == kEmpty || v.type == kNull) {
    v.text = "empty";
  } else {
    v.v = scalar(r, v.type);
    if (v.type == kDate) v.text = date_text(v.v);
    else if (v.type == kError) v.text = error_text(static_cast<uint32_t>(static_cast<int64_t>(v.v)));
  }
  return v;
}

void write_variants(NdrWriter& w, const std::vector<Variant>& v) {
  w.u32(static_cast<uint32_t>(v.size()));
  for (size_t i = 0; i < v.size(); ++i) w.ptr();
  for (const auto& x : v) write_body(w, x);
}

uint64_t file_time_now() {
  timeval t{};
  gettimeofday(&t, nullptr);
  return (static_cast<uint64_t>(t.tv_sec) + 11644473600ull) * 10000000ull + static_cast<uint64_t>(t.tv_usec) * 10;
}
void write_time(NdrWriter& w, uint64_t t) { w.u32(static_cast<uint32_t>(t)).u32(static_cast<uint32_t>(t >> 32)); }
uint64_t read_time(NdrReader& r) {
  const uint64_t low = r.u32();
  return low | static_cast<uint64_t>(r.u32()) << 32;
}
std::string time_text(uint64_t f) {
  const auto t = static_cast<time_t>(f / 10000000ull) - 11644473600;
  if (t < 0) return "";
  tm d{};
  localtime_r(&t, &d);
  char b[40], all[48];
  std::strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &d);
  std::snprintf(all, sizeof all, "%s.%03d", b, static_cast<int>(f / 10000 % 1000));
  return all;
}

void write_list(NdrWriter& w, const std::vector<uint32_t>& v) {
  w.ptr().u32(static_cast<uint32_t>(v.size()));
  for (const uint32_t x : v) w.u32(x);
}
std::vector<uint32_t> read_list(NdrReader& r) {
  std::vector<uint32_t> v(r.count(4));
  for (auto& x : v) x = r.u32();
  return v;
}

namespace {
// IEnumString, IEnumGUID and OPC's own list of GUIDs: they only differ in what they carry.
template <class T>
class Enum : public Object, public std::enable_shared_from_this<Enum<T>> {
 public:
  explicit Enum(std::vector<T> v) : v_(std::move(v)) {}
  bool has(const Guid& i) const override {
    if constexpr (std::is_same_v<T, Guid>) return i == iid::kEnumGuid || i == iid::kOpcEnumGuid;
    else return i == iid::kEnumString;
  }
  uint32_t call(const Guid&, uint16_t op, const Call&, NdrReader& in, NdrWriter& out) override {
    std::lock_guard<std::mutex> l(m_);
    if (op == 3) {
      const uint32_t want = in.u32();
      const auto n = static_cast<uint32_t>(std::min<size_t>(want, v_.size() - at_));
      out.u32(want).u32(0).u32(n);
      if constexpr (std::is_same_v<T, Guid>) {
        for (uint32_t i = 0; i < n; ++i) out.guid(v_[at_ + i]);
      } else {
        for (uint32_t i = 0; i < n; ++i) out.ptr();
        for (uint32_t i = 0; i < n; ++i) out.wstr(v_[at_ + i]);
      }
      at_ += n;
      out.u32(n).u32(n == want ? kOk : kFalse);
    } else if (op == 4) {
      const uint32_t n = in.u32();
      const bool all = n <= v_.size() - at_;
      at_ = all ? at_ + n : v_.size();
      out.u32(all ? kOk : kFalse);
    } else if (op == 5) {
      at_ = 0;
      out.u32(kOk);
    } else if (op == 6) {
      out.ptr(false).u32(kNotImplemented);
    } else {
      return kBadOpnum;
    }
    return 0;
  }

 private:
  std::mutex m_;
  std::vector<T> v_;
  size_t at_ = 0;
};
}  // namespace

std::shared_ptr<Object> make_enum(std::vector<std::string> v) { return std::make_shared<Enum<std::string>>(std::move(v)); }
std::shared_ptr<Object> make_enum(std::vector<Guid> v) { return std::make_shared<Enum<Guid>>(std::move(v)); }

bool read_strings(Remote& c, const Ref& list, std::vector<std::string>& out, size_t most) {
  while (out.size() < most) {
    NdrWriter w;
    w.u32(100);
    const Reply r = c.call(list, 3, w);
    if (!r.error.empty()) return false;
    NdrReader in = r.read();
    in.u32(), in.u32();
    const size_t n = in.count(4);
    std::vector<bool> there;
    for (size_t i = 0; i < n; ++i) there.push_back(in.ptr());
    for (const bool t : there) out.push_back(t ? in.wstr() : "");
    const uint32_t got = in.u32(), hr = in.u32();
    if (!in.ok() || failed(hr)) return false;
    if (hr || !got) return true;
  }
  return true;
}

bool read_guids(Remote& c, const Ref& list, std::vector<Guid>& out) {
  while (out.size() < 500) {
    NdrWriter w;
    w.u32(50);
    const Reply r = c.call(list, 3, w);
    if (!r.error.empty()) return false;
    NdrReader in = r.read();
    in.u32(), in.u32();
    const size_t n = in.count(16);
    for (size_t i = 0; i < n; ++i) out.push_back(in.guid());
    const uint32_t got = in.u32(), hr = in.u32();
    if (!in.ok() || failed(hr)) return false;
    if (hr || !got) return true;
  }
  return true;
}

Account account(const sim::Profile& p) {
  Account a{p.user, p.password, ""};
  if (const auto at = p.user.find('\\'); at != p.user.npos) a.domain = p.user.substr(0, at), a.user = p.user.substr(at + 1);
  if (a.domain == ".") a.domain.clear();
  return a;
}
bool host(const sim::Profile& p, uint32_t& ip) { return sim::parse_ip(p.server_ip, ip); }

void write_pointer(NdrWriter& w, const Bytes& o) {
  w.ptr(!o.empty());
  if (!o.empty()) write_interface(w, o);
}
bool read_pointer(NdrReader& r, Ref& out) { return r.ptr() && read_objref(read_interface(r), out) && r.ok(); }

}  // namespace fieldrack::opcda
