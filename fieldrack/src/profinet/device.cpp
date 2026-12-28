// The IO device: found and named over DCP, connected over RPC, then exchanging cyclic data.
#include <arpa/inet.h>

#include <algorithm>
#include <cstring>
#include <mutex>

#include "profinet/engines.h"
#include "profinet/gsdml.h"
#include "profinet/runtime.h"

namespace fieldrack::profinet {

using namespace sim;

namespace {

constexpr int kSlots = kPnSlots, kSlotBytes = kPnSlotBytes;
constexpr uint16_t kMyAlarmRef = 1;

std::string pad(const std::string& s, size_t n) { return s.size() >= n ? s.substr(0, n) : s + std::string(n - s.size(), ' '); }

class Device : public Engine, private Runtime {
 public:
  explicit Device(const Profile& p) : p_(p), im_{pad("", 54), pad("", 16), pad("", 54)} {
    if (copy() && p_.plugged.empty()) p_.plugged = p_.expected.modules;
    for (const auto& s : p_.signals) if (s.area == Area::PnInput) encode(s, s.value, in_[s.slot] + s.address);
  }
  ~Device() override { stop(); }

  std::string start() override {
    const std::string iface = net::resolve(p_.iface);
    if (std::string e = open(iface); !e.empty()) return close_all(), e;
    if (p_.set_ip) {
      uint32_t ip = 0;
      parse_ip(p_.ip, ip);
      if (net::taken(iface, ip)) return close_all(), p_.ip + " is already used by another device on the cable. " + (copy() ? "Unplug the original first" : "Settings: choose another one");
      if (const std::string e = apply_ip(ip, ~0u << (32 - p_.prefix), 0); !e.empty()) return close_all(), address_.remove(), e;
    } else if (const std::string e = open_rpc(iface == "lo" ? INADDR_LOOPBACK + 1 : 0); !e.empty()) {
      return close_all(), e;
    }
    t0_ = now_us();
    log.add("PROFINET device \"" + p_.station + "\" on " + iface + (ip_ ? ", " + ip_text(ip_) : ", no IP address yet"));
    run_thread();
    return "";
  }

  void stop() override {
    if (!running_) return;
    stop_thread();
    if (ar_.active) abort(0, true);
    close_all();
    address_.remove();
    log.add("Stopped");
  }

  Status status() const override {
    std::lock_guard<PiMutex> l(m_);
    Status s;
    if (!ar_.active) {
      s.level = Status::Level::Waiting;
      s.text = p_.station.empty() ? "Waiting to be named over DCP" : !ip_ ? "\"" + p_.station + "\" waits for an IP address" : "\"" + p_.station + "\" waits for a controller";
    } else if (!ar_.ready) {
      s.level = Status::Level::Waiting;
      s.text = "Connecting to " + ar_.controller;
    } else {
      s.level = !out_valid_ || fault_ ? Status::Level::Warning : Status::Level::Ok;
      s.text = "Connected to " + ar_.controller + (fault_ ? ", fault on" : !out_run_ ? ", PLC in STOP" : "");
    }
    s.details = {"Name of station: " + (p_.station.empty() ? "(none)" : p_.station), "IP address: " + (ip_ ? ip_text(ip_) : "(none)"), "MAC: " + net::mac_text(mac_)};
    if (ar_.active) {
      s.details.push_back("Controller: " + ar_.controller + ", " + ip_text(ar_.ip));
      for (const auto& t : ar_.out_cycle.lines()) s.details.push_back(t);
      s.details.push_back("Received " + std::to_string(ar_.watch.received) + ", lost " + std::to_string(ar_.watch.lost));
    }
    s.details.push_back("Connections: " + std::to_string(connects_) + ", aborted: " + std::to_string(aborts_));
    s.details.push_back(realtime() ? "Real-time priority: on" : "Real-time priority: not allowed");
    for (const auto& m : p_.plugged)
      if (m.slot) s.details.push_back("Slot " + std::to_string(m.slot) + ": " + m.name);
    return s;
  }

  std::vector<Value> values() const override {
    std::lock_guard<PiMutex> l(m_);
    std::vector<Value> v;
    for (const auto& s : p_.signals) {
      const bool in = s.area == Area::PnInput;
      Value x;
      x.v = decode(s, (in ? in_ : out_)[s.slot] + s.address);
      const int bytes = wire_bytes(s);
      const Part* part = nullptr;
      bool any = false;
      for (const auto& q : ar_.parts) {
        const int base = in ? q.in_base : q.out_base, size = in ? q.in : q.out;
        if (!q.known || q.slot != s.slot || !size) continue;
        any = true;
        if (s.address >= base && s.address + bytes <= base + size) part = &q;
      }
      if (!ar_.ready) x.error = "Not connected", x.good = false;
      else if (!part) x.error = any ? "Outside the module in this slot" : std::string("The PLC has no ") + (in ? "input" : "output") + " module here";
      else if (!in && !part->good) x.error = out_run_ ? "The PLC marks this output as bad" : "The PLC is in STOP";
      else x.good = true;
      v.push_back(x);
    }
    return v;
  }
  bool can_set(size_t i) const override { return i < p_.signals.size() && p_.signals[i].area == Area::PnInput; }
  std::string set_value(size_t i, double v) override {
    if (!can_set(i)) return "The PLC sets the outputs";
    std::lock_guard<PiMutex> l(m_);
    p_.signals[i].wave = Wave::Manual;
    encode(p_.signals[i], v, in_[p_.signals[i].slot] + p_.signals[i].address);
    return "";
  }

