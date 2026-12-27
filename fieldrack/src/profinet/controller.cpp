// The IO controller: finds one device by name, gives it an address if it needs one, connects and exchanges data.
#include <arpa/inet.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>

#include "profinet/engines.h"
#include "profinet/runtime.h"

namespace fieldrack::profinet {

using namespace sim;

namespace {

constexpr uint16_t kMyAlarmRef = 2;

class Controller : public Engine, private Runtime {
 public:
  explicit Controller(const Profile& p) : p_(p) {
    for (const auto& s : p_.signals) out_values_.push_back(s.value);
  }
  ~Controller() override { stop(); }

  std::string start() override {
    if (const std::string e = lay_out(); !e.empty()) return e;
    const std::string iface = net::resolve(p_.iface);
    if (std::string e = open(iface); !e.empty()) return close_all(), e;
    if (p_.set_ip) {
      parse_ip(p_.ip, ip_);
      mask_ = ~0u << (32 - p_.prefix);
      if (net::taken(iface, ip_)) return close_all(), p_.ip + " is already used by another device on the cable. Settings: choose another one";
      if (const std::string e = address_.add(iface, ip_, p_.prefix); !e.empty()) return close_all(), e;
    } else {
      net::Interface i;
      net::find(iface, i);
      uint32_t near = 0;
      parse_ip(p_.peer_ip, near);
      for (const auto& a : i.addresses) {  // the one next to the device, else the first
        const uint32_t m = ~0u << (32 - a.prefix);
        if (!ip_ || (near && (a.ip & m) == (near & m))) ip_ = a.ip, mask_ = m;
      }
      if (!ip_) return close_all(), "The port has no IP address. Settings: type the controller's";
    }
    if (const std::string e = open_rpc(ip_); !e.empty()) return close_all(), address_.remove(), e;
    t0_ = now_us();
    log.add("PROFINET controller \"" + p_.station + "\" on " + iface + ", " + ip_text(ip_));
    run_thread();
    return "";
  }

  void stop() override {
    if (!running_) return;
    stop_thread();
    if (state_ >= Connecting && state_ != Pause) {  // a clean goodbye; the device notices the missing data in any case
      begin_call(kRelease, make_control({0x0114, ar_, session_, 4}), 0);
    }
    close_all();
    address_.remove();
    log.add("Stopped");
  }

  Status status() const override {
    std::lock_guard<PiMutex> l(m_);
    Status s;
    s.level = state_ == Run ? (in_run_ && in_ok_ ? Status::Level::Ok : Status::Level::Warning) : problem_.empty() ? Status::Level::Waiting : Status::Level::Error;
    switch (state_) {
      case Find: s.text = problem_.empty() ? "Looking for \"" + p_.peer + "\"" : problem_; break;
      case SetIp: s.text = "Giving the device an IP address"; break;
      case Connecting: s.text = "Connecting to \"" + p_.peer + "\""; break;
      case Params: s.text = "Sending parameters"; break;
      case PrmEnd: case WaitReady: s.text = "Waiting for the device to be ready"; break;
      case Run: s.text = "Exchanging data with \"" + p_.peer + "\"" + (writes_ ? ", outputs ON" : ", outputs off"); break;
      case Pause: s.text = problem_.empty() ? "Trying again soon" : problem_; break;
    }
    s.details = {"Device: " + p_.peer + (device_ip_ ? ", " + ip_text(device_ip_) : ""), "Own name: " + p_.station + ", " + ip_text(ip_)};
    if (peer_.vendor) s.details.push_back("Device MAC: " + net::mac_text(peer_.mac));
    if (state_ == Run) {
      for (const auto& t : cycle_.lines()) s.details.push_back(t);
      s.details.push_back("Received " + std::to_string(watch_.received) + ", lost " + std::to_string(watch_.lost));
      if (!in_run_) s.details.push_back("The device reports STOP");
      if (!in_ok_) s.details.push_back("The device reports a problem");
    }
    s.details.push_back("Connections: " + std::to_string(connects_) + ", lost: " + std::to_string(aborts_) + ", alarms: " + std::to_string(alarms_));
    s.details.push_back(realtime() ? "Real-time priority: on" : "Real-time priority: not allowed");
    for (const auto& w : wrong_) s.details.push_back(w);
    return s;
  }

