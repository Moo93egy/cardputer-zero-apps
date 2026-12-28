// The OPC AE client: takes alarms and events from a server, version 1.0 and 1.10. The server calls
// back for each event, so this side offers it an object on the network.
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <thread>

#include "net/net.h"
#include "opcda/common.h"
#include "opcda/engines.h"

namespace fieldrack::opcda {

using namespace dcom;
using namespace sim;

namespace {

constexpr uint32_t kSimple = 1, kTracking = 2, kCondition = 4;
constexpr uint16_t kEnabled = 1, kActive = 2, kAcked = 4;
constexpr size_t kKeep = 500;
const char* const kCallHint = "The server can't call back: let it run as the same Windows user";

struct Batch {
  bool refresh = false;
  std::vector<Event> events;
};

// The object that the server calls.
class Sink : public Object {
 public:
  explicit Sink(std::function<void(Batch)> take) : take_(std::move(take)) {}
  bool has(const Guid& i) const override { return i == iid::kEventSink; }
  uint32_t call(const Guid&, uint16_t op, const Call&, NdrReader& in, NdrWriter& out) override {
    if (op != 3) return kBadOpnum;
    Batch b;
    in.u32();
    b.refresh = in.u32() != 0;
    in.u32(), in.u32();
    struct Head {
      uint32_t kind, category;
      uint16_t change, state, quality;
      bool source, message, condition, sub, values, actor;
      uint64_t time;
    };
    std::vector<Head> heads(in.count(72));
    b.events.resize(heads.size());
    for (size_t i = 0; i < heads.size(); ++i) {
      Head& h = heads[i];
      Event& e = b.events[i];
      h.change = in.u16(), h.state = in.u16();
      h.source = in.ptr();
      h.time = read_time(in);
      h.message = in.ptr();
      h.kind = in.u32(), h.category = in.u32();
      e.severity = static_cast<int>(in.u32());
      h.condition = in.ptr(), h.sub = in.ptr();
      h.quality = in.u16(), in.u16();
      e.can_ack = in.u32() != 0;
      e.active_time = read_time(in);
      e.cookie = in.u32();
      in.u32();
      h.values = in.ptr(), h.actor = in.ptr();
    }
    for (size_t i = 0; i < heads.size() && in.ok(); ++i) {
      const Head& h = heads[i];
      Event& e = b.events[i];
      if (h.source) e.source = in.wstr();
      if (h.message) e.message = in.wstr();
      const std::string condition = h.condition ? in.wstr() : "", sub = h.sub ? in.wstr() : "";
      std::vector<Variant> values;
      if (h.values) {
        std::vector<bool> there(in.count(4));
        for (size_t k = 0; k < there.size(); ++k) there[k] = in.ptr();
        for (const bool t : there) values.push_back(t && in.ok() ? read_body(in) : Variant{});
      }
      const std::string actor = h.actor ? in.wstr() : "";
      const std::string when = time_text(h.time);
      e.time = when.size() > 11 ? when.substr(11, 8) : when;
      e.alarm = h.kind == kCondition;
      if (e.alarm) {
        e.condition = condition;
        e.active = h.state & kActive, e.acked = h.state & kAcked;
        e.can_ack = e.can_ack && !e.acked;
        e.state = !(h.state & kEnabled) ? "Switched off" : e.active ? (e.acked ? "Active, seen" : "Active, not seen") : e.acked ? "Over" : "Over, not seen";
      } else {
        e.can_ack = false;
      }
      e.details = {"Time: " + when, "Source: " + e.source, "Message: " + e.message, std::string("Kind: ") + (e.alarm ? "alarm" : h.kind == kTracking ? "operation" : "event") + ", category " + std::to_string(h.category),
                   "Severity: " + std::to_string(e.severity) + " of 1000"};
      if (e.alarm) {
        e.details.push_back("Condition: " + condition + (sub.empty() || sub == condition ? "" : ", " + sub));
        e.details.push_back("State: " + e.state);
        e.details.push_back("Active since: " + time_text(e.active_time));
        e.details.push_back("Quality: " + quality_text(h.quality));
      }
      if (!actor.empty()) e.details.push_back((e.alarm ? "Seen by: " : "Done by: ") + actor);
      for (const auto& v : values)
        if (v.type != kEmpty) e.details.push_back("Value: " + text_of(v));
    }
    if (!in.ok()) return kBadStub;
    take_(std::move(b));
    out.u32(kOk);
    return 0;
  }