  void set_signals(const std::vector<Signal>& signals, const std::vector<int>& from) override {
    std::vector<Signal> next = signals;  // allocated before the lock: the cyclic thread waits for it
    std::lock_guard<PiMutex> l(m_);
    p_.signals.swap(next);
    memset(old_in_, 0, sizeof old_in_);
    std::swap(in_, old_in_);  // bytes that no signal uses any more go back to 0
    for (size_t i = 0; i < signals.size(); ++i) {
      const Signal& s = signals[i];
      if (s.area == Area::PnInput) encode(s, from[i] < 0 ? s.value : decode(s, old_in_[s.slot] + s.address), in_[s.slot] + s.address);
    }
  }

  std::vector<std::string> faults() const override { return {"None", "Mark inputs as bad", "Report a station problem", "Stop sending (drop out)"}; }
  int fault() const override { return fault_; }
  void set_fault(int f) override {
    fault_ = f;
    log.add("Fault: " + faults()[static_cast<size_t>(f)]);
  }

  bool take_profile_change(Profile& p) override {
    std::lock_guard<PiMutex> l(m_);
    if (!changed_) return false;
    changed_ = false;
    p.station = p_.station;
    p.set_ip = p_.set_ip;
    p.ip = p_.ip;
    p.prefix = p_.prefix;
    p.plugged = p_.plugged;
    return true;
  }

 private:
  struct Part {             // one submodule in the cyclic frames; offsets -1: not there
    uint16_t slot, subslot, in, out;
    bool known;
    int in_base = 0, out_base = 0;   // where its bytes start in the slot's signal addresses
    bool good = false;               // its outputs
    int in_at = -1, in_iocs = -1;    // input frame: data and IOPS, consumer status of our outputs
    int out_at = -1, out_iocs = -1;  // output frame
  };
  struct Ar {
    bool active = false, ready = false;
    int64_t since = 0;
    Uuid id{};
    uint16_t session = 0;
    std::string controller;
    Mac mac{};
    uint32_t ip = 0;
    Uuid object{};
    uint16_t alarm_ref = 0;
    Iocr in, out;
    std::vector<Part> parts;
    Cycle out_cycle;        // our frames to the controller
    Watch watch;
    bool params_done = false;
    Rpc ready_call;         // our ApplicationReady request
    int64_t ready_next = 0;
    int ready_tries = 0;
    std::vector<ExpectedSub> wrong;
  };

  // Another device's identity and modules, or FieldRack's own.
  bool copy() const { return !p_.expected.modules.empty(); }
  uint32_t head() const { return copy() ? p_.expected.modules[0].ident : kDapIdent; }
  uint32_t head_sub() const { return copy() && !p_.expected.modules[0].subs.empty() ? p_.expected.modules[0].subs[0].ident : kDapIdent; }

  // ---------- addressing ----------

  Station me() const {
    Station s;
    s.mac = mac_;
    s.name = p_.station;
    s.type = copy() ? p_.expected.product : kProduct;
    s.vendor = copy() ? p_.expected.vendor : kVendorId;
    s.device = copy() ? p_.expected.device : kDeviceId;
    s.role = 1;
    s.ip = ip_;
    s.mask = mask_;
    s.gateway = gateway_;
    return s;
  }

  std::string apply_ip(uint32_t ip, uint32_t mask, uint32_t gateway) {
    address_.remove();
    int prefix = 0;
    for (uint32_t m = mask; m & 0x80000000u; m <<= 1) ++prefix;
    if (ip)
      if (const std::string e = address_.add(iface_, ip, prefix); !e.empty()) return e;
    {
      std::lock_guard<PiMutex> l(m_);
      ip_ = ip;
      mask_ = ip ? mask : 0;
      gateway_ = gateway;
    }
    return open_rpc(ip);  // bound to the address, so answers leave with it even when the port has others
  }

