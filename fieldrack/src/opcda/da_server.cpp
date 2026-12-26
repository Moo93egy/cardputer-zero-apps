// The OPC DA server: version 2.05a, with the signals in one flat list. Windows programs find it with
// OPCEnum, add groups with items, and get changed values called back.
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <thread>

#include "net/net.h"
#include "opcda/common.h"
#include "opcda/engines.h"

namespace fieldrack::opcda {

using namespace dcom;
using namespace sim;

namespace {

const Guid kClass = guid("8E4C51B6-3F0D-4B7E-9C1A-46524B530401");  // our own number for this server
const char* const kProgId = "FieldRack.Simulator.1";
const char* const kTitle = "FieldRack signal simulator";

constexpr uint16_t kGood = 0xC0, kDeviceFailure = 0x0C, kLastUsable = 0x44;
enum Fault { kNone, kBad, kUncertain, kRefuse, kSilent };

// The signals, shared by all objects. Each change of a value gets a new number.
struct Core {
  std::mutex m;
  std::vector<Signal> signals;
  std::vector<double> values;
  std::vector<uint64_t> times, changes;
  std::map<std::string, size_t> index;
  uint64_t change = 0, reads = 0, writes = 0, calls_back = 0;
  uint64_t started = 0;
  std::atomic<int> fault{0};
  std::atomic<bool> running{true};
  std::atomic<int> groups{0};
  Account user;
  Exporter* exporter = nullptr;
  EventLog* log = nullptr;

  static std::string id(const Signal& s) { return s.node.empty() ? s.name : s.node; }
  void set(size_t i, double v) {  // with the lock held
    if (values[i] == v) return;
    values[i] = v;
    times[i] = file_time_now();
    changes[i] = ++change;
  }
  void list(std::vector<Signal> s, std::vector<double> v) {
    signals = std::move(s);
    values = std::move(v);
    times.assign(values.size(), file_time_now());
    changes.assign(values.size(), ++change);
    index.clear();
    for (size_t i = 0; i < signals.size(); ++i) index.emplace(id(signals[i]), i);
  }
  void touch() {  // everybody gets everything again
    std::lock_guard<std::mutex> l(m);
    ++change;
    std::fill(changes.begin(), changes.end(), change);
  }
  uint16_t quality() const { return fault == kBad ? kDeviceFailure : fault == kUncertain ? kLastUsable : kGood; }
  void hang() const {
    while (running && fault == kSilent) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
};
using CorePtr = std::shared_ptr<Core>;

struct Item {
  std::string id;
  uint32_t client = 0;
  bool active = true;
  uint16_t type = kEmpty;   // asked for; empty: as it is
  uint64_t sent = 0;        // the change that the client got last
};
struct Reading {
  Variant value;
  uint16_t quality = 0;
  uint64_t time = 0, change = 0;
  uint32_t error = kOk;
};

Reading read(Core& c, const Item& i) {  // with the core's lock held
  Reading r;
  const auto at = c.index.find(i.id);
  if (at == c.index.end()) return r.error = kUnknownItem, r;
  const size_t k = at->second;
  r.quality = c.quality();
  r.time = c.times[k], r.change = c.changes[k];
  if (!convert(c.values[k], i.type == kEmpty ? variant_type(c.signals[k].type) : i.type, r.value)) r.error = kBadType, r.quality = 0;
  return r;
}
uint32_t write(Core& c, const std::string& id, const Variant& v) {
  std::string line;
  {
    std::lock_guard<std::mutex> l(c.m);
    const auto at = c.index.find(id);
    if (at == c.index.end()) return kUnknownItem;
    const Signal& s = c.signals[at->second];
    if (s.area != Area::OpcWrite || c.fault == kRefuse) return kBadRights;
    double x = v.v;
    if (!v.number() && (v.type != kBstr || !parse_value(v.text, x))) return kBadType;
    if (!check_value(s, x).empty()) return kRange;
    c.set(at->second, x);
    ++c.writes;
    line = "Client wrote " + s.name + " = " + value_text(s, x);
  }
  c.log->add(line);
  return kOk;
}

// A client's object that takes calls from us. It has a thread of its own, so a slow client holds up nobody.
class Sink {
 public:
  // Fills in the calls that are due and says how long it may sleep, in ms.
  using Due = std::function<int(std::vector<std::pair<uint16_t, NdrWriter>>&)>;
  Sink(CorePtr c, Due due) : core_(std::move(c)), due_(std::move(due)) {}
  ~Sink() {
    {
      std::lock_guard<std::mutex> l(m_);
      quit_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
  }
  std::string open(uint32_t peer, const Ref& r) {
    ref_ = r;
    if (const std::string e = remote_.attach(peer, core_->user, r, 4000); !e.empty()) return e;
    thread_ = std::thread([this] { loop(); });
    return "";
  }
  void wake() {
    std::lock_guard<std::mutex> l(m_);
    now_ = true;
    wake_.notify_all();
  }
  bool dead() const { return dead_; }

 private:
  void loop() {
    int sleep = 0;
    for (;;) {
      {
        std::unique_lock<std::mutex> l(m_);
        wake_.wait_for(l, std::chrono::milliseconds(std::clamp(sleep, 1, 1000)), [this] { return quit_ || now_; });
        now_ = false;
        if (quit_) break;
      }
      std::vector<std::pair<uint16_t, NdrWriter>> calls;
      sleep = due_(calls);
      for (const auto& [op, args] : calls) {
        const Reply r = remote_.call(ref_, op, args);
        if (r.error.empty()) {
          std::lock_guard<std::mutex> l(core_->m);
          ++core_->calls_back;
        } else if (!remote_.connected() || r.fault == 0x80010108 || r.fault == 0x80010114) {
          core_->log->add("A client no longer takes values: " + r.error);
          dead_ = true;
          return;
        }
      }
      remote_.keep_alive();
    }
    remote_.release(ref_);
  }
  CorePtr core_;
  Due due_;
  Ref ref_;
  Remote remote_;
  std::thread thread_;
  std::mutex m_;
  std::condition_variable wake_;
  bool quit_ = false, now_ = false;
  std::atomic<bool> dead_{false};
};

// IConnectionPoint for one kind of callback.
class Point : public Object {
 public:
  using Take = std::function<uint32_t(const Call&, const Ref&, uint32_t& cookie)>;
  Point(const Guid& kind, Take take, std::function<bool(uint32_t)> drop) : kind_(kind), take_(std::move(take)), drop_(std::move(drop)) {}
  bool has(const Guid& i) const override { return i == iid::kPoint; }
  uint32_t call(const Guid&, uint16_t op, const Call& c, NdrReader& in, NdrWriter& out) override {
    switch (op) {
      case 3: out.guid(kind_).u32(kOk); return 0;
      case 4: out.ptr(false).u32(kNotImplemented); return 0;
      case 5: {
        Ref r;
        if (!read_pointer(in, r)) return out.u32(0).u32(kPointer), 0;
        r.iid = kind_;
        uint32_t cookie = 0;
        const uint32_t hr = take_(c, r, cookie);
        out.u32(cookie).u32(hr);
        return 0;
      }
      case 6: out.u32(drop_(in.u32()) ? kOk : kNoConnection); return 0;
      case 7: out.ptr(false).u32(kNotImplemented); return 0;
      default: return kBadOpnum;
    }
  }