  std::vector<Value> values() const override {
    std::lock_guard<PiMutex> l(m_);
    std::vector<Value> v;
    for (size_t i = 0; i < p_.signals.size(); ++i) {
      const Signal& s = p_.signals[i];
      Value x;
      const Part* q = part_of(s);
      if (!q) {
        x.error = "No module with this byte in slot " + std::to_string(s.slot);
      } else if (s.area == Area::PnOutput) {
        x.v = current_output(i);
        x.good = state_ == Run && writes_ && q->accepted;
        if (!x.good) x.error = state_ != Run ? "Not connected" : !writes_ ? "Outputs are off" : "The device doesn't take this output";
      } else {
        x.v = decode(s, &q->data_in[static_cast<size_t>(s.address - q->in_base)]);
        x.good = state_ == Run && q->good;
        if (!x.good) x.error = state_ == Run ? "The device marks this input as bad" : "Not connected";
      }
      v.push_back(x);
    }
    return v;
  }

  bool can_set(size_t i) const override { return i < p_.signals.size() && p_.signals[i].area == Area::PnOutput; }
  std::string set_value(size_t i, double v) override {
    if (!can_set(i)) return "The device sets the inputs";
    std::lock_guard<PiMutex> l(m_);
    p_.signals[i].wave = Wave::Manual;
    out_values_[i] = v;  // goes out once the outputs are on
    return "";
  }
  void set_signals(const std::vector<Signal>& signals, const std::vector<int>& from) override {
    set_writes(false);
    std::vector<Signal> next = signals;  // allocated before the lock: the cyclic thread waits for it
    std::vector<double> v(signals.size());
    std::lock_guard<PiMutex> l(m_);
    for (size_t i = 0; i < v.size(); ++i) v[i] = from[i] < 0 ? signals[i].value : out_values_[static_cast<size_t>(from[i])];
    p_.signals.swap(next);
    out_values_.swap(v);
  }
  bool writes_on() const override { return writes_; }
  // Only while connected, and off again after a break: outputs never come back by themselves.
  void set_writes(bool on) override {
    {
      std::lock_guard<PiMutex> l(m_);
      if (on && state_ != Run) return;
    }
    if (writes_.exchange(on) != on) log.add(on ? "Outputs ON" : "Outputs off");
  }

 private:
  enum State { Find, SetIp, Connecting, Params, PrmEnd, WaitReady, Run, Pause };
  struct Part {
    uint16_t slot = 0, subslot = 0, in = 0, out = 0;
    int in_base = 0, out_base = 0;       // where its bytes start in the slot's signal addresses
    int in_at = -1, in_iocs = -1;        // input frame: data + IOPS; the device's status of our outputs
    int out_at = -1, out_iocs = -1;      // output frame
    Bytes data_in;
    bool good = false, accepted = false;
  };

  // The modules' data, one after the other, in the two cyclic frames.
  std::string lay_out() {
    parts_.clear();
    connect_ = Connect{};
    Iocr in, out;
    in.type = 1, in.reference = 1, in.frame_id = 0x8000;
    out.type = 2, out.reference = 2, out.frame_id = 0xffff;  // 0xffff: the device chooses
    int at_in = 0, at_out = 0;
    for (const auto& m : p_.expected.modules) {
      int base_in = 0, base_out = 0;
      for (const auto& s : m.subs) {
        Part q;
        q.slot = m.slot, q.subslot = s.subslot, q.in = s.in, q.out = s.out;
        q.in_base = base_in, q.out_base = base_out;
        base_in += s.in, base_out += s.out;
        q.data_in.resize(s.in);
        const auto put = [&](std::vector<IoObject>& list, int& at, int size) {
          list.push_back({m.slot, s.subslot, static_cast<uint16_t>(at)});
          const int here = at;
          at += size;
          return here;
        };
        if (s.in || !s.out) {  // a submodule without data still reports its state
          q.in_at = put(in.data, at_in, s.in + 1);
          q.out_iocs = put(out.iocs, at_out, 1);
        }
        if (s.out) {
          q.out_at = put(out.data, at_out, s.out + 1);
          q.in_iocs = put(in.iocs, at_in, 1);
        }
        connect_.expected.push_back({m.slot, s.subslot, m.ident, s.ident, s.in, s.out});
        parts_.push_back(std::move(q));
        if (at_in > 1440 || at_out > 1440) return "The modules have more data than fits into one frame";
      }
    }
    in.data_length = static_cast<uint16_t>(std::max(at_in, 40));
    out.data_length = static_cast<uint16_t>(std::max(at_out, 40));
    in.reduction = out.reduction = static_cast<uint16_t>(p_.cycle_ms);
    if (static_cast<unsigned>(p_.cycle_ms) * 32 < p_.expected.min_interval)
      return "This device needs an update time of at least " + std::to_string((p_.expected.min_interval + 31) / 32) + " ms";
    // A slow partner is better served with some room: at least 30 ms without data before giving up.
    in.watchdog = in.hold = out.watchdog = out.hold = static_cast<uint16_t>(std::max(3, 30 / p_.cycle_ms));
    connect_.iocrs = {in, out};
    connect_.properties = p_.expected.advanced ? 0x40000011 : 0x00000011;
    connect_.name = p_.station;
    connect_.alarm_ref = kMyAlarmRef;
    connect_.max_alarm = 200;
    return "";
  }