  void on_dcp(const Frame& f, const Dcp& d) {
    if (d.type != 0) return;
    if (d.service != 4) {
      const Bytes a = answer_dcp(f, d, me());
      if (a.empty()) return;
      // Many stations answer "identify all": spread the answers as the request asks.
      const int slots = d.service == 5 ? std::clamp<int>(d.delay, 1, 0x1900) : 1;
      dcp_answer_ = a;
      dcp_at_ = now_us() + (slots > 1 ? (mac_[4] << 8 | mac_[5]) % slots * 10000 : 0);
      return;
    }
    if (f.id != kDcpGetSet || f.dst != mac_) return;
    Dcp a;
    a.service = 4;
    a.type = 1;
    a.xid = d.xid;
    bool drop = false;
    std::vector<std::function<void()>> after;
    for (const auto& b : d.blocks) {
      uint8_t error = 0;
      const bool permanent = b.info & 1;
      switch (b.option << 8 | b.sub) {
        case 0x0102: {
          Reader r(b.value);
          const uint32_t ip = r.u32(), mask = r.u32(), gw = r.u32();
          const uint32_t host = ~mask;
          if (!r.ok() || (host & (host + 1)) != 0 || (ip && (ip >> 24 == 127) != (iface_ == "lo")) || ip >> 28 >= 14 || (ip && !mask)) {
            error = 3;
            break;
          }
          if (ip == ip_ && mask == mask_) {
            gateway_ = gw;
          } else if (ar_.active) {
            error = 5;  // the address stays while a controller is connected
            break;
          } else if (const std::string e = apply_ip(ip, mask, gw); !e.empty()) {
            log.add(e);
            error = 5;
            break;
          } else {
            log.add(ip ? "IP address set to " + ip_text(ip) : "IP address removed");
          }
          if (permanent) after.push_back([this, ip, mask] {
            p_.set_ip = ip != 0;
            p_.ip = ip_text(ip);
            p_.prefix = __builtin_popcount(mask);
            changed_ = true;
          });
          break;
        }
        case 0x0202: {
          const std::string name(b.value.begin(), b.value.end());
          if (!name.empty() && !check_station_name(name).empty()) {
            error = 3;
            break;
          }
          if (name == p_.station) break;
          log.add("Name of station set to \"" + name + "\"");
          drop = true;
          after.push_back([this, name, permanent] {
            p_.station = name;
            if (permanent) changed_ = true;
          });
          break;
        }
        case 0x0503:
          log.add("Flash the LED: this is \"" + p_.station + "\"");
          break;
        case 0x0505:
        case 0x0506:
          log.add("Reset to factory settings");
          drop = true;
          after.push_back([this] {
            p_.station.clear();
            p_.set_ip = false;
            p_.ip = "0.0.0.0";
            changed_ = true;
          });
          break;
        default: error = b.option == 1 || b.option == 2 || b.option == 5 ? 2 : 1;
      }
      if (b.option == 5 && b.sub == 1) error = 0;  // start of a transaction
      if (b.option == 5 && b.sub == 2) error = 0;  // end of a transaction
      a.blocks.push_back({5, 4, 0, {b.option, b.sub, error}});
    }
    send_raw(make_frame(f.src, mac_, kDcpGetSet, make_dcp(a)));
    if (drop && ar_.active) abort(0xCF81FD11, true);
    {
      std::lock_guard<PiMutex> l(m_);
      for (auto& fn : after) fn();
    }
    const bool reset = std::any_of(d.blocks.begin(), d.blocks.end(), [](const DcpBlock& b) { return b.option == 5 && (b.sub == 5 || b.sub == 6); });
    if (reset && ip_) apply_ip(0, 0, 0);
  }

  // ---------- connection ----------

  void on_frame(const Frame& f) override {
    if (f.id >= 0xfefc && f.id <= 0xfeff) {
      Dcp d;
      if (parse_dcp(f, d)) on_dcp(f, d);
      return;
    }
    if (!ar_.active || f.src != ar_.mac) return;
    if (f.id == ar_.out.frame_id) return on_output(f);
    if (f.id == 0xfc01 || f.id == 0xfe01) {
      Alarm a;
      if (!parse_alarm(f.body, a) || a.dst_ref != kMyAlarmRef || a.src_ref != ar_.alarm_ref) return;
      if (a.type == 4) {
        const uint32_t s = a.data.size() >= 4 ? Reader(a.data).u32() : 0;
        log.add("The controller ended the connection. " + (s ? status_text(s) : ""));
        abort(0, false);
      }
    }
  }

  void on_output(const Frame& f) {
    const size_t len = ar_.out.data_length;
    if (f.body.size() < len + 4) return;
    const uint8_t* tail = f.body.data() + f.body.size() - 4;
    const uint8_t status = tail[2];
    if (!(status & 4) || tail[3] != 0) return;  // data not valid
    if (!ar_.watch.frame(static_cast<uint16_t>(tail[0] << 8 | tail[1]), now_us())) return;
    std::lock_guard<PiMutex> l(m_);
    const bool run = status & 0x10;
    if (run != out_run_ && ar_.ready) log.add(run ? "The PLC is in RUN" : "The PLC is in STOP");
    out_run_ = run;
    out_valid_ = true;
    for (auto& q : ar_.parts) {
      if (q.out_at < 0 || !q.known) continue;
      const bool good = f.body[static_cast<size_t>(q.out_at + q.out)] & 0x80;
      if (q.out) {
        q.good = good && run;
        if (good && run) memcpy(out_[q.slot] + q.out_base, f.body.data() + q.out_at, q.out);
        else if (!good) memset(out_[q.slot] + q.out_base, 0, q.out);  // the safe value of an output is 0
      }
    }
  }