 private:
  Guid kind_;
  Take take_;
  std::function<bool(uint32_t)> drop_;
};

// IConnectionPointContainer, the same for the server and its groups.
uint32_t container(uint16_t op, const Call& c, NdrReader& in, NdrWriter& out, const Guid& kind, const std::shared_ptr<Point>& p, Exporter& e) {
  if (op == 3) return out.ptr(false).u32(kNotImplemented), 0;
  if (op != 4) return kBadOpnum;
  const bool known = in.guid() == kind;
  write_pointer(out, known ? e.give(p, iid::kPoint, c.local) : Bytes{});
  out.u32(known ? kOk : kNoConnection);
  return 0;
}

struct ItemDef {
  std::string id;
  bool active = true;
  uint32_t client = 0;
  uint16_t type = 0;
};
std::vector<ItemDef> read_items(NdrReader& in) {
  std::vector<ItemDef> v(in.count(28));
  std::vector<std::array<bool, 3>> there(v.size());
  for (size_t i = 0; i < v.size(); ++i) {
    there[i][0] = in.ptr(), there[i][1] = in.ptr();
    v[i].active = in.u32() != 0;
    v[i].client = in.u32();
    in.u32();
    there[i][2] = in.ptr();
    v[i].type = in.u16();
    in.u16();
  }
  for (size_t i = 0; i < v.size(); ++i) {
    if (there[i][0]) in.wstr();
    if (there[i][1]) v[i].id = in.wstr();
    if (there[i][2]) in.skip(in.count(1));
  }
  return v;
}

class Group : public Object, public std::enable_shared_from_this<Group> {
 public:
  Group(CorePtr c, std::string name, uint32_t handle) : core_(std::move(c)), name_(std::move(name)), handle_(handle) { ++core_->groups; }
  ~Group() override {
    close();
    --core_->groups;
  }
  void init() {
    std::weak_ptr<Group> w = weak_from_this();
    point_ = std::make_shared<Point>(
        iid::kDataCallback, [w](const Call& c, const Ref& r, uint32_t& cookie) { const auto g = w.lock(); return g ? g->advise(c, r, cookie) : kFail; },
        [w](uint32_t cookie) { const auto g = w.lock(); return g && g->unadvise(cookie); });
  }
  void close() {
    std::shared_ptr<Sink> last;  // its thread may wait for our lock, so it ends after that
    std::lock_guard<std::mutex> l(m_);
    last = std::move(sink_);
  }

  bool has(const Guid& i) const override {
    return i == iid::kItemMgt || i == iid::kGroupState || i == iid::kSyncIo || i == iid::kAsyncIo2 || i == iid::kPointContainer;
  }
  uint32_t call(const Guid& i, uint16_t op, const Call& c, NdrReader& in, NdrWriter& out) override {
    core_->hang();
    if (i == iid::kItemMgt) return items(op, c, in, out);
    if (i == iid::kGroupState) return state(op, in, out);
    if (i == iid::kSyncIo) return sync(op, in, out);
    if (i == iid::kAsyncIo2) return async(op, in, out);
    if (i == iid::kPointContainer) return container(op, c, in, out, iid::kDataCallback, point_, *core_->exporter);
    return kNoInterface;
  }

  std::string name() const {
    std::lock_guard<std::mutex> l(m_);
    return name_;
  }
  uint32_t handle() const { return handle_; }
  uint32_t set_up(bool active, uint32_t rate, uint32_t client, int32_t bias, float band, uint32_t lcid) {
    std::lock_guard<std::mutex> l(m_);
    active_ = active, client_ = client, bias_ = bias, band_ = band, lcid_ = lcid;
    return rate_ = revise(rate);
  }

 private:
  static uint32_t revise(uint32_t rate) { return std::clamp<uint32_t>((rate + 9) / 10 * 10, 50, 3600000); }

  uint32_t advise(const Call& c, const Ref& r, uint32_t& cookie) {
    {
      std::lock_guard<std::mutex> l(m_);
      if (sink_ && !sink_->dead()) return kAdviseLimit;
    }
    auto s = std::make_shared<Sink>(core_, [this](auto& calls) { return due(calls); });
    if (const std::string e = s->open(c.peer, r); !e.empty()) return core_->log->add("Can't call back " + ip_text(c.peer) + ": " + e), kCannotConnect;
    std::shared_ptr<Sink> old;
    std::lock_guard<std::mutex> l(m_);
    for (auto& [h, i] : items_) i.sent = 0;
    next_ = 0;
    old = std::move(sink_);
    sink_ = std::move(s);
    cookie = cookie_ = cookie_ % 1000000 + 1;
    return kOk;
  }
  bool unadvise(uint32_t cookie) {
    std::shared_ptr<Sink> last;
    std::lock_guard<std::mutex> l(m_);
    if (!sink_ || cookie != cookie_) return false;
    last = std::move(sink_);
    return true;
  }