  const Part* part_of(const Signal& s) const {
    for (const auto& q : parts_) {
      if (q.slot != s.slot) continue;
      const int base = s.area == Area::PnInput ? q.in_base : q.out_base, size = s.area == Area::PnInput ? q.in : q.out;
      if (s.address >= base && s.address + wire_bytes(s) <= base + size) return &q;
    }
    return nullptr;
  }
  double current_output(size_t i) const {
    const Signal& s = p_.signals[i];
    return s.wave == Wave::Manual ? out_values_[i] : wave_value(s, static_cast<double>(now_us() - t0_) / 1e6, static_cast<unsigned>(i) + 1);
  }

  void enter(State s) {
    std::lock_guard<PiMutex> l(m_);
    state_ = s;
    since_ = now_us();
    tries_ = 0;
    next_ = 0;
    if (s == Run) problem_.clear();
  }
  void fail(const std::string& why, bool tell = true) {
    if (tell && (state_ >= WaitReady && state_ != Pause)) {
      Alarm a{alarm_ref_, kMyAlarmRef, 4, send_seq_, recv_seq_, Writer().u32(0xCF81FD05).b};
      send_raw(make_frame(peer_.mac, mac_, 0xfe01, make_alarm(a), 0xa000));
    }
    if (why != problem_) log.add(why);
    if (writes_.exchange(false)) log.add("Outputs off");
    {
      std::lock_guard<PiMutex> l(m_);
      problem_ = why;
      if (state_ == Run) ++aborts_;
      cyclic_ = false;
      waiting_ = false;
      for (auto& q : parts_) q.good = q.accepted = false;
    }
    enter(Pause);
  }

  // ---------- acyclic calls: one at a time ----------

  void begin_call(uint16_t op, const Bytes& blocks, int tries = 3) {
    call_ = Rpc{};
    call_.flags = kIdempotent;
    call_.object = object_uuid(1, p_.expected.device, p_.expected.vendor);
    call_.interface = kDeviceInterface;
    call_.activity = activity_;
    call_.seq = seq_++;
    call_.op = op;
    call_.body = request_body(blocks, false, 4096);
    call_tries_ = tries;
    waiting_ = true;
    send_call();
  }
  void send_call() {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(device_ip_);
    to.sin_port = htons(kRpcPort);
    for (const auto& d : make_rpc_fragments(call_)) send_rpc(d, to, true);
    call_at_ = now_us() + 2000000;
  }

  void on_rpc(const Bytes& pdu, const sockaddr_in& from, bool own_call) override {
    Rpc part;
    if (!parse_rpc(pdu.data(), pdu.size(), part) || ntohl(from.sin_addr.s_addr) != device_ip_) return;
    if (!own_call) return on_device_call(part, from);
    if (!waiting_ || part.activity != call_.activity || part.seq != call_.seq) return;
    if (part.ptype == kWorking) {
      call_at_ = now_us() + 2000000;
      return;
    }
    if (part.ptype == kFault || part.ptype == kRpcReject) return fail("The device refused the call (RPC)");
    if (part.ptype != kResponse) return;
    Rpc whole;
    Bytes fack;
    const bool done = join_.feed(part, whole, fack);
    if (!fack.empty()) send_rpc(fack, from, true);
    if (!done) return;
    waiting_ = false;
    uint32_t status = 0;
    Bytes blocks;
    if (!parse_response_body(whole, status, blocks)) return fail("The device sent an answer that can't be read");
    if (state_ == Connecting) return on_connected(status, blocks);
    if (state_ == Params) {
      if (status) log.add("Parameter " + std::to_string(params_[param_].index) + " refused: " + status_text(status));
      ++param_;
      return next_param();
    }
    if (state_ == PrmEnd) {
      if (status) return fail("The device refused the parameters: " + status_text(status));
      enter(WaitReady);
    }
  }