  void send_input(int64_t now) {
    Bytes body(static_cast<size_t>(ar_.in.data_length) + 4);
    uint8_t status = 0x35;  // run, valid, primary, no problem
    // The UI holds the lock only for microseconds; when it does, the last image is sent again.
    if (m_.try_lock()) {
      const double t = static_cast<double>(now - t0_) / 1e6;
      if (now - wave_at_ > 10000) {
        wave_at_ = now;
        for (size_t i = 0; i < p_.signals.size(); ++i) {
          const Signal& s = p_.signals[i];
          if (s.area == Area::PnInput && s.wave != Wave::Manual) encode(s, wave_value(s, t, static_cast<unsigned>(i) + 1), in_[s.slot] + s.address);
        }
      }
      const uint8_t good = ar_.params_done && fault_ != 1 ? 0x80 : 0;
      for (const auto& q : ar_.parts) {
        if (q.in_at >= 0) {
          if (q.known && q.in) memcpy(body.data() + q.in_at, in_[q.slot] + q.in_base, q.in);
          body[static_cast<size_t>(q.in_at + q.in)] = q.known ? (q.in ? good : 0x80) : 0;
        }
        if (q.in_iocs >= 0) body[static_cast<size_t>(q.in_iocs)] = q.known ? 0x80 : 0;
      }
      m_.unlock();
      image_ = body;
    } else if (image_.size() == body.size()) {
      body = image_;
    }
    if (fault_ == 2) status = 0x15;
    const size_t at = body.size() - 4;
    body[at] = static_cast<uint8_t>(ar_.out_cycle.counter >> 8);
    body[at + 1] = static_cast<uint8_t>(ar_.out_cycle.counter);
    body[at + 2] = status;
    body[at + 3] = 0;
    if (fault_ != 3) send_raw(make_frame(ar_.mac, mac_, ar_.in.frame_id, body, 0xc000));
    ar_.out_cycle.tick(now);
  }

  int64_t on_time(int64_t now) override {
    int64_t next = now + 100000;
    if (!dcp_answer_.empty()) {
      if (now >= dcp_at_) send_raw(dcp_answer_), dcp_answer_.clear();
      else next = std::min(next, dcp_at_);
    }
    if (now >= second_) {
      second_ = now + 1000000;
      if (!ar_.active) {  // not while cyclic frames are due: this takes a while
        address_.keep();
        idle_waves(now);
      }
      if (now >= lldp_) send_lldp(), lldp_ = now + 5000000;
    }
    if (!ar_.active) return std::min(next, now + 100000);
    if (now >= ar_.out_cycle.due()) send_input(now);
    next = std::min(next, ar_.out_cycle.due());
    if (ar_.ready && ar_.watch.expired(now)) {
      log.add("No data from the controller any more");
      abort(0xCF81FD05, true);
      return now;
    }
    if (!ar_.ready && now - ar_.since > 60000000) {
      log.add("The controller never finished the start-up");
      abort(0xCF81FD05, true);
      return now;
    }
    if (ar_.params_done && !ar_.ready && now >= ar_.ready_next) {
      if (++ar_.ready_tries > 5) {
        log.add("The controller doesn't confirm that the device is ready");
        abort(0xCF81FD10, true);
        return now;
      }
      sockaddr_in to{};
      to.sin_family = AF_INET;
      to.sin_addr.s_addr = htonl(ar_.ip);
      to.sin_port = htons(kRpcPort);
      send_rpc(make_rpc(ar_.ready_call), to, true);
      ar_.ready_next = now + 2000000;
    }
    return next;
  }

  void idle_waves(int64_t now) {
    std::lock_guard<PiMutex> l(m_);
    for (size_t i = 0; i < p_.signals.size(); ++i) {
      const Signal& s = p_.signals[i];
      if (s.area == Area::PnInput && s.wave != Wave::Manual)
        encode(s, wave_value(s, static_cast<double>(now - t0_) / 1e6, static_cast<unsigned>(i) + 1), in_[s.slot] + s.address);
    }
  }

  void send_lldp() {
    // Neighbours and PLCs read the topology from this.
    const auto tlv = [](Writer& w, unsigned type, const Bytes& v) { w.u16(type << 9 | static_cast<unsigned>(v.size())).bytes(v); };
    Writer w;
    const Mac to{0x01, 0x80, 0xc2, 0, 0, 0x0e};
    w.bytes(to.data(), 6).bytes(mac_.data(), 6).u16(0x88cc);
    Writer chassis;
    if (p_.station.empty()) chassis.u8(4).bytes(mac_.data(), 6);
    else chassis.u8(7).text(p_.station);
    tlv(w, 1, chassis.b);
    tlv(w, 2, Writer().u8(7).text("port-001").b);
    tlv(w, 3, {0, 20});
    tlv(w, 127, Writer().u8(0).u8(0x0e).u8(0xcf).u8(5).bytes(mac_.data(), 6).b);  // PNO: chassis MAC
    w.u16(0);
    if (w.size() < 60) w.zeros(60 - w.size());
    send_raw(w.b);
  }

  void abort(uint32_t status, bool tell, bool released = false) {
    if (tell) {
      Alarm a{ar_.alarm_ref, kMyAlarmRef, 4, 0xffff, 0xfffe, Writer().u32(status ? status : 0xCF81FD11).b};
      send_raw(make_frame(ar_.mac, mac_, 0xfe01, make_alarm(a), 0xa000));
    }
    std::lock_guard<PiMutex> l(m_);
    ar_ = Ar{};
    if (!released) ++aborts_;
    out_run_ = out_valid_ = false;
    memset(out_, 0, sizeof out_);
  }