  // What the client should get now. Runs on the sink's thread.
  int due(std::vector<std::pair<uint16_t, NdrWriter>>& calls) {
    std::lock_guard<std::mutex> l(m_);
    if (core_->fault == kSilent) return 100;
    calls.assign(std::make_move_iterator(queue_.begin()), std::make_move_iterator(queue_.end()));
    queue_.clear();
    const int64_t now = now_ms();
    if (!active_ || !enabled_) return 200;
    if (now < next_) return static_cast<int>(next_ - now);
    next_ = now + rate_;
    std::vector<std::pair<uint32_t, Reading>> news;
    {
      std::lock_guard<std::mutex> k(core_->m);
      for (auto& [h, i] : items_) {
        if (!i.active) continue;
        Reading r = read(*core_, i);
        if (r.error && i.sent == ~0ull) continue;  // told once
        if (!r.error && r.change == i.sent) continue;
        i.sent = r.error ? ~0ull : r.change;
        news.push_back({i.client, r});
      }
    }
    for (size_t at = 0; at < news.size(); at += 200) calls.push_back({3, values_call(0, {news.begin() + static_cast<ptrdiff_t>(at), news.begin() + static_cast<ptrdiff_t>(std::min(news.size(), at + 200))})});
    return static_cast<int>(rate_);
  }

  // The arguments of OnDataChange and OnReadComplete.
  NdrWriter values_call(uint32_t transaction, const std::vector<std::pair<uint32_t, Reading>>& v) const {
    const bool good = std::all_of(v.begin(), v.end(), [](const auto& r) { return (r.second.quality & 0xc0) == 0xc0; });
    const bool ok = std::all_of(v.begin(), v.end(), [](const auto& r) { return r.second.error == kOk; });
    const auto n = static_cast<uint32_t>(v.size());
    NdrWriter w;
    w.u32(transaction).u32(client_).u32(good ? kOk : kFalse).u32(ok ? kOk : kFalse).u32(n).u32(n);
    for (const auto& r : v) w.u32(r.first);
    std::vector<Variant> values;
    for (const auto& r : v) values.push_back(r.second.value);
    write_variants(w, values);
    w.u32(n);
    for (const auto& r : v) w.u16(r.second.quality);
    w.u32(n);
    for (const auto& r : v) write_time(w, r.second.time);
    w.u32(n);
    for (const auto& r : v) w.u32(r.second.error);
    return w;
  }

  uint32_t items(uint16_t op, const Call& c, NdrReader& in, NdrWriter& out);

  uint32_t state(uint16_t op, NdrReader& in, NdrWriter& out) {
    std::lock_guard<std::mutex> l(m_);
    if (op == 3) {
      out.u32(rate_).u32(active_).ptr().wstr(name_).i32(bias_).f32(band_).u32(lcid_).u32(client_).u32(handle_).u32(kOk);
    } else if (op == 4) {
      const bool rate = in.ptr();
      const uint32_t want = rate ? in.u32() : rate_;
      if (in.ptr()) {
        const bool on = in.u32() != 0;
        if (on && !active_)
          for (auto& [h, i] : items_) i.sent = 0;  // a group that wakes up tells everything
        active_ = on;
      }
      if (in.ptr()) bias_ = in.i32();
      if (in.ptr()) band_ = in.f32();
      if (in.ptr()) lcid_ = in.u32();
      if (in.ptr()) client_ = in.u32();
      rate_ = revise(want);
      next_ = 0;
      out.u32(rate_).u32(rate && rate_ != want ? kUnsupportedRate : kOk);
    } else if (op == 5) {
      name_ = in.wstr();
      out.u32(kOk);
    } else if (op == 6) {
      out.ptr(false).u32(kNotImplemented);
    } else {
      return kBadOpnum;
    }
    return 0;
  }

  // The items behind handles. Unknown ones become nullptr.
  std::vector<Item*> find(const std::vector<uint32_t>& handles) {
    std::vector<Item*> v;
    for (const uint32_t h : handles) {
      const auto i = items_.find(h);
      v.push_back(i == items_.end() ? nullptr : &i->second);
    }
    return v;
  }
  static uint32_t overall(const std::vector<uint32_t>& errors) { return std::any_of(errors.begin(), errors.end(), [](uint32_t e) { return e != kOk; }) ? kFalse : kOk; }

  uint32_t sync(uint16_t op, NdrReader& in, NdrWriter& out) {
    std::lock_guard<std::mutex> l(m_);
    if (op == 3) {
      in.u16();
      in.u32();
      const auto list = find(read_list(in));
      if (!in.ok()) return kBadStub;
      std::vector<Reading> got;
      {
        std::lock_guard<std::mutex> k(core_->m);
        core_->reads += list.size();
        for (const Item* i : list) got.push_back(i ? read(*core_, *i) : Reading{{}, 0, 0, 0, kInvalidHandle});
      }
      const auto n = static_cast<uint32_t>(list.size());
      out.ptr().u32(n);
      for (uint32_t i = 0; i < n; ++i) {
        out.u32(list[i] ? list[i]->client : 0);
        write_time(out, got[i].time);
        out.u16(got[i].quality).u16(0).ptr();
      }
      std::vector<uint32_t> errors;
      for (const auto& g : got) write_body(out, g.value), errors.push_back(g.error);
      write_list(out, errors);
      out.u32(overall(errors));
    } else if (op == 4) {
      in.u32();
      const auto list = find(read_list(in));
      const auto values = read_variants(in);
      if (!in.ok() || values.size() != list.size()) return kBadStub;
      std::vector<uint32_t> errors;
      for (size_t i = 0; i < list.size(); ++i) errors.push_back(list[i] ? write(*core_, list[i]->id, values[i]) : kInvalidHandle);
      write_list(out, errors);
      out.u32(overall(errors));
      if (sink_) sink_->wake();
    } else {
      return kBadOpnum;
    }
    return 0;
  }

