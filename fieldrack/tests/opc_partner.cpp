// Test partners for classic OPC, for the sides that FieldRack itself doesn't have:
//   fieldrack_opc_partner da <server ip> <user> <password>   an OPC DA client that gets called back
//   fieldrack_opc_partner ae <own ip> <user> <password>      an OPC AE server with a few events
// Both ends need port 135, so run them in network namespaces of their own.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#include "opcda/common.h"
#include "sim/profile.h"

using namespace fieldrack;
using namespace fieldrack::dcom;
using namespace fieldrack::opcda;

namespace {

void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

class DataSink : public Object {
 public:
  bool has(const Guid& i) const override { return i == iid::kDataCallback || i == iid::kShutdown; }
  uint32_t call(const Guid& i, uint16_t op, const Call& c, NdrReader& in, NdrWriter& out) override {
    out.u32(kOk);
    if (i == iid::kShutdown) return printf("ShutdownRequest \"%s\"\n", in.wstr().c_str()), 0;
    if (op == 3 || op == 4) {
      const uint32_t transaction = in.u32(), group = in.u32(), quality = in.u32(), error = in.u32();
      in.u32();
      const auto clients = read_list(in);
      std::vector<bool> there(in.count(4));
      for (size_t k = 0; k < there.size(); ++k) there[k] = in.ptr();
      std::vector<Variant> v;
      for (const bool t : there) v.push_back(t ? read_body(in) : Variant{});
      std::vector<uint16_t> q(in.count(2));
      for (auto& x : q) x = in.u16();
      std::vector<uint64_t> t(in.count(8));
      for (auto& x : t) x = read_time(in);
      const auto errors = read_list(in);
      printf("%s transaction %u group %u quality %X error %X level %d:", op == 3 ? "OnDataChange" : "OnReadComplete", transaction, group, quality, error, static_cast<int>(c.level));
      for (size_t k = 0; k < clients.size() && in.ok(); ++k) printf(" [%u]=%s q%X e%X", clients[k], v[k].text.c_str(), q[k], errors[k]);
      printf("%s\n", in.ok() && !in.left() ? "" : " BAD STUB");
    } else if (op == 5) {
      const uint32_t transaction = in.u32(), group = in.u32(), error = in.u32();
      in.u32();
      const auto clients = read_list(in), errors = read_list(in);
      printf("OnWriteComplete transaction %u group %u error %X:", transaction, group, error);
      for (size_t k = 0; k < clients.size() && k < errors.size(); ++k) printf(" [%u] e%X", clients[k], errors[k]);
      printf("\n");
    }
    return 0;
  }
};

int da(const char* server, const Account& a) {
  Exporter e(a);
  e.log = [](const std::string& s) { printf("log: %s\n", s.c_str()); };
  if (const std::string x = e.start(0); !x.empty()) return printf("start: %s\n", x.c_str()), 1;
  uint32_t ip = 0;
  sim::parse_ip(server, ip);
  Remote c;
  std::vector<Ref> refs;
  if (const std::string x = c.activate(ip, a, guid("8E4C51B6-3F0D-4B7E-9C1A-46524B530401"), {iid::kServer}, refs, 3000); !x.empty()) return printf("activate: %s\n", x.c_str()), 1;
  const auto sink = std::make_shared<DataSink>();
  const auto advise = [&](const Ref& object, const Guid& kind) {
    Ref container, point;
    c.query(object, iid::kPointContainer, container);
    NdrWriter w;
    w.guid(kind);
    const Reply found = c.call(container, 4, w);
    NdrReader in = found.read();
    read_pointer(in, point);
    w = {};
    write_pointer(w, e.give(sink, kind, c.local()));
    const Reply r = c.call(point, 5, w);
    in = r.read();
    const uint32_t cookie = in.u32();
    printf("advise: %s cookie %u hr %X\n", r.error.c_str(), cookie, in.u32());
  };
  NdrWriter w;
  w.wstr(std::string("Partner")).u32(1).u32(100).u32(77).ptr(false).ptr(false).u32(0).guid(iid::kItemMgt);
  Reply r = c.call(refs[0], 3, w);
  NdrReader in = r.read();
  in.u32(), in.u32();
  Ref manage, async, state;
  read_pointer(in, manage);
  c.query(manage, iid::kAsyncIo2, async);
  c.query(manage, iid::kGroupState, state);
  advise(refs[0], iid::kShutdown);
  advise(manage, iid::kDataCallback);
  w = {};
  w.u32(3).u32(3);
  for (int i = 0; i < 3; ++i) w.ptr(false).ptr().u32(1).u32(static_cast<uint32_t>(10 + i)).u32(0).ptr(false).u16(static_cast<uint16_t>(i == 1 ? kBstr : kEmpty)).u16(0);
  for (const char* n : {"Pump run", "Tank level", "Speed setpoint"}) w.wstr(std::string(n));
  c.call(manage, 3, w);
  nap(400);
  printf("-- async read\n");
  w = {};
  w.u32(2).u32(2).u32(1).u32(3).u32(501);
  c.call(async, 3, w);
  nap(100);
  printf("-- async write\n");
  w = {};
  w.u32(2).u32(2).u32(3).u32(2);
  Variant v{kI4, 1111, "1111"};
  write_variants(w, {v, v});
  w.u32(502);
  c.call(async, 4, w);
  nap(300);
  printf("-- refresh\n");
  w = {};
  w.u16(1).u32(503);
  c.call(async, 5, w);
  nap(100);
  printf("-- group state\n");
  in = (r = c.call(state, 3, {})).read();
  printf("rate %u active %u name ", in.u32(), in.u32());
  printf("%s\n", in.unique_wstr().c_str());
  nap(4000);
  return 0;
}

// ---------- the AE server ----------

struct Alarm {
  uint16_t state = 1 | 2;  // enabled, active
  uint64_t since = file_time_now();
  uint32_t cookie = 41;
};

class EventServer : public Object, public std::enable_shared_from_this<EventServer> {
 public:
  EventServer(Exporter& e, Account a) : exporter_(e), account_(std::move(a)) {}
  bool has(const Guid& i) const override { return i == iid::kEventServer || i == iid::kCommon || i == iid::kSubscription || i == iid::kPointContainer || i == iid::kPoint; }
  uint32_t call(const Guid& i, uint16_t op, const Call& c, NdrReader& in, NdrWriter& out) override {
    if (i == iid::kEventServer && op == 3) {
      out.ptr();
      for (int k = 0; k < 3; ++k) write_time(out, file_time_now());
      out.u16(1).u16(1).u16(10).u16(0).u16(0).ptr().wstr(std::string("Test partner")).u32(kOk);
    } else if (i == iid::kEventServer && op == 4) {
      write_pointer(out, exporter_.give(shared_from_this(), iid::kSubscription, c.local));
      out.u32(0).u32(0).u32(kOk);
    } else if (i == iid::kEventServer && op == 17) {
      in.u32();
      const std::string who = in.wstr(), comment = in.wstr();
      std::string source, condition;
      in.u32(), in.ptr(), source = in.wstr();
      in.u32(), in.ptr(), condition = in.wstr();
      in.u32();
      const uint64_t since = read_time(in);
      in.u32();
      const uint32_t cookie = in.u32();
      const bool right = source == "Tank 1" && condition == "Level" && since == alarm_.since && cookie == alarm_.cookie;
      printf("AckCondition by \"%s\" (%s) %s/%s cookie %u left %zu: %s\n", who.c_str(), comment.c_str(), source.c_str(), condition.c_str(), cookie, in.left(), right ? "right" : "WRONG");
      write_list(out, {right ? kOk : 0xC0040204u});
      out.u32(right ? kOk : kFalse);
      if (right) alarm_.state |= 4, send_ = 4;
    } else if (i == iid::kSubscription && op == 3) {
      const uint32_t types = in.u32(), n = in.u32(), m = in.u32(), low = in.u32(), high = in.u32();
      printf("SetFilter types %u categories %u/%u severity %u-%u left %zu\n", types, n, m, low, high, in.left());
      out.u32(kOk);
    } else if (i == iid::kSubscription && op == 7) {
      printf("Refresh %u\n", in.u32());
      send_ = 1;
      out.u32(kOk);
    } else if (i == iid::kPointContainer && op == 4) {
      write_pointer(out, exporter_.give(shared_from_this(), iid::kPoint, c.local));
      out.u32(kOk);
    } else if (i == iid::kPoint && op == 5) {
      Ref sink;
      read_pointer(in, sink);
      sink.iid = iid::kEventSink;
      const auto fresh = std::make_shared<Remote>();
      const std::string e = fresh->attach(c.peer, account_, sink, 3000);
      printf("Advise: %s\n", e.empty() ? "ok" : e.c_str());
      if (e.empty()) remote_ = fresh, sink_ = sink, ready_ = true;
      out.u32(5).u32(e.empty() ? kOk : kCannotConnect);
    } else if (i == iid::kPoint && op == 6) {
      printf("Unadvise %u\n", in.u32());
      out.u32(kOk);
    } else if (i == iid::kCommon) {
      printf("Client is \"%s\"\n", in.wstr().c_str());
      out.u32(kOk);
    } else {
      return kBadOpnum;
    }
    return 0;
  }