  void on_rpc(const Bytes& pdu, const sockaddr_in& from, bool own_call) override {
    Rpc part;
    if (!parse_rpc(pdu.data(), pdu.size(), part)) return;
    if (own_call || part.ptype == kResponse) {
      if (part.ptype == kResponse && ar_.active && part.activity == ar_.ready_call.activity && !ar_.ready) {
        uint32_t status = 0;
        Bytes blocks;
        if (parse_response_body(part, status, blocks) && status == 0) {
          {
            std::lock_guard<PiMutex> l(m_);
            ar_.ready = true;
            ar_.watch.last = now_us();
          }
          log.add("Connected to " + ar_.controller + ", cycle " + std::to_string(ar_.in.cycle_us() / 1000).substr(0, 5) + " ms");
        }
      }
      return;
    }
    if (part.ptype == kPing) {
      part.ptype = part.activity == done_activity_ && part.seq == done_seq_ ? kWorking : kNoCall;
      part.body.clear();
      return send_rpc(make_rpc(part), from, false);
    }
    if (part.ptype != kRequest || part.interface != kDeviceInterface) return;
    Rpc call;
    Bytes fack;
    const bool whole = join_.feed(part, call, fack);
    if (!fack.empty()) send_rpc(fack, from, false);
    if (!whole) return;
    if (call.activity == done_activity_ && call.seq == done_seq_ && !done_answer_.empty()) {
      for (const auto& d : done_answer_) send_rpc(d, from, false);  // our answer got lost: send it again
      return;
    }
    uint32_t max = 0, status = 0;
    Bytes blocks, out;
    if (!parse_request_body(call, blocks, max)) return;
    Rpc a = call;
    a.ptype = kResponse;
    a.flags = kLastFrag | kNoFack;
    a.flags2 = 0;
    a.boot = 1;
    a.little = false;
    after_answer_ = 0;
    switch (call.op) {
      case kConnect: status = on_connect(blocks, ntohl(from.sin_addr.s_addr), out); break;
      case kRelease:
      case kControl: status = on_control(blocks, call.op, out); break;
      case kWrite: status = on_write(blocks, out); break;
      case kRead:
      case kReadImplicit: status = on_read(blocks, out); break;
      default: status = 0x81810500;
    }
    a.body = response_body(status, status ? Bytes{} : out, max, false);
    done_answer_ = make_rpc_fragments(a);
    done_activity_ = call.activity;
    done_seq_ = call.seq;
    for (const auto& d : done_answer_) send_rpc(d, from, false);
    if (after_answer_ == 1) {
      log.add("The controller released the connection");
      abort(0, false, true);
    } else if (after_answer_ == 2) {
      ar_.params_done = true;
      ar_.ready_next = now_us();
    }
  }