  void on_device_call(const Rpc& c, const sockaddr_in& from) {
    if (c.ptype != kRequest || c.op != kControl || c.interface != kControllerInterface) return;
    Bytes blocks;
    uint32_t max = 0;
    Control ctl;
    if (!parse_request_body(c, blocks, max) || !parse_control(blocks, ctl)) return;
    const bool mine = ctl.ar == ar_ && (state_ == PrmEnd || state_ == WaitReady || state_ == Run);
    Rpc a = c;
    a.ptype = kResponse;
    a.flags = kLastFrag | kNoFack;
    a.flags2 = 0;
    a.little = false;
    const Bytes ok = make_control({static_cast<uint16_t>(ctl.type | 0x8000), ctl.ar, ctl.session, 8});
    a.body = mine ? response_body(0, ok, max, false) : response_body(0xDD814005, {}, max, false);
    send_rpc(make_rpc(a), from, false);
    if (mine && state_ != Run && ctl.type == 0x0112) {
      waiting_ = false;
      watch_.last = now_us();
      {
        std::lock_guard<PiMutex> l(m_);
        ++connects_;
      }
      enter(Run);
      log.add("Connected, update time " + std::to_string(p_.cycle_ms) + " ms");
    }
  }

  void connect() {
    activity_ = random_uuid();
    seq_ = 0;
    ar_ = random_uuid();
    ++session_;
    connect_.ar = ar_;
    connect_.session = session_;
    connect_.initiator = mac_;
    connect_.initiator_object = object_uuid(1, kDeviceId, kVendorId);
    send_seq_ = 0xfffe;
    recv_seq_ = 0xffff;
    had_alarm_ = false;
    ack_ = Bytes{};
    enter(Connecting);
    begin_call(kConnect, make_connect(connect_));
  }

  void on_connected(uint32_t status, const Bytes& blocks) {
    if (status) return fail("The device refused: " + status_text(status));
    Reader r(blocks);
    Block b{0, 0, Reader(nullptr, 0)};
    std::vector<std::string> wrong;
    bool ar_ok = false;
    while (next_block(r, b)) {
      if (b.type == 0x8101) {
        ar_ok = true;
      } else if (b.type == 0x8102) {
        const uint16_t type = b.body.u16();
        b.body.u16();
        const uint16_t id = b.body.u16();
        for (auto& i : connect_.iocrs) if (i.type == type) cr_id_[type == 1 ? 0 : 1] = id;
      } else if (b.type == 0x8103) {
        b.body.u16();
        alarm_ref_ = b.body.u16();
      } else if (b.type == 0x8104) {
        module_diff(b.body, wrong);
      }
    }
    if (!ar_ok) return fail("The device's answer to the connection is incomplete");
    for (const auto& w : wrong) log.add(w);
    {
      std::lock_guard<PiMutex> l(m_);
      wrong_ = wrong;
      const int64_t now = now_us();
      cycle_.begin(connect_.iocrs[1], now);
      watch_.begin(connect_.iocrs[0], now);
      in_run_ = in_ok_ = true;
      cyclic_ = true;
    }
    params_.clear();
    for (const auto& m : p_.expected.modules)
      for (const auto& s : m.subs)
        for (const auto& q : s.params) params_.push_back({m.slot, s.subslot, q.index, q.data});
    param_ = 0;
    enter(Params);
    next_param();
  }