 private:
  std::function<void(Batch)> take_;
};

class Client : public Engine {
 public:
  explicit Client(const Profile& p) : p_(p) {}
  ~Client() override { stop(); }

  std::string start() override {
    Guid clsid;
    uint32_t ip = 0;
    if (!host(p_, ip)) return "The computer's IP address isn't valid";
    if (!parse_guid(p_.opc_class, clsid)) return "Choose the OPC server first";
    if (p_.set_ip) {
      const std::string iface = net::resolve(p_.iface);
      if (iface.empty()) return "This device has no Ethernet port";
      uint32_t own = 0;
      parse_ip(p_.ip, own);
      if (const std::string e = address_.add(iface, own, p_.prefix); !e.empty()) return e;
    }
    exporter_ = std::make_unique<Exporter>(account(p_));
    exporter_->only_from = ip;
    exporter_->log = [this](const std::string& s) {
      {
        std::lock_guard<std::mutex> l(m_);
        blocked_ = true;
      }
      log.add(s);
    };
    if (const std::string e = exporter_->start(0); !e.empty()) return address_.remove(), e;
    log.add("Waiting for events from " + where());
    running_ = true;
    thread_ = std::thread([this, ip, clsid] { loop(ip, clsid); });
    return "";
  }
  void stop() override {
    if (!running_.exchange(false)) return;
    wake_.notify_all();
    thread_.join();
    exporter_->stop();
    address_.remove();
    log.add("Stopped");
  }

  Status status() const override {
    std::lock_guard<std::mutex> l(m_);
    const auto open = std::count_if(events_.begin(), events_.end(), [](const Event& e) { return e.alarm && e.active; });
    const auto unseen = std::count_if(events_.begin(), events_.end(), [](const Event& e) { return e.can_ack; });
    Status s;
    s.level = !connected_ ? (problem_.empty() ? Status::Level::Waiting : Status::Level::Error) : open || unseen ? Status::Level::Warning : Status::Level::Ok;
    s.text = connected_ ? where() + ": " + std::to_string(open) + " active, " + std::to_string(unseen) + " not seen" : problem_.empty() ? "Connecting to " + where() : problem_;
    if (connected_ && blocked_) s.level = Status::Level::Warning, s.text = kCallHint;
    s.details = {"Computer: " + p_.server_ip, "Program: " + (p_.opc_name.empty() ? p_.opc_class : p_.opc_name), "Vendor: " + vendor_, "Signed in: " + (p_.user.empty() ? std::string("nobody") : p_.user),
                 "Calls from the server: " + std::to_string(calls_), "Events: " + std::to_string(received_), "Acknowledged from here: " + std::to_string(acked_), "Connections: " + std::to_string(connects_)};
    return s;
  }
  std::vector<Event> events() const override {
    std::lock_guard<std::mutex> l(m_);
    return {events_.begin(), events_.end()};
  }
  uint64_t event_count() const override {
    std::lock_guard<std::mutex> l(m_);
    return changes_;
  }
  std::string acknowledge(const Event& e, const std::string& comment) override {
    std::lock_guard<std::mutex> l(m_);
    if (!connected_) return "Not connected";
    if (!e.can_ack) return "Nothing to acknowledge here";
    queue_.push_back({e, comment});
    wake_.notify_all();
    return "";
  }

  // This side has no signals.
  std::vector<Value> values() const override { return {}; }
  std::string set_value(size_t, double) override { return "No such signal"; }
  bool can_set(size_t) const override { return false; }
  void set_signals(const std::vector<Signal>&, const std::vector<int>&) override {}

 private:
  std::string where() const { return p_.opc_name.empty() ? p_.server_ip : p_.opc_name; }