  uint32_t on_connect(const Bytes& blocks, uint32_t ip, Bytes& out) {
    Connect c;
    if (const uint32_t e = parse_connect(blocks, c)) return e;
    if (c.ar_type != 1 && c.ar_type != 6) return reject(1, 4);
    if (access_only(c)) {
      access_ = c.ar;
      Writer w;
      begin_block(w, 0x8101);
      w.u16(c.ar_type).bytes(c.ar.data(), 16).u16(c.session).bytes(mac_.data(), 6).u16(kRpcPort);
      end_block(w, 0);
      out = w.b;
      return 0;
    }
    if (ar_.active && c.initiator != ar_.mac && c.ar != ar_.id) return 0xDB814004;  // one controller at a time
    const auto input = std::find_if(c.iocrs.begin(), c.iocrs.end(), [](const Iocr& i) { return i.type == 1; });
    const auto output = std::find_if(c.iocrs.begin(), c.iocrs.end(), [](const Iocr& i) { return i.type == 2; });
    if (c.iocrs.size() != 2 || input == c.iocrs.end() || output == c.iocrs.end()) return reject(2, 4);
    for (const Iocr& i : c.iocrs) {
      if (i.data_length > 1440 || i.data_length < 40) return reject(2, 8);
      if (i.send_clock < 8 || i.send_clock > 128) return reject(2, 10);
      if (i.reduction < 1 || i.reduction > 512 || i.cycle_us() < 1000) return reject(2, 11);
      if (i.hold < 1) return reject(2, 16);
    }
    if (input->frame_id < 0x8000 || input->frame_id > 0xf7ff) return reject(2, 9);
    if (output->frame_id == 0xffff) output->frame_id = input->frame_id == 0x8001 ? 0x8002 : 0x8001;
    Ar n;
    std::vector<PnModule> plugged;
    std::vector<ExpectedSub> wrong;
    int other = -1;
    for (const auto& e : c.expected) {
      Part q{e.slot, e.subslot, e.in, e.out, false};
      for (const auto& o : n.parts) if (o.slot == e.slot) q.in_base += o.in, q.out_base += o.out;
      if (plugged.empty() || plugged.back().slot != e.slot) plugged.push_back({e.slot, e.module, "", {}});
      if (copy()) {
        // The controller's project decides what is plugged, but the head has to be the copied one.
        const auto& mine = p_.expected.modules;
        const auto m = std::find_if(mine.begin(), mine.end(), [&](const PnModule& x) { return x.slot == e.slot && x.ident == e.module; });
        q.known = e.slot < kSlots && q.in_base + e.in <= kSlotBytes && q.out_base + e.out <= kSlotBytes && (e.slot || m != mine.end());
        if (m != mine.end()) plugged.back().name = m->name;
        else if (other < 0 && q.known) other = e.slot;
      } else if (e.slot == 0) {
        q.known = e.module == kDapIdent && !e.in && !e.out;
      } else {
        PnModule m;
        q.known = e.slot <= 16 && catalog_module(e.module, m) && e.subslot == 1 && m.subs[0].ident == e.submodule && m.subs[0].in == e.in && m.subs[0].out == e.out;
        plugged.back().name = q.known ? m.name : "unknown module";
      }
      plugged.back().subs.push_back({e.subslot, e.submodule, e.in, e.out, {}});
      if (!q.known) wrong.push_back(e);
      n.parts.push_back(q);
    }
    // Where each submodule's data and status bytes are in the two frames.
    const auto place = [&](const std::vector<IoObject>& list, const Iocr& cr, bool data, int Part::*field) {
      for (const auto& o : list) {
        const auto q = std::find_if(n.parts.begin(), n.parts.end(), [&](const Part& x) { return x.slot == o.slot && x.subslot == o.subslot; });
        if (q == n.parts.end()) return false;
        const int size = data ? (cr.type == 1 ? q->in : q->out) + 1 : 1;
        if (o.offset + size > cr.data_length) return false;
        (*q).*field = o.offset;
      }
      return true;
    };
    if (!place(input->data, *input, true, &Part::in_at) || !place(input->iocs, *input, false, &Part::in_iocs) ||
        !place(output->data, *output, true, &Part::out_at) || !place(output->iocs, *output, false, &Part::out_iocs))
      return reject(2, 24);
    if (ar_.active) {
      log.add("The controller connects again");
      abort(0, false);
    }
    const int64_t now = now_us();
    n.active = true;
    n.since = now;
    n.id = c.ar;
    n.session = c.session;
    n.controller = c.name.empty() ? ip_text(ip) : c.name;
    n.mac = c.initiator;
    n.ip = ip;
    n.object = c.initiator_object;
    n.alarm_ref = c.alarm_ref;
    n.in = *input;
    n.out = *output;
    n.out_cycle.begin(*input, now);
    n.watch.begin(*output, now);

    Writer w;
    begin_block(w, 0x8101);
    w.u16(c.ar_type).bytes(c.ar.data(), 16).u16(c.session).bytes(mac_.data(), 6).u16(kRpcPort);
    end_block(w, 0);
    for (const Iocr* i : {&n.in, &n.out}) {
      const size_t at = w.size();
      begin_block(w, 0x8102);
      w.u16(i->type).u16(i->reference).u16(i->frame_id);
      end_block(w, at);
    }
    size_t at = w.size();
    begin_block(w, 0x8103);
    w.u16(1).u16(kMyAlarmRef).u16(200);
    end_block(w, at);
    if (!wrong.empty()) {
      at = w.size();
      begin_block(w, 0x8104);
      put_diff(w, wrong);
      end_block(w, at);
      n.wrong = wrong;
      log.add(copy() && wrong[0].slot == 0 ? "The PLC expects another version of this device" : "The PLC expects " + std::to_string(wrong.size()) + " module(s) that FieldRack doesn't have");
    }
    if (other >= 0) log.add("The PLC has another module in slot " + std::to_string(other) + " than the copied device. Taken as the PLC wants it");
    if (c.properties & 0x40000000u) {
      at = w.size();
      begin_block(w, 0x8106);
      w.u16(static_cast<unsigned>(p_.station.size())).text(p_.station).align(4);
      end_block(w, at);
    }
    out = w.b;
    std::lock_guard<PiMutex> l(m_);
    ar_ = std::move(n);
    ++connects_;
    p_.plugged = plugged;
    changed_ = true;
    image_.clear();
    return 0;
  }

  static void put_diff(Writer& w, const std::vector<ExpectedSub>& wrong) {
    std::vector<uint16_t> slots;
    for (const auto& e : wrong) if (slots.empty() || slots.back() != e.slot) slots.push_back(e.slot);
    w.u16(1).u32(0).u16(static_cast<unsigned>(slots.size()));
    for (const uint16_t slot : slots) {
      const auto mine = [&](const ExpectedSub& e) { return e.slot == slot; };
      const auto first = std::find_if(wrong.begin(), wrong.end(), mine);
      w.u16(slot).u32(first->module).u16(0).u16(static_cast<unsigned>(std::count_if(wrong.begin(), wrong.end(), mine)));  // 0: no module
      for (const auto& e : wrong) if (e.slot == slot) w.u16(e.subslot).u32(e.submodule).u16(0);                            // 0: no submodule
    }
  }