  static void module_diff(Reader& r, std::vector<std::string>& wrong) {
    for (int apis = r.u16(); apis > 0 && r.ok(); --apis) {
      r.u32();
      for (int n = r.u16(); n > 0 && r.ok(); --n) {
        const int slot = r.u16();
        r.u32();
        const int state = r.u16();
        static const char* states[] = {"is empty", "has a wrong module", "has another module that fits"};
        if (state < 3) wrong.push_back("Slot " + std::to_string(slot) + " " + states[state]);
        for (int k = r.u16(); k > 0 && r.ok(); --k) {
          const int sub = r.u16();
          r.u32();
          const uint16_t st = r.u16();
          // Bit 15: a list of flags, with the wrong/missing submodule in bits 11 to 14.
          const unsigned ident = st & 0x8000 ? st >> 11 & 15 : st == 0 ? 3u : st == 1 ? 2u : 0u;
          if (state >= 2 && ident >= 2) wrong.push_back("Slot " + std::to_string(slot) + "." + std::to_string(sub) + (ident == 3 ? " is empty" : " has a wrong submodule"));
        }
      }
    }
  }

  void next_param() {
    if (param_ < params_.size()) {
      const auto& q = params_[param_];
      Record rec;
      rec.sequence = static_cast<uint16_t>(param_);
      rec.ar = ar_;
      rec.slot = q.slot;
      rec.subslot = q.subslot;
      rec.index = q.index;
      rec.length = static_cast<uint32_t>(q.data.size());
      Writer w;
      put_record(w, 0x0008, rec);
      begin_call(kWrite, w.bytes(q.data).b);
      return;
    }
    enter(PrmEnd);
    begin_call(kControl, make_control({0x0110, ar_, session_, 1}));
  }

  // ---------- frames ----------

  void on_frame(const Frame& f) override {
    if (f.id >= 0xfefc && f.id <= 0xfeff) return on_dcp(f);
    if (!cyclic_ || f.src != peer_.mac) return;
    if (f.id == cr_id_[0]) return on_input(f);
    if (f.id == 0xfc01 || f.id == 0xfe01) on_alarm(f);
  }

  void on_dcp(const Frame& f) {
    Dcp d;
    if (!parse_dcp(f, d)) return;
    if (d.type == 0) {
      Station me;
      me.mac = mac_;
      me.name = p_.station;
      me.type = kProduct;
      me.vendor = kVendorId;
      me.device = kDeviceId;
      me.role = 2;
      me.ip = ip_;
      me.mask = mask_;
      const Bytes a = answer_dcp(f, d, me);
      if (!a.empty()) send_raw(a);
      return;
    }
    if (d.xid != xid_) return;
    if (state_ == Find && f.id == kDcpIdentifyAnswer) {
      const Station s = station_from(f, d);
      if (s.name != p_.peer) return;
      if (s.vendor != p_.expected.vendor || s.device != p_.expected.device) {
        char b[120];
        snprintf(b, sizeof b, "\"%s\" is another kind of device (%04X/%04X). Find it again under Device", s.name.c_str(), s.vendor, s.device);
        return fail(b);
      }
      peer_ = s;
      if (s.ip == ip_) return fail("The device has the controller's address " + ip_text(ip_) + ". Settings: choose another one");
      // An address that works stays. A device without one gets one, like from any PLC.
      const bool fits = s.ip && (s.ip & mask_) == (ip_ & mask_) && (s.ip & s.mask) == (ip_ & s.mask);
      const uint32_t ip = fits ? s.ip : address_for_device();
      if (!ip) return fail("No free IP address for the device was found");
      {
        std::lock_guard<PiMutex> l(m_);
        device_ip_ = ip;
      }
      if (fits) return connect();
      log.add("Giving the device the IP address " + ip_text(ip) + (s.ip ? " (it has " + ip_text(s.ip) + ")" : ""));
      enter(SetIp);
    } else if (state_ == SetIp && f.src == peer_.mac) {
      const std::string e = set_result(d);
      if (!e.empty()) return fail(no_address("The device didn't take " + ip_text(device_ip_) + " (" + e + ")"));
      next_ = now_us() + 100000;  // a moment to apply it
      tries_ = 100;
    }
  }

  // The one it had last time, or a free one. Nothing cyclic runs yet, so asking around may take a moment.
  uint32_t address_for_device() const {
    uint32_t ip = 0;
    if (parse_ip(p_.peer_ip, ip) && ip != ip_ && (ip & mask_) == (ip_ & mask_) && (ip & ~mask_) != 0 && (ip & ~mask_) != ~mask_ && !net::taken(iface_, ip)) return ip;
    return net::free_address(iface_, ip_, mask_, {ip_});
  }
  std::string no_address(const std::string& what) const {
    return what + (peer_.ip ? ". It has " + ip_text(peer_.ip) + ": give the controller an address next to that one" : "");
  }