  void take(Batch b) {
    std::vector<std::string> lines;
    {
      std::lock_guard<std::mutex> l(m_);
      ++calls_;
      ++changes_;
      blocked_ = false;
      for (auto& e : b.events) {
        if (!b.refresh) {
          ++received_;
          lines.push_back(e.source + ": " + e.message + (e.alarm ? " (" + e.state + ")" : ""));
        }
        if (e.alarm)  // each alarm stands here once, as it is now
          events_.erase(std::remove_if(events_.begin(), events_.end(), [&](const Event& o) { return o.alarm && o.source == e.source && o.condition == e.condition; }), events_.end());
        events_.push_back(std::move(e));
      }
      while (events_.size() > kKeep) events_.pop_front();
    }
    for (size_t i = 0; i < lines.size() && i < 20; ++i) log.add(lines[i]);
  }

  std::string connect(Remote& c, uint32_t ip, const Guid& clsid) {
    std::vector<Ref> refs;
    server_ = manage_ = point_ = {};
    cookie_ = 0;
    if (const std::string e = c.activate(ip, account(p_), clsid, {iid::kEventServer}, refs, std::max(p_.timeout_ms, 5000)); !e.empty()) return e;
    if (!refs[0]) return "This program is no OPC AE server";
    server_ = refs[0];
    if (Ref common; c.query(server_, iid::kCommon, common)) {
      NdrWriter w;
      w.wstr(std::string("FieldRack"));
      c.call(common, 7, w);
      c.release(common);
    }
    std::string vendor;
    if (const std::string e = check(c, &vendor); !e.empty()) return e;

    NdrWriter w;
    w.u32(1).u32(0).u32(0).u32(1).guid(iid::kSubscription);
    Reply r = c.call(server_, 4, w);
    if (!r.error.empty()) return r.error;
    NdrReader in = r.read();
    const bool there = read_pointer(in, manage_);
    in.u32(), in.u32();
    uint32_t hr = in.u32();
    if (failed(hr) || !there) return "No subscription: " + error_text(failed(hr) ? hr : kUnexpected);
    if (p_.severity > 1) {
      NdrWriter f;
      f.u32(kSimple | kTracking | kCondition).u32(0).u32(0).u32(static_cast<uint32_t>(p_.severity)).u32(1000).u32(0).u32(0).u32(0).u32(0);
      r = c.call(manage_, 3, f);
      if (!r.error.empty()) return r.error;
      if (hr = r.read().u32(); failed(hr)) return "The severity can't be set: " + error_text(hr);
    }

    Ref container;
    if (!c.query(manage_, iid::kPointContainer, container)) return "This server has no way to call back";
    w = {};
    w.guid(iid::kEventSink);
    r = c.call(container, 4, w);
    c.release(container);
    if (!r.error.empty()) return r.error;
    in = r.read();
    if (!read_pointer(in, point_)) return "This server has no way to call back";
    const auto sink = std::make_shared<Sink>([this](Batch b) { take(std::move(b)); });
    if (sink_) exporter_->forget(sink_.get());
    sink_ = sink;
    w = {};
    write_pointer(w, exporter_->give(sink, iid::kEventSink, c.local()));
    r = c.call(point_, 5, w);
    if (!r.error.empty()) return r.error;
    in = r.read();
    cookie_ = in.u32();
    if (hr = in.u32(); failed(hr)) return log.add("The server's reason: " + error_text(hr)), kCallHint;

    // The alarms that are open already.
    w = {};
    w.u32(cookie_);
    r = c.call(manage_, 7, w);
    if (!r.error.empty()) return r.error;
    if (hr = r.read().u32(); failed(hr)) log.add("Older alarms can't be read: " + error_text(hr));
    std::lock_guard<std::mutex> l(m_);
    vendor_ = vendor;
    return "";
  }

  // Asks how the server is.
  std::string check(Remote& c, std::string* vendor) {
    const Reply r = c.call(server_, 3, {});
    if (!r.error.empty()) return r.error;
    if (!vendor) return "";
    NdrReader in = r.read();
    if (!in.ptr()) return "";
    read_time(in), read_time(in), read_time(in);
    in.u16(), in.u16(), in.u16(), in.u16(), in.u16();
    *vendor = in.unique_wstr();
    return "";
  }