  uint32_t on_control(const Bytes& blocks, uint16_t op, Bytes& out) {
    Control c;
    if (!parse_control(blocks, c)) return op == kRelease ? 0xDC812800 : 0xDD811400;
    if (op == kRelease && c.ar == access_ && access_ != Uuid{}) {
      access_ = Uuid{};
      out = make_control({static_cast<uint16_t>(c.type | 0x8000), c.ar, c.session, 8});
      return 0;
    }
    if (!ar_.active || c.ar != ar_.id || c.session != ar_.session) return op == kRelease ? 0xDC814005 : 0xDD814005;  // unknown connection
    if (op == kRelease) after_answer_ = 1;
    else if (c.type == 0x0110) after_answer_ = ar_.params_done ? 0 : 2;
    else if (c.type != 0x0118 && c.type != 0x0116 && c.type != 0x0117) return 0xDD811608;
    if (after_answer_ == 2) {
      Rpc& r = ar_.ready_call;
      r = Rpc{};
      r.flags = kIdempotent;
      r.object = ar_.object;
      r.interface = kControllerInterface;
      r.activity = random_uuid();
      r.op = kControl;
      r.body = request_body(make_control({0x0112, ar_.id, ar_.session, 2}), false, 1340);
      ar_.ready_tries = 0;
    }
    out = make_control({static_cast<uint16_t>(c.type | 0x8000), c.ar, c.session, 8});
    return 0;
  }

  uint32_t on_write(const Bytes& blocks, Bytes& out) {
    Writer w;
    Reader r(blocks);
    const auto one = [&](Reader& from, bool& ok) {
      Block b{0, 0, Reader(nullptr, 0)};
      Record rec;
      ok = next_block(from, b) && b.type == 0x0008 && get_record(b, rec) && rec.length <= from.left();
      return rec;
    };
    bool ok = false;
    const Record outer = one(r, ok);
    if (!ok) return 0xDF800800;
    const bool access = access_ != Uuid{} && outer.ar == access_;
    if (!access && (!ar_.active || outer.ar != ar_.id)) return 0xDF814005;
    Record answer = outer;
    answer.length = 0;
    if (outer.index != 0xe040) {
      const uint32_t s = write_record(outer, r.bytes(outer.length));
      put_record(w, 0x8008, answer, s);
      out = w.b;
      return s;
    }
    put_record(w, 0x8008, answer);
    Reader inner = r.sub(outer.length);
    while (inner.left() >= 64) {
      const Record rec = one(inner, ok);
      if (!ok) return 0xDF800800;
      const Bytes data = inner.bytes(rec.length);
      inner.align(4);
      answer = rec;
      answer.length = 0;
      put_record(w, 0x8008, answer, write_record(rec, data));
    }
    out = w.b;
    return 0;
  }

  uint32_t write_record(const Record& rec, const Bytes& data) {
    if (rec.index >= 0xaff1 && rec.index <= 0xaff3) {
      std::string& s = im_[rec.index - 0xaff1];
      if (data.size() != s.size() + 6) return 0xDF80B100;  // wrong length
      s.assign(data.begin() + 6, data.end());
      log.add(std::string(rec.index == 0xaff1 ? "Tag and location" : rec.index == 0xaff2 ? "Installation date" : "Description") + " written");
      return 0;
    }
    if (rec.index >= 0x8000 && rec.index < 0x9000) return 0;  // port and interface settings: taken, no effect
    if (copy()) return 0;  // a parameter of the copied device: taken, no effect
    log.add("Unknown parameter record " + std::to_string(rec.index) + " for slot " + std::to_string(rec.slot));
    return 0xDF80B000;
  }

  uint32_t on_read(const Bytes& blocks, Bytes& out) {
    Reader r(blocks);
    Block b{0, 0, Reader(nullptr, 0)};
    Record rec;
    if (!next_block(r, b) || b.type != 0x0009 || !get_record(b, rec)) return 0xDE800800;
    Writer d;
    if (!read_record(rec, d)) return 0xDE80B000;
    if (d.size() > rec.length) d.b.resize(rec.length);
    Writer w;
    rec.length = static_cast<uint32_t>(d.size());
    put_record(w, 0x8009, rec);
    out = w.bytes(d.b).b;
    return 0;
  }