  static std::vector<Variant> read_variants(NdrReader& in) {
    std::vector<bool> there(in.count(4));
    for (size_t i = 0; i < there.size(); ++i) there[i] = in.ptr();
    std::vector<Variant> v;
    for (const bool t : there) v.push_back(t && in.ok() ? read_body(in) : Variant{});
    return v;
  }

  uint32_t async(uint16_t op, NdrReader& in, NdrWriter& out) {
    std::lock_guard<std::mutex> l(m_);
    const bool ready = sink_ && !sink_->dead();
    if (op == 3) {  // Read
      in.u32();
      const auto list = find(read_list(in));
      const uint32_t transaction = in.u32();
      if (!in.ok()) return kBadStub;
      std::vector<uint32_t> errors;
      std::vector<std::pair<uint32_t, Reading>> got;
      {
        std::lock_guard<std::mutex> k(core_->m);
        core_->reads += list.size();
        for (const Item* i : list) {
          errors.push_back(i ? kOk : kInvalidHandle);
          if (i) got.push_back({i->client, read(*core_, *i)});
        }
      }
      if (ready && !got.empty()) queue_.push_back({4, values_call(transaction, got)}), sink_->wake();
      out.u32(++cancel_);
      write_list(out, errors);
      out.u32(ready ? overall(errors) : kNoConnection);
    } else if (op == 4) {  // Write
      in.u32();
      const auto list = find(read_list(in));
      const auto values = read_variants(in);
      const uint32_t transaction = in.u32();
      if (!in.ok() || values.size() != list.size()) return kBadStub;
      std::vector<uint32_t> errors, clients, results;
      for (size_t i = 0; i < list.size(); ++i) {
        errors.push_back(list[i] ? kOk : kInvalidHandle);
        if (list[i] && ready) clients.push_back(list[i]->client), results.push_back(write(*core_, list[i]->id, values[i]));
      }
      if (ready && !clients.empty()) {
        const auto n = static_cast<uint32_t>(clients.size());
        NdrWriter w;
        w.u32(transaction).u32(client_).u32(overall(results)).u32(n).u32(n);
        for (const uint32_t x : clients) w.u32(x);
        w.u32(n);
        for (const uint32_t x : results) w.u32(x);
        queue_.push_back({5, std::move(w)});
        sink_->wake();
      }
      out.u32(++cancel_);
      write_list(out, errors);
      out.u32(ready ? overall(errors) : kNoConnection);
    } else if (op == 5) {  // Refresh2
      in.u16();
      const uint32_t transaction = in.u32();
      std::vector<std::pair<uint32_t, Reading>> got;
      {
        std::lock_guard<std::mutex> k(core_->m);
        for (const auto& [h, i] : items_)
          if (i.active) got.push_back({i.client, read(*core_, i)});
      }
      const bool some = active_ && !got.empty();
      if (ready && some) queue_.push_back({3, values_call(transaction, got)}), sink_->wake();
      out.u32(++cancel_).u32(!ready ? kNoConnection : some ? kOk : kFail);
    } else if (op == 6) {
      in.u32();
      out.u32(kFail);  // too late: it is done at once
    } else if (op == 7) {
      enabled_ = in.u32() != 0;
      out.u32(ready ? kOk : kNoConnection);
    } else if (op == 8) {
      out.u32(enabled_).u32(ready ? kOk : kNoConnection);
    } else {
      return kBadOpnum;
    }
    return 0;
  }