  void on_input(const Frame& f) {
    const size_t len = connect_.iocrs[0].data_length;
    if (f.body.size() < len + 4) return;
    const uint8_t* tail = f.body.data() + f.body.size() - 4;
    if (!(tail[2] & 4) || tail[3] != 0) return;
    if (!watch_.frame(static_cast<uint16_t>(tail[0] << 8 | tail[1]), now_us())) return;
    std::lock_guard<PiMutex> l(m_);
    const bool run = tail[2] & 0x10, ok = tail[2] & 0x20;
    if (state_ == Run) {
      if (run != in_run_) log.add(run ? "The device is in RUN" : "The device is in STOP");
      if (ok != in_ok_) log.add(ok ? "The device's problem is gone" : "The device reports a problem");
    }
    in_run_ = run, in_ok_ = ok;
    for (auto& q : parts_) {
      if (q.in_at >= 0) {
        q.good = f.body[static_cast<size_t>(q.in_at + q.in)] & 0x80;
        if (q.good && q.in) memcpy(q.data_in.data(), f.body.data() + q.in_at, q.in);
      }
      if (q.in_iocs >= 0) q.accepted = f.body[static_cast<size_t>(q.in_iocs)] & 0x80;
    }
  }

  void send_output(int64_t now) {
    const size_t len = connect_.iocrs[1].data_length;
    const bool on = writes_ && state_ == Run;
    if (m_.try_lock()) {
      image_.assign(len + 4, 0);
      for (const auto& q : parts_) {
        if (q.out_at >= 0) image_[static_cast<size_t>(q.out_at + q.out)] = on ? 0x80 : 0;
        if (q.out_iocs >= 0) image_[static_cast<size_t>(q.out_iocs)] = 0x80;
      }
      if (on)
        for (size_t i = 0; i < p_.signals.size(); ++i) {
          const Signal& s = p_.signals[i];
          if (s.area != Area::PnOutput) continue;
          if (const Part* q = part_of(s)) encode(s, current_output(i), &image_[static_cast<size_t>(q->out_at + s.address - q->out_base)]);
        }
      m_.unlock();
    }
    if (image_.size() != len + 4) image_.assign(len + 4, 0);
    image_[len] = static_cast<uint8_t>(cycle_.counter >> 8);
    image_[len + 1] = static_cast<uint8_t>(cycle_.counter);
    image_[len + 2] = on ? 0x35 : 0x25;  // STOP while the outputs are off
    image_[len + 3] = 0;
    send_raw(make_frame(peer_.mac, mac_, cr_id_[1], image_, 0xc000));
    cycle_.tick(now);
  }

  void on_alarm(const Frame& f) {
    Alarm a;
    if (!parse_alarm(f.body, a) || a.dst_ref != kMyAlarmRef) return;
    const uint16_t tag = f.id == 0xfc01 ? 0xc000 : 0xa000;
    if (a.type == 4) {
      const uint32_t s = a.data.size() >= 4 ? Reader(a.data).u32() : 0;
      return fail("The device ended the connection. " + (s ? status_text(s) : ""), false);
    }
    if (a.type == 3) {
      if (a.ack_seq == send_seq_) ack_.clear();
      return;
    }
    if (a.type != 1) return;
    const bool again = a.send_seq == recv_seq_ && had_alarm_;
    send_raw(make_frame(peer_.mac, mac_, f.id, make_alarm({a.src_ref, kMyAlarmRef, 3, send_seq_, a.send_seq, {}}), tag));
    if (again) return;
    had_alarm_ = true;
    recv_seq_ = a.send_seq;
    Reader r(a.data);
    Block b{0, 0, Reader(nullptr, 0)};
    if (!next_block(r, b) || (b.type != 1 && b.type != 2)) return;
    const uint16_t type = b.body.u16();
    const uint32_t api = b.body.u32();
    const uint16_t slot = b.body.u16(), sub = b.body.u16();
    b.body.u32();
    b.body.u32();
    const uint16_t specifier = b.body.u16();
    if (!b.body.ok()) return;
    {
      std::lock_guard<PiMutex> l(m_);
      ++alarms_;
    }
    log.add(std::string(alarm_name(type)) + " from slot " + std::to_string(slot) + "." + std::to_string(sub));
    Writer w;
    begin_block(w, static_cast<uint16_t>(b.type | 0x8000));
    w.u16(type).u32(api).u16(slot).u16(sub).u16(specifier).u32(0);
    end_block(w, 0);
    send_seq_ = send_seq_ == 0xffff ? 0 : static_cast<uint16_t>(send_seq_ + 1);
    ack_ = make_frame(peer_.mac, mac_, f.id, make_alarm({a.src_ref, kMyAlarmRef, 1, send_seq_, recv_seq_, w.b}), tag);
    ack_tries_ = 0;
    ack_at_ = 0;
  }