  bool read_record(const Record& rec, Writer& d) {
    const auto modules = [&](Writer& w) {
      if (p_.plugged.empty()) {  // no controller yet: the head alone
        w.u16(1).u32(0).u16(1).u16(0).u32(head()).u16(1).u16(1).u32(head_sub());
        return;
      }
      w.u16(1).u32(0).u16(static_cast<unsigned>(p_.plugged.size()));
      for (const auto& m : p_.plugged) {
        w.u16(m.slot).u32(m.ident).u16(static_cast<unsigned>(m.subs.size()));
        for (const auto& s : m.subs) w.u16(s.subslot).u32(s.ident);
      }
    };
    switch (rec.index) {
      case 0xaff0:  // I&M0: who made this
        begin_block(d, 0x0020);
        d.u16(me().vendor).padded(copy() ? p_.expected.order : "FIELDRACK-SIM", 20).padded(serial(), 16).u16(1).u8('V');
        {
          int a = 0, b = 0, c = 0;
          sscanf(FIELDRACK_VERSION, "%d.%d.%d", &a, &b, &c);
          d.u8(static_cast<unsigned>(a)).u8(static_cast<unsigned>(b)).u8(static_cast<unsigned>(c));
        }
        d.u16(0).u16(0).u16(0).u8(1).u8(1).u16(0x000e);
        break;
      case 0xaff1:
      case 0xaff2:
      case 0xaff3:
        begin_block(d, static_cast<uint16_t>(0x0021 + rec.index - 0xaff1));
        d.text(im_[rec.index - 0xaff1]);
        break;
      case 0xe000: case 0xe001: case 0xf000: case 0x8000: case 0xc000:  // expected and real modules
        begin_block(d, rec.index == 0xe000 || rec.index == 0x8000 || rec.index == 0xc000 ? 0x0012 : 0x0013, 1);
        modules(d);
        break;
      case 0xf840:  // which submodules have I&M data: the head
        begin_block(d, 0x0030);
        d.u16(1).u32(0).u16(1).u16(0).u32(head()).u16(1).u16(1).u32(head_sub());
        end_block(d, 0);
        {
          const size_t at = d.size();
          begin_block(d, 0x0032);
          d.u16(1).u32(0).u16(1).u16(0).u32(head()).u16(1).u16(1).u32(head_sub());
          end_block(d, at);
        }
        return true;
      case 0xe002:  // differences from the expected modules
        if (ar_.wrong.empty()) return true;
        begin_block(d, 0x8104);
        put_diff(d, ar_.wrong);
        break;
      case 0x800a: case 0x800b: case 0x800c: case 0xc00a: case 0xc00b: case 0xc00c: case 0xe00a: case 0xe00b: case 0xe00c: case 0xf00a: case 0xf00b: case 0xf00c:
      case 0xf80c:  // diagnosis: none
        return true;
      case 0x8028: {  // the inputs as they are now
        const auto m = std::find_if(p_.plugged.begin(), p_.plugged.end(), [&](const PnModule& x) { return x.slot == rec.slot; });
        if (m == p_.plugged.end() || rec.slot >= kSlots) return false;
        int base = 0, size = 0;
        for (const auto& s : m->subs) {
          if (s.subslot == rec.subslot) {
            size = s.in;
            break;
          }
          base += s.in;
        }
        if (!size || base + size > kSlotBytes) return false;
        begin_block(d, 0x0015);
        d.u8(1).u8(0x80).u8(1).u8(0x80).u16(static_cast<unsigned>(size));
        std::lock_guard<PiMutex> l(m_);
        d.bytes(in_[rec.slot] + base, static_cast<size_t>(size));
        break;
      }
      case 0x8080: interface_data(d); break;
      case 0x802a: port_data(d); break;
      case 0xf841:  // both of them, each in a wrapper
        for (const uint16_t sub : {uint16_t{0x8000}, uint16_t{0x8001}}) {
          Writer inner;
          sub == 0x8000 ? interface_data(inner) : port_data(inner);
          end_block(inner, 0);
          const size_t at = d.size();
          begin_block(d, 0x0400);
          d.u16(0).u32(0).u16(0).u16(sub).bytes(inner.b);
          end_block(d, at);
        }
        return true;
      default: return false;
    }
    end_block(d, 0);
    return true;
  }

  void interface_data(Writer& w) const {
    begin_block(w, 0x0240);
    w.u8(static_cast<unsigned>(p_.station.size())).text(p_.station).align(4).bytes(mac_.data(), 6).align(4).u32(ip_).u32(mask_).u32(gateway_);
  }
  void port_data(Writer& w) const {
    begin_block(w, 0x020f);
    w.u16(0).u16(0).u16(0x8001).u8(8).text("port-001").u8(0).align(4);
    w.u16(0x0010).u16(0).u32(0).u32(0).u8(0).u8(1).align(4).u32(1);  // 100 Mbit/s full duplex, link up, copper
  }
  std::string serial() const {
    char b[16];
    snprintf(b, sizeof b, "%02X%02X%02X%02X%02X%02X", mac_[0], mac_[1], mac_[2], mac_[3], mac_[4], mac_[5]);
    return b;
  }

  Profile p_;
  mutable PiMutex m_;
  net::TemporaryAddress address_;
  uint32_t ip_ = 0, mask_ = 0, gateway_ = 0;
  Ar ar_;
  alignas(8) uint8_t in_[kSlots][kSlotBytes]{}, old_in_[kSlots][kSlotBytes]{}, out_[kSlots][kSlotBytes]{};
  bool out_run_ = false, out_valid_ = false, changed_ = false;
  std::atomic<int> fault_{0};
  uint64_t connects_ = 0, aborts_ = 0;
  int64_t t0_ = 0, wave_at_ = 0, second_ = 0, lldp_ = 0, dcp_at_ = 0;
  Bytes dcp_answer_, image_;
  Reassembly join_;
  Uuid done_activity_{};
  uint32_t done_seq_ = 0;
  Uuid access_{};  // a supervisor that reads and writes records
  std::vector<Bytes> done_answer_;
  int after_answer_ = 0;
  std::string im_[3];
};

}  // namespace

std::unique_ptr<Engine> make_device(const Profile& p) { return std::make_unique<Device>(p); }

}  // namespace fieldrack::profinet