  // ONEVENTSTRUCT as in the standard: first all the fixed parts, then each one's texts and values.
  void events(bool refresh, bool alarm, int plain) {
    NdrWriter w;
    const auto n = static_cast<uint32_t>(alarm + plain);
    w.u32(1).u32(refresh).u32(refresh).u32(n).u32(n);
    const uint64_t now = file_time_now();
    if (alarm) {
      w.u16(1).u16(alarm_.state).ptr();
      write_time(w, now);
      w.ptr().u32(4).u32(100).u32(800).ptr().ptr().u16(0xC0).u16(0).u32(!(alarm_.state & 4));
      write_time(w, alarm_.since);
      w.u32(alarm_.cookie).u32(2).ptr().ptr();
    }
    for (int i = 0; i < plain; ++i) {
      w.u16(0).u16(0).ptr();
      write_time(w, now);
      w.ptr().u32(i % 2 ? 2 : 1).u32(200).u32(100).ptr(false).ptr(false).u16(0).u16(0).u32(0);
      write_time(w, 0);
      w.u32(0).u32(0).ptr(false).ptr(i % 2);
    }
    if (alarm) {
      w.wstr(std::string("Tank 1")).wstr(std::string("Level too high")).wstr(std::string("Level")).wstr(std::string("HighHigh"));
      write_variants(w, {{kR8, 97.5, "97.5"}, from_text("Area A")});
      w.wstr(std::string(alarm_.state & 4 ? "osa" : ""));
    }
    for (int i = 0; i < plain; ++i) {
      w.wstr(std::string("Pump ") + std::to_string(i + 1)).wstr(std::string(i % 2 ? "Setpoint changed" : "Pump started"));
      if (i % 2) w.wstr(std::string("Operator"));
    }
    const Reply r = remote_->call(sink_, 3, w);
    NdrReader in = r.read();
    printf("OnEvent refresh %d count %u: %s %X\n", refresh, n, r.error.c_str(), r.error.empty() ? in.u32() : r.fault);
  }
  void run() {
    for (int tick = 0;; ++tick) {
      nap(100);
      if (!ready_) continue;
      const int what = send_.exchange(0);
      if (what == 1) events(true, true, 0);
      if (what == 4) events(false, true, 0);
      if (tick % 15 == 14) events(false, false, 2);
    }
  }

 private:
  Exporter& exporter_;
  Account account_;
  Alarm alarm_;
  std::shared_ptr<Remote> remote_;
  Ref sink_;
  std::atomic<int> send_{0};
  std::atomic<bool> ready_{false};
};

int ae(const char* own, const Account& a, const Account& calls) {
  Exporter e(a);
  e.log = [](const std::string& s) { printf("log: %s\n", s.c_str()); };
  const auto server = std::make_shared<EventServer>(e, calls);
  e.classes[guid("11111111-2222-3333-4444-555555555555")] = [&](const Call&) { return server; };
  uint32_t ip = 0;
  sim::parse_ip(own, ip);
  if (const std::string x = e.start(ip); !x.empty()) return printf("start: %s\n", x.c_str()), 1;
  server->run();
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  const std::string what = argc > 1 ? argv[1] : "";
  if (what == "da" && argc > 4) return da(argv[2], {argv[3], argv[4], ""});
  // A second name: the user the server runs as, when that is somebody else.
  if (what == "ae" && argc > 4) return ae(argv[2], {argv[3], argv[4], ""}, argc > 5 ? Account{argv[5], "x", ""} : Account{argv[3], argv[4], ""});
  return 2;
}