  CorePtr core_;
  mutable std::mutex m_;
  std::string name_;
  const uint32_t handle_;
  bool active_ = true, enabled_ = true;
  uint32_t rate_ = 1000, client_ = 0, lcid_ = 0, next_item_ = 0, cancel_ = 0, cookie_ = 0;
  int32_t bias_ = 0;
  float band_ = 0;
  int64_t next_ = 0;
  std::map<uint32_t, Item> items_;
  std::deque<std::pair<uint16_t, NdrWriter>> queue_;
  std::shared_ptr<Point> point_;
  std::shared_ptr<Sink> sink_;
};

// IEnumOPCItemAttributes
class Attributes : public Object {
 public:
  struct Row {
    uint32_t handle;
    Item item;
    uint32_t rights;
    uint16_t type;
  };
  explicit Attributes(std::vector<Row> r) : rows_(std::move(r)) {}
  bool has(const Guid& i) const override { return i == iid::kItemAttributes; }
  uint32_t call(const Guid&, uint16_t op, const Call&, NdrReader& in, NdrWriter& out) override {
    std::lock_guard<std::mutex> l(m_);
    if (op == 3) {
      const uint32_t want = in.u32();
      const auto n = static_cast<uint32_t>(std::min<size_t>(want, rows_.size() - at_));
      out.ptr().u32(n);
      for (uint32_t k = 0; k < n; ++k) {
        const Row& r = rows_[at_ + k];
        out.ptr().ptr().u32(r.item.active).u32(r.item.client).u32(r.handle).u32(r.rights).u32(0).ptr(false).u16(r.item.type).u16(r.type).u16(0).ptr();
      }
      for (uint32_t k = 0; k < n; ++k) {
        out.wstr(std::string()).wstr(rows_[at_ + k].item.id);
        write_body(out, {});
      }
      at_ += n;
      out.u32(n).u32(n == want ? kOk : kFalse);
    } else if (op == 4) {
      at_ = std::min(rows_.size(), at_ + in.u32());
      out.u32(kOk);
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
  std::vector<Row> rows_;
  size_t at_ = 0;
};

uint32_t rights(const Signal& s) { return s.area == Area::OpcWrite ? 3 : 1; }

uint32_t Group::items(uint16_t op, const Call& c, NdrReader& in, NdrWriter& out) {
  std::lock_guard<std::mutex> l(m_);
  std::vector<uint32_t> errors;
  if (op == 3 || op == 4) {  // AddItems, ValidateItems
    in.u32();
    const auto defs = read_items(in);
    if (!in.ok()) return kBadStub;
    struct Result {
      uint32_t handle = 0, rights = 0;
      uint16_t type = 0;
    };
    std::vector<Result> results;
    std::lock_guard<std::mutex> k(core_->m);
    for (const auto& d : defs) {
      Result r;
      uint32_t e = kOk;
      const auto at = core_->index.find(d.id);
      Variant probe;
      if (d.id.empty()) e = kInvalidItem;
      else if (at == core_->index.end()) e = kUnknownItem;
      else if (d.type != kEmpty && !convert(0, d.type, probe)) e = kBadType;
      if (!e) {
        r.type = variant_type(core_->signals[at->second].type);
        r.rights = rights(core_->signals[at->second]);
        if (op == 3) r.handle = ++next_item_, items_[r.handle] = {d.id, d.client, d.active, d.type, 0};
      }
      results.push_back(r);
      errors.push_back(e);
    }
    out.ptr().u32(static_cast<uint32_t>(results.size()));
    for (const auto& r : results) out.u32(r.handle).u16(r.type).u16(0).u32(r.rights).u32(0).ptr(false);
    next_ = 0;
  } else if (op >= 5 && op <= 8) {
    in.u32();
    const auto handles = read_list(in);
    const auto list = find(handles);
    std::vector<uint32_t> clients;
    std::vector<uint16_t> types;
    bool active = false;
    if (op == 6) active = in.u32() != 0;
    if (op == 7) clients = read_list(in);
    if (op == 8) {
      types.resize(in.count(2));
      for (auto& t : types) t = in.u16();
    }
    if (!in.ok() || (op == 7 && clients.size() != list.size()) || (op == 8 && types.size() != list.size())) return kBadStub;
    for (size_t i = 0; i < list.size(); ++i) {
      errors.push_back(list[i] ? kOk : kInvalidHandle);
      if (!list[i]) continue;
      Variant probe;
      if (op == 6) list[i]->sent = active && !list[i]->active ? 0 : list[i]->sent, list[i]->active = active;
      if (op == 7) list[i]->client = clients[i];
      if (op == 8 && types[i] != kEmpty && !convert(0, types[i], probe)) errors.back() = kBadType;
      else if (op == 8) list[i]->type = types[i], list[i]->sent = 0;
    }
    if (op == 5)
      for (const uint32_t h : handles) items_.erase(h);
  } else if (op == 9) {
    const bool known = in.guid() == iid::kItemAttributes;
    std::vector<Attributes::Row> rows;
    std::lock_guard<std::mutex> k(core_->m);
    for (const auto& [h, i] : items_)
      if (const auto at = core_->index.find(i.id); at != core_->index.end()) rows.push_back({h, i, rights(core_->signals[at->second]), variant_type(core_->signals[at->second].type)});
    write_pointer(out, known ? core_->exporter->give(std::make_shared<Attributes>(rows), iid::kItemAttributes, c.local) : Bytes{});
    out.u32(!known ? kNoInterface : rows.empty() ? kFalse : kOk);
    return 0;
  } else {
    return kBadOpnum;
  }
  write_list(out, errors);
  out.u32(overall(errors));
  return 0;
}

// "*" and "?" as in file names; "#" stands for a digit.
bool matches(const char* p, const char* s) {
  if (!*p) return !*s;
  if (*p == '*') return matches(p + 1, s) || (*s && matches(p, s + 1));
  if (!*s) return false;
  const bool one = *p == '?' || (*p == '#' && std::isdigit(static_cast<unsigned char>(*s))) || std::tolower(static_cast<unsigned char>(*p)) == std::tolower(static_cast<unsigned char>(*s));
  return one && matches(p + 1, s + 1);
}

// The server as one client sees it.
class DaServer : public Object, public std::enable_shared_from_this<DaServer> {
 public:
  explicit DaServer(CorePtr c, uint32_t peer) : core_(std::move(c)), peer_(ip_text(peer)) { core_->log->add(peer_ + " connected"); }
  ~DaServer() override {
    for (auto& [h, g] : groups_) g->close(), core_->exporter->forget(g.get());
    if (core_->running) core_->log->add(peer_ + " left");
  }
  void init() {
    std::weak_ptr<DaServer> w = weak_from_this();
    point_ = std::make_shared<Point>(
        iid::kShutdown,
        [w](const Call& c, const Ref& r, uint32_t& cookie) {
          const auto s = w.lock();
          if (!s) return kFail;
          auto sink = std::make_shared<Sink>(s->core_, [closing = s->closing_](auto& calls) {
            if (closing->exchange(false)) {
              NdrWriter a;
              a.wstr(std::string("FieldRack stops"));
              calls.push_back({3, a});
            }
            return 200;
          });
          if (!sink->open(c.peer, r).empty()) return kCannotConnect;
          std::lock_guard<std::mutex> l(s->m_);
          s->sinks_[cookie = ++s->cookie_] = sink;
          return kOk;
        },
        [w](uint32_t cookie) {
          const auto s = w.lock();
          std::shared_ptr<Sink> last;
          if (!s) return false;
          std::lock_guard<std::mutex> l(s->m_);
          const auto i = s->sinks_.find(cookie);
          if (i == s->sinks_.end()) return false;
          last = i->second;
          s->sinks_.erase(i);
          return true;
        });
  }
  // Tells the client that the server stops. False: it doesn't want to know.
  bool say_goodbye() {
    std::lock_guard<std::mutex> l(m_);
    if (sinks_.empty()) return false;
    *closing_ = true;
    for (auto& [c, s] : sinks_) s->wake();
    return true;
  }

  bool has(const Guid& i) const override { return i == iid::kServer || i == iid::kCommon || i == iid::kPointContainer || i == iid::kProperties || i == iid::kBrowse; }
  uint32_t call(const Guid& i, uint16_t op, const Call& c, NdrReader& in, NdrWriter& out) override {
    core_->hang();
    if (i == iid::kServer) return server(op, c, in, out);
    if (i == iid::kCommon) return common(op, in, out);
    if (i == iid::kPointContainer) return container(op, c, in, out, iid::kShutdown, point_, *core_->exporter);
    if (i == iid::kProperties) return properties(op, in, out);
    if (i == iid::kBrowse) return browse(op, c, in, out);
    return kNoInterface;
  }

 private:
  uint32_t server(uint16_t op, const Call& c, NdrReader& in, NdrWriter& out) {
    std::shared_ptr<Group> gone;
    std::lock_guard<std::mutex> l(m_);
    const auto named = [&](const std::string& n) {
      return std::find_if(groups_.begin(), groups_.end(), [&](const auto& g) { return g.second->name() == n; });
    };
    if (op == 3) {  // AddGroup
      std::string name = in.wstr();
      const bool active = in.u32() != 0;
      const uint32_t rate = in.u32(), client = in.u32();
      const int32_t bias = in.ptr() ? in.i32() : 0;
      const float band = in.ptr() ? in.f32() : 0;
      const uint32_t lcid = in.u32();
      const Guid want = in.guid();
      if (!in.ok()) return kBadStub;
      uint32_t hr = kOk, revised = 0, handle = 0;
      Bytes pointer;
      const uint32_t next = next_group_ + 1;
      if (name.empty()) name = "Group" + std::to_string(next);
      if (named(name) != groups_.end()) hr = kDuplicateName;
      else if (groups_.size() >= 64) hr = 0x8007000e;
      else {
        const auto g = std::make_shared<Group>(core_, name, next);
        if (want != kIUnknown && !g->has(want)) hr = kNoInterface;
        else {
          g->init();
          revised = g->set_up(active, rate, client, bias, band, lcid);
          if (revised != rate) hr = kUnsupportedRate;
          groups_[handle = next_group_ = next] = g;
          pointer = core_->exporter->give(g, want, c.local);
        }
      }
      out.u32(handle).u32(revised);
      write_pointer(out, pointer);
      out.u32(hr);
    } else if (op == 4) {  // GetErrorString
      const uint32_t e = in.u32();
      out.ptr().wstr(error_text(e)).u32(kOk);
    } else if (op == 5) {  // GetGroupByName
      const auto g = named(in.wstr());
      const Guid want = in.guid();
      const bool ok = g != groups_.end() && (want == kIUnknown || g->second->has(want));
      write_pointer(out, ok ? core_->exporter->give(g->second, want, c.local) : Bytes{});
      out.u32(ok ? kOk : g == groups_.end() ? kInvalidArg : kNoInterface);
    } else if (op == 6) {  // GetStatus
      const uint64_t now = file_time_now();
      out.ptr();
      write_time(out, core_->started), write_time(out, now), write_time(out, now);
      out.u16(1).u32(static_cast<uint32_t>(groups_.size())).u32(0xffffffff).u16(2).u16(5).u16(1).u16(0).ptr().wstr(std::string("FieldRack ") + FIELDRACK_VERSION).u32(kOk);
    } else if (op == 7) {  // RemoveGroup
      const auto g = groups_.find(in.u32());
      in.u32();
      const bool known = g != groups_.end();
      if (known) gone = g->second, gone->close(), core_->exporter->forget(gone.get()), groups_.erase(g);
      out.u32(known ? kOk : kInvalidHandle);
    } else if (op == 8) {  // CreateGroupEnumerator
      in.u16();
      const bool names = in.guid() == iid::kEnumString;
      std::vector<std::string> v;
      for (const auto& [h, g] : groups_) v.push_back(g->name());
      const bool any = !v.empty();
      write_pointer(out, names ? core_->exporter->give(make_enum(std::move(v)), iid::kEnumString, c.local) : Bytes{});
      out.u32(!names ? kNoInterface : any ? kOk : kFalse);
    } else {
      return kBadOpnum;
    }
    return 0;
  }

  uint32_t common(uint16_t op, NdrReader& in, NdrWriter& out) {
    constexpr uint32_t kNeutral = 0, kEnglish = 0x409, kSystem = 0x800;
    std::lock_guard<std::mutex> l(m_);
    if (op == 3) {
      const uint32_t want = in.u32();
      const bool known = want == kNeutral || want == kEnglish || want == kSystem || want == 0x400;
      if (known) lcid_ = want;
      out.u32(known ? kOk : kInvalidArg);
    } else if (op == 4) {
      out.u32(lcid_).u32(kOk);
    } else if (op == 5) {
      out.u32(3);
      write_list(out, {kEnglish, kNeutral, kSystem});
      out.u32(kOk);
    } else if (op == 6) {
      out.ptr().wstr(error_text(in.u32())).u32(kOk);
    } else if (op == 7) {
      const std::string name = in.wstr();
      if (!name.empty()) core_->log->add(peer_ + " is \"" + name + "\"");
      out.u32(kOk);
    } else {
      return kBadOpnum;
    }
    return 0;
  }

  uint32_t browse(uint16_t op, const Call& c, NdrReader& in, NdrWriter& out) {
    if (op == 3) {
      out.u16(2).u32(kOk);  // flat
    } else if (op == 4) {
      const uint16_t way = in.u16();
      const std::string to = in.wstr();
      out.u32(way == 3 && to.empty() ? kOk : way == 1 ? kFail : kInvalidArg);
    } else if (op == 5) {
      const uint16_t kind = in.u16();
      const std::string filter = in.wstr();
      const uint16_t type = in.u16();
      const uint32_t access = in.u32();
      std::vector<std::string> v;
      if (kind != 1) {
        std::lock_guard<std::mutex> l(core_->m);
        for (const auto& s : core_->signals)
          if ((filter.empty() || matches(filter.substr(0, 64).c_str(), Core::id(s).c_str())) && (type == kEmpty || type == variant_type(s.type)) && (!access || rights(s) & access)) v.push_back(Core::id(s));
      }
      const bool any = !v.empty();
      write_pointer(out, core_->exporter->give(make_enum(std::move(v)), iid::kEnumString, c.local));
      out.u32(any ? kOk : kFalse);
    } else if (op == 6) {
      const std::string id = in.wstr();
      std::lock_guard<std::mutex> l(core_->m);
      const bool known = id.empty() || core_->index.count(id);
      out.ptr(known);
      if (known) out.wstr(id);
      out.u32(known ? kOk : kInvalidArg);
    } else if (op == 7) {
      out.ptr(false).u32(kNotImplemented);
    } else {
      return kBadOpnum;
    }
    return 0;
  }

  // The properties that every item has.
  uint32_t properties(uint16_t op, NdrReader& in, NdrWriter& out) {
    struct Kind {
      uint32_t id;
      const char* name;
      uint16_t type;
    };
    const std::string id = in.wstr();
    std::lock_guard<std::mutex> l(core_->m);
    const auto at = core_->index.find(id);
    const Signal none, &s = at == core_->index.end() ? none : core_->signals[at->second];
    const bool known = at != core_->index.end();
    const Kind kinds[] = {{1, "Item Canonical DataType", kI2}, {2, "Item Value", variant_type(s.type)}, {3, "Item Quality", kI2}, {4, "Item Timestamp", kDate},
                          {5, "Item Access Rights", kI4},      {6, "Server Scan Rate", kR4},            {100, "EU Units", kBstr}, {101, "Item Description", kBstr}};
    if (op == 3) {
      const uint32_t n = known ? std::size(kinds) : 0;
      out.u32(n).ptr(known);
      if (known) {
        out.u32(n);
        for (const auto& k : kinds) out.u32(k.id);
        out.ptr().u32(n);
        for (uint32_t i = 0; i < n; ++i) out.ptr();
        for (const auto& k : kinds) out.wstr(std::string(k.name));
        out.ptr().u32(n);
        for (const auto& k : kinds) out.u16(k.type);
      } else {
        out.ptr(false).ptr(false);
      }
      out.u32(known ? kOk : kUnknownItem);
      return 0;
    }
    if (op != 4 && op != 5) return kBadOpnum;
    in.u32();
    const auto ids = read_list(in);
    if (!in.ok()) return kBadStub;
    if (op == 5) {  // LookupItemIDs: no property is an item of its own
      if (!known) return out.ptr(false).ptr(false).u32(kUnknownItem), 0;
      out.ptr().u32(static_cast<uint32_t>(ids.size()));
      for (size_t i = 0; i < ids.size(); ++i) out.ptr(false);
      write_list(out, std::vector<uint32_t>(ids.size(), kFail));
      out.u32(kFalse);
      return 0;
    }
    if (!known) return out.ptr(false).ptr(false).u32(kUnknownItem), 0;
    std::vector<Variant> values;
    std::vector<uint32_t> errors;
    for (const uint32_t p : ids) {
      Variant v;
      uint32_t e = kOk;
      if (p == 1) v = {kI2, static_cast<double>(variant_type(s.type)), ""};
      else if (p == 2) convert(core_->values[at->second], variant_type(s.type), v);
      else if (p == 3) v = {kI2, static_cast<double>(core_->quality()), ""};
      else if (p == 4) v = {kDate, static_cast<double>(core_->times[at->second]) / 864e9 - 109205, ""};
      else if (p == 5) v = {kI4, static_cast<double>(rights(s)), ""};
      else if (p == 6) v = {kR4, 50, ""};
      else if (p == 100) v = from_text(s.unit);
      else if (p == 101) v = from_text(s.name);
      else e = kInvalidProperty;
      values.push_back(v);
      errors.push_back(e);
    }
    out.ptr();
    write_variants(out, values);
    write_list(out, errors);
    out.u32(std::any_of(errors.begin(), errors.end(), [](uint32_t e) { return e; }) ? kFalse : kOk);
    return 0;
  }

  CorePtr core_;
  std::string peer_;
  std::mutex m_;
  std::map<uint32_t, std::shared_ptr<Group>> groups_;
  uint32_t next_group_ = 0, lcid_ = 0x409, cookie_ = 0;
  std::shared_ptr<Point> point_;
  std::shared_ptr<std::atomic<bool>> closing_ = std::make_shared<std::atomic<bool>>(false);
  std::map<uint32_t, std::shared_ptr<Sink>> sinks_;
};

// OPCEnum: tells which OPC servers this computer has. Just ours.
class ServerList : public Object {
 public:
  explicit ServerList(Exporter& e) : exporter_(e) {}
  bool has(const Guid& i) const override { return i == iid::kServerList || i == iid::kServerList2; }
  uint32_t call(const Guid& i, uint16_t op, const Call& c, NdrReader& in, NdrWriter& out) override {
    if (op == 3) {
      in.u32();
      const size_t n = in.count(16);
      bool ours = n == 0;
      for (size_t k = 0; k < n; ++k) {
        const Guid g = in.guid();
        ours |= g == kCategoryDa1 || g == kCategoryDa2;
      }
      write_pointer(out, exporter_.give(make_enum(ours ? std::vector<Guid>{kClass} : std::vector<Guid>{}), i == iid::kServerList ? iid::kEnumGuid : iid::kOpcEnumGuid, c.local));
      out.u32(kOk);
    } else if (op == 4) {
      const bool known = in.guid() == kClass;
      for (int k = 0; k < (i == iid::kServerList ? 2 : 3); ++k) {
        out.ptr(known);
        if (known) out.wstr(std::string(k == 1 ? kTitle : k == 2 ? "FieldRack.Simulator" : kProgId));
      }
      out.u32(known ? kOk : kClassNotRegistered);
    } else if (op == 5) {
      const std::string id = in.wstr();
      const bool known = id == kProgId || id == "FieldRack.Simulator";
      out.guid(known ? kClass : Guid{}).u32(known ? kOk : 0x800401F3);
    } else {
      return kBadOpnum;
    }
    return 0;
  }

 private:
  Exporter& exporter_;
};

class Server : public Engine {
 public:
  explicit Server(const Profile& p) : p_(p), core_(std::make_shared<Core>()), exporter_(account(p)) {
    core_->user = account(p);
    core_->exporter = &exporter_;
    core_->log = &log;
    core_->fault = 0;
    std::vector<double> v;
    for (const auto& s : p.signals) v.push_back(s.value);
    core_->list(p.signals, v);
  }
  ~Server() override { stop(); }

  std::string start() override {
    const std::string iface = net::resolve(p_.iface);
    uint32_t ip = 0;
    if (p_.set_ip) {
      if (iface.empty()) return "This device has no Ethernet port";
      parse_ip(p_.ip, ip);
      if (const std::string e = address_.add(iface, ip, p_.prefix); !e.empty()) return e;
    }
    t0_ = now_ms();
    core_->started = file_time_now();
    core_->running = true;
    exporter_.log = [this](const std::string& s) { log.add(s); };
    exporter_.classes[kClass] = [this](const Call& c) {
      const auto s = std::make_shared<DaServer>(core_, c.peer);
      s->init();
      std::lock_guard<std::mutex> l(m_);
      clients_.erase(std::remove_if(clients_.begin(), clients_.end(), [](const auto& w) { return w.expired(); }), clients_.end());
      clients_.push_back(s);
      return s;
    };
    exporter_.classes[kOpcEnum] = [this](const Call&) { return std::make_shared<ServerList>(exporter_); };
    if (const std::string e = exporter_.start(ip); !e.empty()) return address_.remove(), e;
    where_ = p_.set_ip ? p_.ip : "every address";
    log.add("OPC DA server " + std::string(kProgId) + " on " + where_);
    running_ = true;
    thread_ = std::thread([this] { loop(); });
    return "";
  }
  void stop() override {
    if (!running_.exchange(false)) return;
    thread_.join();
    bool wait = false;
    {
      std::lock_guard<std::mutex> l(m_);
      for (const auto& w : clients_)
        if (const auto c = w.lock()) wait |= c->say_goodbye();
    }
    if (wait) std::this_thread::sleep_for(std::chrono::milliseconds(300));
    core_->running = false;
    exporter_.stop();
    address_.remove();
    log.add("Stopped");
  }

  Status status() const override {
    const size_t n = clients();
    std::lock_guard<std::mutex> l(core_->m);
    Status s;
    s.level = n ? Status::Level::Ok : Status::Level::Waiting;
    s.text = n ? std::to_string(n) + (n == 1 ? " connection" : " connections") : "Waiting for a connection";
    s.details = {"Address: " + where_, std::string("Program: ") + kProgId, "Class: " + guid_text(kClass), "Sign-in: Windows user " + p_.user,
                 "Groups: " + std::to_string(core_->groups), "Values read: " + std::to_string(core_->reads), "Values written: " + std::to_string(core_->writes),
                 "Calls back: " + std::to_string(core_->calls_back)};
    return s;
  }
  std::vector<Value> values() const override {
    std::lock_guard<std::mutex> l(core_->m);
    std::vector<Value> v;
    for (const double x : core_->values) v.push_back({x, true, "", ""});
    return v;
  }
  std::string set_value(size_t i, double v) override {
    std::lock_guard<std::mutex> l(core_->m);
    if (i >= core_->values.size()) return "No such signal";
    core_->signals[i].wave = Wave::Manual;
    core_->set(i, v);
    return "";
  }
  bool can_set(size_t i) const override {
    std::lock_guard<std::mutex> l(core_->m);
    return i < core_->signals.size();
  }
  void set_signals(const std::vector<Signal>& signals, const std::vector<int>& from) override {
    std::lock_guard<std::mutex> l(core_->m);
    std::vector<double> v;
    for (size_t i = 0; i < signals.size(); ++i)
      v.push_back(from[i] >= 0 && static_cast<size_t>(from[i]) < core_->values.size() ? core_->values[static_cast<size_t>(from[i])] : signals[i].value);
    core_->list(signals, std::move(v));
  }
  std::vector<std::string> faults() const override { return {"None", "Values: bad (device failure)", "Values: uncertain", "Refuse writes", "Don't answer"}; }
  int fault() const override { return core_->fault; }
  void set_fault(int f) override {
    core_->fault = f;
    core_->touch();
    log.add("Fault: " + faults()[static_cast<size_t>(f)]);
  }

 private:
  size_t clients() const {
    std::lock_guard<std::mutex> l(m_);
    return static_cast<size_t>(std::count_if(clients_.begin(), clients_.end(), [](const auto& w) { return !w.expired(); }));
  }
  void loop() {
    int64_t next = 0;
    while (running_) {
      const int64_t now = now_ms();
      {
        const double t = static_cast<double>(now - t0_) / 1000.0;
        std::lock_guard<std::mutex> l(core_->m);
        for (size_t i = 0; i < core_->signals.size(); ++i)
          if (core_->signals[i].wave != Wave::Manual) core_->set(i, wave_value(core_->signals[i], t, static_cast<unsigned>(i) + 1));
      }
      if (now >= next) {
        next = now + 1000;
        address_.keep();
        exporter_.clean();
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
  }

  Profile p_;
  CorePtr core_;
  Exporter exporter_;
  mutable std::mutex m_;
  std::vector<std::weak_ptr<DaServer>> clients_;
  net::TemporaryAddress address_;
  std::thread thread_;
  std::atomic<bool> running_{false};
  int64_t t0_ = 0;
  std::string where_;
};

}  // namespace

std::unique_ptr<Engine> make_da_server(const Profile& p) { return std::make_unique<Server>(p); }

}  // namespace fieldrack::opcda