  int64_t on_time(int64_t now) override {
    int64_t next = now + 100000;
    if (cyclic_) {
      if (now >= cycle_.due()) send_output(now);
      next = std::min(next, cycle_.due());
      if (state_ == Run && watch_.expired(now)) return fail("No data from the device any more"), now;
      if (!ack_.empty() && now >= ack_at_) {
        if (++ack_tries_ > 4) ack_.clear();
        else send_raw(ack_), ack_at_ = now + 100000;
      }
    } else if (now >= second_) {
      second_ = now + 1000000;
      address_.keep();
    }
    if (waiting_ && now >= call_at_) {
      if (--call_tries_ <= 0) return fail("The device doesn't answer"), now;
      send_call();
    }
    switch (state_) {
      case Find:
        if (now < next_) break;
        if (++tries_ == 4) {
          if (problem_.empty()) log.add("No answer from \"" + p_.peer + "\"");
          std::lock_guard<PiMutex> l(m_);
          problem_ = "No station named \"" + p_.peer + "\" answers";
        }
        xid_ = static_cast<uint32_t>(now) | 1;
        send_raw(make_frame(kDcpMulticast, mac_, kDcpIdentify, make_dcp(identify_name(xid_, p_.peer))));
        next_ = now + 1000000;
        break;
      case SetIp:
        if (now < next_) break;
        if (tries_ >= 100) return connect(), now;
        if (++tries_ > 3) return fail(no_address("The device didn't answer when it got " + ip_text(device_ip_))), now;
        xid_ = static_cast<uint32_t>(now) | 1;
        // Not permanent: the device forgets it when it is switched off.
        send_raw(make_frame(peer_.mac, mac_, kDcpGetSet, make_dcp(set_ip(xid_, device_ip_, mask_, 0, false))));
        next_ = now + 1000000;
        break;
      case WaitReady:
        if (now - since_ > 60000000) return fail("The device never got ready"), now;
        break;
      case Pause:
        if (now - since_ > 2000000) enter(Find);
        break;
      default: break;
    }
    return next;
  }

  Profile p_;
  mutable PiMutex m_;
  net::TemporaryAddress address_;
  uint32_t ip_ = 0, mask_ = 0, device_ip_ = 0;
  State state_ = Find;
  int64_t since_ = 0, next_ = 0, second_ = 0, t0_ = 0;
  int tries_ = 0;
  std::string problem_;
  std::vector<std::string> wrong_;
  Station peer_;
  uint32_t xid_ = 0;
  Connect connect_;
  std::vector<Part> parts_;
  uint16_t cr_id_[2] = {0x8000, 0x8001};
  bool cyclic_ = false, in_run_ = true, in_ok_ = true;
  Cycle cycle_;
  Watch watch_;
  Bytes image_;
  std::vector<double> out_values_;
  std::atomic<bool> writes_{false};
  Uuid ar_{}, activity_{};
  uint16_t session_ = 0;
  uint32_t seq_ = 0;
  Rpc call_;
  bool waiting_ = false;
  int call_tries_ = 0;
  int64_t call_at_ = 0;
  Reassembly join_;
  struct Param { uint16_t slot, subslot, index; Bytes data; };
  std::vector<Param> params_;
  size_t param_ = 0;
  uint16_t alarm_ref_ = 0, send_seq_ = 0xfffe, recv_seq_ = 0xffff;
  bool had_alarm_ = false;
  Bytes ack_;
  int ack_tries_ = 0;
  int64_t ack_at_ = 0;
  uint64_t connects_ = 0, aborts_ = 0, alarms_ = 0;
};

}  // namespace

std::unique_ptr<Engine> make_controller(const Profile& p) { return std::make_unique<Controller>(p); }

}  // namespace fieldrack::profinet