  struct Ack {
    Event e;
    std::string comment;
  };
  std::string acknowledge(Remote& c, const Ack& a) {
    NdrWriter w;
    w.u32(1).wstr(p_.user.empty() ? std::string("FieldRack") : p_.user).wstr(a.comment);
    w.u32(1).ptr().wstr(a.e.source);
    w.u32(1).ptr().wstr(a.e.condition);
    w.u32(1);
    write_time(w, a.e.active_time);
    w.u32(1).u32(a.e.cookie);
    const Reply r = c.call(server_, 17, w);
    if (!r.error.empty()) return r.error;
    NdrReader in = r.read();
    std::vector<uint32_t> errors;
    if (in.ptr()) errors = read_list(in);
    const uint32_t hr = in.u32();
    const uint32_t e = !in.ok() ? kUnexpected : errors.empty() ? hr : errors[0];
    log.add((failed(e) ? "Acknowledging failed: " + error_text(e) : e == 0x00040200 ? error_text(e) : std::string("Acknowledged")) + " (" + a.e.source + ", " + a.e.condition + ")");
    std::lock_guard<std::mutex> l(m_);
    if (!failed(e)) ++acked_;
    return "";
  }

  void loop(uint32_t ip, Guid clsid) {
    std::unique_ptr<Remote> c;
    int64_t next = 0;
    while (running_) {
      address_.keep();
      if (!c) {
        auto fresh = std::make_unique<Remote>();
        const std::string why = connect(*fresh, ip, clsid);
        if (!running_) {
          c = std::move(fresh);
          break;
        }
        if (!why.empty()) {
          if (server_) close(*fresh);
          fail(why);
          std::unique_lock<std::mutex> l(m_);
          wake_.wait_for(l, std::chrono::seconds(5), [this] { return !running_; });
          continue;
        }
        c = std::move(fresh);
        {
          std::lock_guard<std::mutex> l(m_);
          connected_ = true;
          ++connects_;
          problem_.clear();
        }
        log.add("Connected to " + where());
        next = now_ms() + 5000;
      }
      Ack a;
      bool have = false;
      {
        std::unique_lock<std::mutex> l(m_);
        wake_.wait_for(l, std::chrono::milliseconds(1000), [this] { return !running_ || !queue_.empty(); });
        if (!queue_.empty()) a = queue_.front(), queue_.pop_front(), have = true;
      }
      if (!running_) break;
      std::string error;
      if (have) error = acknowledge(*c, a);
      if (error.empty() && now_ms() >= next) next = now_ms() + 5000, error = check(*c, nullptr);
      c->keep_alive();
      if (!error.empty()) c.reset(), fail(error);
    }
    if (c && server_) close(*c);
  }

  void close(Remote& c) {
    if (point_ && cookie_) {
      NdrWriter w;
      w.u32(cookie_);
      c.call(point_, 6, w);
    }
    if (point_) c.release(point_);
    if (manage_) c.release(manage_);
    c.release(server_);
  }

  void fail(const std::string& why) {
    bool tell;
    {
      std::lock_guard<std::mutex> l(m_);
      connected_ = false;
      tell = problem_ != why;
      problem_ = why;
      queue_.clear();
    }
    if (tell) log.add(why);
  }

  Profile p_;
  std::unique_ptr<Exporter> exporter_;
  std::shared_ptr<Sink> sink_;
  net::TemporaryAddress address_;
  std::thread thread_;
  std::atomic<bool> running_{false};
  mutable std::mutex m_;
  std::condition_variable wake_;
  std::deque<Event> events_;
  std::deque<Ack> queue_;
  bool connected_ = false, blocked_ = false;
  std::string problem_, vendor_;
  uint64_t changes_ = 0, calls_ = 0, received_ = 0, acked_ = 0, connects_ = 0;
  Ref server_, manage_, point_;
  uint32_t cookie_ = 0;
};

}  // namespace

std::unique_ptr<Engine> make_ae_client(const Profile& p) { return std::make_unique<Client>(p); }

}  // namespace fieldrack::opcda
