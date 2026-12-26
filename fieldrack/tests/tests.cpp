// Unit tests for everything without a screen or a network. The PROFINET frames in tests/data were
// captured from real equipment (see THIRD_PARTY_NOTICES.md).
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <thread>

#include "core/files.h"
#include "core/store.h"
#include "modbus/pdu.h"
#include "profinet/engines.h"
#include "profinet/gsdml.h"
#include "profinet/wire.h"
#include "sim/engine.h"

using namespace fieldrack;
using namespace fieldrack::sim;
namespace pn = fieldrack::profinet;

static int g_checks = 0, g_failed = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    ++g_checks;                                                                     \
    if (!(cond)) {                                                                  \
      ++g_failed;                                                                   \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                               \
  } while (0)

static Bytes captured(const std::string& name) {
  std::ifstream f(std::string(FIELDRACK_TEST_DATA) + "/" + name + ".hex");
  Bytes b;
  std::string line;
  while (std::getline(f, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::istringstream s(line);
    unsigned v = 0;
    while (s >> std::hex >> v) b.push_back(static_cast<uint8_t>(v));
  }
  CHECK(!b.empty());
  return b;
}

static pn::Frame frame(const std::string& name) {
  const Bytes b = captured(name);
  pn::Frame f;
  CHECK(pn::parse_frame(b.data(), b.size(), f));
  return f;
}

static pn::Rpc rpc(const std::string& name) {
  const Bytes b = captured(name);
  pn::Rpc r;
  CHECK(b.size() > 42 && pn::parse_rpc(b.data() + 42, b.size() - 42, r));
  return r;
}

static void signals() {
  Signal s;
  s.type = Type::F32;
  uint8_t b[8]{};
  encode(s, 1.5, b);
  CHECK(b[0] == 0x3f && b[1] == 0xc0 && b[2] == 0);
  s.order = Order::CDAB;
  encode(s, 1.5, b);
  CHECK(b[2] == 0x3f && b[3] == 0xc0 && decode(s, b) == 1.5);
  s.order = Order::DCBA;
  encode(s, 1.5, b);
  CHECK(b[3] == 0x3f && b[2] == 0xc0);
  s = Signal{};
  s.type = Type::I16;
  s.scale = 0.1;
  encode(s, -12.3, b);
  CHECK(static_cast<int16_t>(b[0] << 8 | b[1]) == -123 && std::fabs(decode(s, b) + 12.3) < 1e-9);
  encode(s, 1e9, b);
  CHECK(b[0] == 0x7f && b[1] == 0xff);  // clamped, not wrapped
  s = Signal{};
  s.type = Type::Bool;
  s.area = Area::PnInput;
  s.bit = 3;
  b[0] = 0x81;
  encode(s, 1, b);
  CHECK(b[0] == 0x89);
  encode(s, 0, b);
  CHECK(b[0] == 0x81);
  double v = 0;
  CHECK(parse_value("0x1F", v) && v == 31);
  CHECK(parse_value("on", v) && v == 1);
  CHECK(!parse_value("abc", v));
  s.slot = 17;
  CHECK(!check(s).empty());
  s = Signal{};
  s.wave = Wave::Sine;
  s.min = 10, s.max = 20;
  for (double t = 0; t < 20; t += 0.37) CHECK(wave_value(s, t, 1) >= 10 && wave_value(s, t, 1) <= 20);
}

// What the page for typing a value says before the value goes anywhere.
static void typed_values() {
  Signal s;
  double lo = 0, hi = 0;
  s.type = Type::I16;
  s.scale = 0.1;
  CHECK(value_range(s, lo, hi) && std::fabs(lo + 3276.8) < 1e-9 && std::fabs(hi - 3276.7) < 1e-9);
  CHECK(check_value(s, 21.5).empty() && !check_value(s, 3277).empty() && !check_value(s, -3277).empty());
  s.scale = -1;
  CHECK(value_range(s, lo, hi) && lo == -32767 && hi == 32768);
  s = Signal{};
  s.type = Type::U8;
  CHECK(check_value(s, 255).empty() && !check_value(s, 256).empty() && !check_value(s, -1).empty());
  s.type = Type::F32;
  CHECK(!value_range(s, lo, hi) && check_value(s, -1e9).empty());
}

// Nothing moves unless somebody asks for it; a typed value holds, and the list can change while running.
static void running_signals() {
  for (int r = 0; r < kRoles; ++r)
    for (const auto& s : sample(static_cast<Role>(r)).signals) CHECK(s.wave == Wave::Manual);
  Profile p = sample(Role::TcpServer);
  p.iface = "lo";
  p.set_ip = false;
  p.port = 15502;
  p.signals[3].wave = Wave::Counter;
  p.signals[3].min = 0, p.signals[3].max = 50, p.signals[3].period_s = 0.01;
  auto e = make_engine(p);
  const std::string bad = e->start();
  CHECK(bad.empty());
  if (!bad.empty()) return;
  const auto value = [&](size_t i) { return e->values().at(i).v; };
  CHECK(value(5) == 750 && std::fabs(value(4) - 21.5) < 1e-6);
  CHECK(e->set_value(3, 33.3).empty() && e->set_value(5, 900).empty());
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  CHECK(std::fabs(value(3) - 33.3) < 1e-6 && value(5) == 900);
  // A new one first, one gone, the rest goes on with its values.
  Signal n;
  n.name = "New", n.area = Area::Holding, n.address = 40, n.value = 7;
  std::vector<Signal> list{n};
  std::vector<int> from{-1};
  for (size_t i = 1; i < p.signals.size(); ++i) list.push_back(p.signals[i]), from.push_back(static_cast<int>(i));
  list[3].wave = Wave::Manual;
  e->set_signals(list, from);
  CHECK(e->values().size() == list.size() && value(0) == 7 && std::fabs(value(3) - 33.3) < 1e-6 && value(5) == 900);
  e->stop();
}

// A file written by 0.1.0, with a signal that moves by itself.
static void old_files() {
  std::ostringstream old;
  old << std::ifstream(FIELDRACK_TEST_DATA "/config-0.1.0.json").rdbuf();
  Profile p;
  std::string e;
  CHECK(from_json(old.str(), p, e));
  CHECK(p.signals.size() == 8 && p.signals[3].wave == Wave::Sine && p.signals[3].max == 90 && p.signals[5].value == 750);
  CHECK(check(p).empty());
}

static void profiles() {
  for (int r = 0; r < kRoles; ++r) {
    Profile p = sample(static_cast<Role>(r));
    if (p.role == Role::PnController) {
      CHECK(!check(p).empty());  // needs a device description first
      p.expected.modules.push_back({0, 1, "Head", {{1, 1, 0, 0, {}}}});
      p.expected.modules.push_back({1, 0x32, "Mixed", {{1, 1, 2, 4, {{123, {1, 2, 3}}}}}});
      p.expected.advanced = false;
    }
    CHECK(check(p).empty());
    Profile q;
    std::string e;
    CHECK(from_json(to_json(p), q, e) && to_json(q) == to_json(p));
    std::vector<Signal> list;
    CHECK(from_csv(to_csv(p.signals), list, e) && list.size() == p.signals.size());
    q.signals = list;
    CHECK(to_json(q) == to_json(p));
  }
  Profile p;
  std::string e;
  CHECK(!from_json("{", p, e) && !e.empty());
  CHECK(!from_json("[]", p, e));
  std::vector<Signal> list;
  CHECK(from_csv("name;area;address;type\nLevel;holding;5;uint16\n", list, e) && list.size() == 1 && list[0].address == 5);
  CHECK(!from_csv("hello\nworld\n", list, e));
  CHECK(check_station_name("line1.valve-7").empty());
  for (const char* bad : {"", "Valve", "-a", "a-", "a..b", "192.168.0.1", "a b", "a_b"}) CHECK(!check_station_name(bad).empty());
  p = sample(Role::PnDevice);
  p.station.clear();
  CHECK(check(p).empty());  // a new device has no name yet
  p = sample(Role::TcpServer);
  p.ip = "192.168.0.255";
  CHECK(!check(p).empty());
}

static void modbus_frames() {
  using namespace modbus;
  const Bytes ask{0x01, 0x03, 0x00, 0x00, 0x00, 0x0A};
  CHECK(crc16(ask.data(), ask.size()) == 0xCDC5 || crc16(ask.data(), ask.size()) == 0xC5CD);  // the example every manual uses
  Memory m;
  const Profile p = sample(Role::TcpServer);
  for (const auto& s : p.signals) m.list(s), m.write(s, s.value);
  CHECK((answer(m, {3, 0, 0, 0, 1}, true) == Bytes{3, 2, 0x02, 0xee}));   // 750
  CHECK((answer(m, {3, 0x10, 0, 0, 1}, true) == Bytes{0x83, 2}));         // nobody lives there
  CHECK((answer(m, {3, 0x10, 0, 0, 1}, false) == Bytes{3, 2, 0, 0}));     // unless everything is allowed
  CHECK((answer(m, {3, 0, 0, 0, 126}, false) == Bytes{0x83, 3}));         // over 125 registers
  CHECK((answer(m, {3, 0xff, 0xff, 0, 2}, false) == Bytes{0x83, 2}));     // past the last address
  CHECK((answer(m, {0x55}, false) == Bytes{0xd5, 1}));
  CHECK((answer(m, {5, 0, 0, 0x12, 0x34}, false) == Bytes{0x85, 3}));     // a coil is FF00 or 0000
  std::string wrote;
  CHECK((answer(m, {6, 0, 0, 5, 0xaa}, true, &wrote) == Bytes{6, 0, 0, 5, 0xaa}) && !wrote.empty() && m.read(p.signals[5]) == 1450);
  // What the master asks is what the slave understands, for every type.
  const auto blocks = plan(p.signals);
  CHECK(blocks.size() == 4);
  for (const auto& b : blocks) {
    Bytes data;
    CHECK(read_answer(b, answer(m, read_request(b), true), data).empty());
    for (size_t i : b.signals) CHECK(block_value(b, data, p.signals[i]) == m.read(p.signals[i]));
    CHECK(!read_answer(b, exception(3, 2), data).empty());
  }
  Signal s = p.signals[7];
  Bytes w = write_request(s, 3.25);
  CHECK(check_answer(w, answer(m, w, true)).empty() && m.read(s) == 3.25);
  s = Signal{};
  s.type = Type::Bool, s.bit = 9;
  m.list(s);
  const double before = m.read(p.signals[5]);
  w = write_request(s, 1);
  CHECK(check_answer(w, answer(m, w, true)).empty() && m.read(s) == 1);
  CHECK(static_cast<int>(m.read(p.signals[5])) == (static_cast<int>(before) | 1 << 9));  // the other bits stay
  CHECK(write_request(p.signals[3], 1).empty());  // an input register
  const Bytes rtu = rtu_frame(7, {3, 0, 0, 0, 1});
  CHECK(rtu.size() == 8 && rtu_length(rtu.data(), rtu.size(), true) == 8 && rtu_length(rtu.data(), 1, true) == 0);
  CHECK((tcp_frame(0x1234, 7, {3, 0}) == Bytes{0x12, 0x34, 0, 0, 0, 3, 7, 3, 0}));
  std::mt19937 rnd(3);
  for (int i = 0; i < 50000; ++i) {
    Bytes q(rnd() % 40 + 1);
    for (auto& x : q) x = static_cast<uint8_t>(rnd());
    q[0] = static_cast<uint8_t>(rnd() % 50);
    const Bytes a = answer(m, q, rnd() % 2);
    CHECK(!a.empty() && a.size() <= kMaxPdu);
    for (const bool r : {true, false}) rtu_length(q.data(), q.size(), r);
    Bytes data;
    for (const auto& b : blocks) read_answer(b, q, data);
  }
}

static void store_files() {
  char dir[] = "/tmp/fieldrack-test-XXXXXX";
  CHECK(mkdtemp(dir));
  setenv("FIELDRACK_HOME", dir, 1);
  store::Entry a;
  a.profile = sample(Role::TcpServer);
  a.profile.name = "Tank ../ 1";
  CHECK(store::save(a).empty());
  CHECK(a.path == std::string(dir) + "/configs/tank-1.json");
  store::Entry b = a;
  b.path.clear();
  CHECK(store::save(b).empty() && b.path != a.path);
  CHECK(write_file(std::string(dir) + "/configs/broken.json", "nope").empty());
  const auto all = store::list();
  CHECK(all.size() == 3);
  CHECK(std::count_if(all.begin(), all.end(), [](const store::Entry& e) { return e.error.empty(); }) == 2);
  CHECK(store::free_name("Tank ../ 1", all) == "Tank ../ 1 2");
  CHECK(store::remove(a) && store::list().size() == 2);
  std::filesystem::remove_all(dir);
}

static void dcp() {
  pn::Dcp d;
  pn::Frame f = frame("set_name_req");
  CHECK(pn::parse_dcp(f, d) && d.service == 4 && d.type == 0 && !d.blocks.empty() && d.blocks[0].option == 2 && d.blocks[0].sub == 2);
  CHECK(!d.blocks[0].value.empty());
  f = frame("set_ip_req");
  CHECK(pn::parse_dcp(f, d) && d.blocks[0].option == 1 && d.blocks[0].sub == 2 && d.blocks[0].value.size() == 12);
  f = frame("dcp_set_req");
  CHECK(pn::parse_dcp(f, d) && d.xid == 0x0300012d);
  Reader r(d.blocks[0].value);
  CHECK(r.u32() == 0xac10020a);  // 172.16.2.10
  f = frame("factory_reset_req");
  CHECK(pn::parse_dcp(f, d) && std::any_of(d.blocks.begin(), d.blocks.end(), [](const pn::DcpBlock& b) { return b.option == 5 && b.sub == 5; }));
  f = frame("signal_req");
  CHECK(pn::parse_dcp(f, d) && d.blocks[0].option == 5 && d.blocks[0].sub == 3);
  f = frame("ident_ok_pnet");
  CHECK(pn::parse_dcp(f, d) && d.type == 1);
  const pn::Station s = pn::station_from(f, d);
  CHECK(!s.name.empty() && s.vendor != 0 && s.mac == f.src);
  // Our own requests and answers.
  pn::Station me;
  me.mac = {2, 0, 0, 0, 0, 1};
  me.name = "valve";
  me.type = "Test";
  me.vendor = 0xffff, me.device = 7, me.role = 1, me.ip = 0xc0a80005, me.mask = 0xffffff00;
  pn::Frame q;
  q.dst = pn::kDcpMulticast;
  q.src = {2, 0, 0, 0, 0, 2};
  q.id = pn::kDcpIdentify;
  const auto ask = [&](const pn::Dcp& x) {
    const Bytes b = pn::make_frame(q.dst, q.src, q.id, pn::make_dcp(x));
    pn::Frame in;
    pn::Dcp y;
    CHECK(pn::parse_frame(b.data(), b.size(), in) && pn::parse_dcp(in, y) && y.xid == x.xid);
    return pn::answer_dcp(in, y, me);
  };
  CHECK(!ask(pn::identify_all(1)).empty());
  CHECK(ask(pn::identify_name(1, "other")).empty());
  const Bytes a = ask(pn::identify_name(5, "valve"));
  CHECK(pn::parse_frame(a.data(), a.size(), f) && pn::parse_dcp(f, d) && d.xid == 5);
  const pn::Station t = pn::station_from(f, d);
  CHECK(t.name == "valve" && t.ip == me.ip && t.device == 7);
}

static void connection() {
  // What a real S7-1500 sends.
  const pn::Rpc r = rpc("connect_req");
  CHECK(r.little && r.op == pn::kConnect && r.interface == pn::kDeviceInterface);
  Bytes blocks;
  uint32_t max = 0;
  CHECK(pn::parse_request_body(r, blocks, max) && max > 0);
  pn::Connect c;
  CHECK(pn::parse_connect(blocks, c) == 0);
  CHECK(c.iocrs.size() == 2 && c.expected.size() >= 3 && !c.name.empty() && c.initiator != net::Mac{});
  CHECK(c.expected[0].slot == 0);
  // Ours survives a round trip, and so does the captured one after re-encoding.
  pn::Connect again;
  CHECK(pn::parse_connect(pn::make_connect(c), again) == 0);
  CHECK(again.iocrs[0].data_length == c.iocrs[0].data_length && again.iocrs[1].frame_id == c.iocrs[1].frame_id);
  CHECK(again.expected.size() == c.expected.size() && again.name == c.name && again.session == c.session && again.ar == c.ar);
  uint32_t status = 1;
  CHECK(pn::parse_response_body(rpc("connect_res"), status, blocks) && status == 0);
  Reader b(blocks);
  pn::Block k{0, 0, Reader(nullptr, 0)};
  CHECK(pn::next_block(b, k) && k.type == 0x8101);
  pn::Control ctl;
  CHECK(pn::parse_request_body(rpc("prmend_req"), blocks, max) && pn::parse_control(blocks, ctl) && ctl.type == 0x0110 && ctl.ar == c.ar && ctl.command == 1);
  CHECK(pn::parse_request_body(rpc("appready_req"), blocks, max) && pn::parse_control(blocks, ctl) && ctl.type == 0x0112);
  CHECK(pn::parse_request_body(rpc("write_req"), blocks, max));
  Reader w(blocks);
  pn::Record rec;
  CHECK(pn::next_block(w, k) && k.type == 0x0008 && pn::get_record(k, rec) && rec.index == 0xe040);
  // A long call goes out in fragments and comes back whole.
  pn::Rpc big;
  big.body.resize(5000);
  for (size_t i = 0; i < big.body.size(); ++i) big.body[i] = static_cast<uint8_t>(i * 7);
  const auto parts = pn::make_rpc_fragments(big);
  CHECK(parts.size() > 3);
  pn::Reassembly join;
  pn::Rpc whole;
  bool done = false;
  for (const auto& p : parts) {
    CHECK(p.size() <= 1472);
    pn::Rpc one;
    Bytes fack;
    CHECK(pn::parse_rpc(p.data(), p.size(), one));
    done = join.feed(one, whole, fack);
  }
  CHECK(done && whole.body == big.body);
}

static void cyclic_and_alarms() {
  const pn::Frame f = frame("rtc_cpu_8001");
  CHECK(f.id == 0x8001);
  CHECK(f.body.size() >= 44 && f.body[f.body.size() - 2] == 0x35);
  pn::Alarm a;
  CHECK(pn::parse_alarm(frame("alarm_process_notif").body, a) && a.type == 1);
  CHECK(pn::parse_alarm(frame("alarm_err_rta_cpu").body, a) && a.type == 4 && Reader(a.data).u32() == 0xCF81FD0B);
  // Byte for byte what the CPU sends as acknowledgements.
  Bytes want = captured("alarm_ack_rta_high_cpu");
  pn::Frame g = frame("alarm_ack_rta_high_cpu");
  CHECK(pn::parse_alarm(g.body, a) && a.type == 3);
  Bytes mine = pn::make_frame(g.dst, g.src, g.id, pn::make_alarm(a), 0xc000);
  mine.resize(want.size());
  CHECK(mine == want);
  want = captured("alarm_ack_high_cpu");
  g = frame("alarm_ack_high_cpu");
  CHECK(pn::parse_alarm(g.body, a) && a.type == 1);
  mine = pn::make_frame(g.dst, g.src, g.id, pn::make_alarm(a), 0xc000);
  mine.resize(want.size());
  CHECK(mine == want);
}

static void gsdml() {
  pn::Gsdml g;
  std::string e;
  CHECK(pn::parse_gsdml(pn::own_gsdml(), g, e) && g.heads.size() == 1);
  const auto& h = g.heads[0];
  CHECK(h.station.vendor == pn::kVendorId && h.station.device == pn::kDeviceId && h.station.advanced && h.slots.size() == 16);
  CHECK(h.station.modules.size() == 1 && h.station.modules[0].subs.size() == 3 && h.station.modules[0].subs[1].subslot == 0x8000);
  CHECK(h.modules.size() == pn::catalog().size());
  for (size_t i = 0; i < h.modules.size(); ++i) {
    const auto &a = h.modules[i].module, &b = pn::catalog()[i];
    CHECK(a.ident == b.ident && a.name == b.name && a.subs[0].in == b.subs[0].in && a.subs[0].out == b.subs[0].out && h.modules[i].unsupported.empty());
  }
  // Traits of other makers' files.
  const char* other = R"(<ISO15745Profile><ProfileBody><DeviceIdentity VendorID="0x002A" DeviceID="0x0A01"/><ApplicationProcess>
    <DeviceAccessPointList><DeviceAccessPointItem ID="D" PhysicalSlots="0..3 7" FixedInSlots="0" ModuleIdentNumber="0x10" MinDeviceInterval="64">
      <ModuleInfo><Name TextId="n"/></ModuleInfo>
      <VirtualSubmoduleList><VirtualSubmoduleItem SubmoduleIdentNumber="0x1"><IOData/></VirtualSubmoduleItem></VirtualSubmoduleList>
      <UseableModules><ModuleItemRef ModuleItemTarget="A" FixedInSlots="1"/><ModuleItemRef ModuleItemTarget="S" AllowedInSlots="2 3"/></UseableModules>
    </DeviceAccessPointItem></DeviceAccessPointList>
    <ModuleList><ModuleItem ID="A" ModuleIdentNumber="0x20"><VirtualSubmoduleList><VirtualSubmoduleItem SubmoduleIdentNumber="2">
      <IOData><Input><DataItem DataType="Float32+Status8"/><DataItem DataType="OctetString" Length="3"/></Input></IOData>
      <RecordDataList><ParameterRecordDataItem Index="5" Length="6" TransferSequence="2"><Const Data="0x01,0x02,0x00,0x00,0x00,0xFF"/>
        <Ref DataType="Unsigned16" ByteOffset="2" DefaultValue="258"/><Ref DataType="BitArea" ByteOffset="4" BitOffset="2" BitLength="3" DefaultValue="5"/></ParameterRecordDataItem>
        <ParameterRecordDataItem Index="4" Length="1" TransferSequence="1"/></RecordDataList>
      </VirtualSubmoduleItem></VirtualSubmoduleList></ModuleItem>
      <ModuleItem ID="S" ModuleIdentNumber="0x21"><VirtualSubmoduleList><VirtualSubmoduleItem SubmoduleIdentNumber="2" PROFIsafeSupported="true"><IOData/></VirtualSubmoduleItem></VirtualSubmoduleList></ModuleItem>
    </ModuleList></ApplicationProcess></ProfileBody></ISO15745Profile>)";
  CHECK(pn::parse_gsdml(other, g, e));
  const auto& s = g.heads[0].station;
  CHECK(!s.advanced && s.min_interval == 64 && g.heads[0].slots == (std::vector<int>{1, 2, 3, 7}));
  CHECK(s.modules.size() == 2 && s.modules[1].slot == 1 && s.modules[1].subs[0].in == 8);
  CHECK(s.modules[1].subs[0].params.size() == 2 && s.modules[1].subs[0].params[0].index == 4);
  CHECK((s.modules[1].subs[0].params[1].data == Bytes{1, 2, 1, 2, 0x14, 0xff}));
  CHECK(!g.heads[0].modules[1].unsupported.empty());
  CHECK(!pn::parse_gsdml("<a/>", g, e) && !pn::parse_gsdml("", g, e));
}

// Damaged input must never crash a parser (the CI also runs this with the address sanitizer).
static void damaged_input() {
  std::mt19937 rnd(1);
  std::vector<Bytes> seeds;
  for (const char* n : {"connect_req", "write_req", "prmend_req", "connect_res", "set_name_req", "ident_ok_pnet", "alarm_process_notif", "rtc_cpu_8001"}) seeds.push_back(captured(n));
  pn::Connect c = {};
  for (int i = 0; i < 20000; ++i) {
    Bytes b = seeds[rnd() % seeds.size()];
    for (int k = static_cast<int>(rnd() % 6) + 1; k > 0; --k) b[rnd() % b.size()] = static_cast<uint8_t>(rnd());
    if (rnd() % 3 == 0) b.resize(rnd() % b.size());
    pn::Frame f;
    pn::Dcp d;
    pn::Alarm a;
    if (pn::parse_frame(b.data(), b.size(), f)) {
      if (pn::parse_dcp(f, d)) pn::station_from(f, d), pn::answer_dcp(f, d, pn::Station{});
      pn::parse_alarm(f.body, a);
    }
    pn::Rpc r;
    if (b.size() > 42 && pn::parse_rpc(b.data() + 42, b.size() - 42, r)) {
      Bytes blocks;
      uint32_t max = 0;
      pn::Control ctl;
      if (pn::parse_request_body(r, blocks, max)) pn::parse_connect(blocks, c), pn::parse_control(blocks, ctl);
      pn::parse_response_body(r, max, blocks);
    }
  }
  const std::string xml = pn::own_gsdml().substr(0, 9000);
  for (int i = 0; i < 300; ++i) {
    std::string x = xml;
    for (int k = 0; k < 5; ++k) x[rnd() % x.size()] = static_cast<char>(rnd());
    pn::Gsdml g;
    std::string e;
    pn::parse_gsdml(x, g, e);
  }
  const std::string js = to_json(sample(Role::PnDevice));
  for (int i = 0; i < 2000; ++i) {
    std::string x = js;
    for (int k = 0; k < 2; ++k) x[rnd() % x.size()] = static_cast<char>(rnd() % 96 + 32);
    Profile p;
    std::string e;
    if (from_json(x, p, e)) check(p);
  }
  CHECK(true);
}

int main() {
  signals();
  typed_values();
  running_signals();
  old_files();
  profiles();
  modbus_frames();
  store_files();
  dcp();
  connection();
  cyclic_and_alarms();
  gsdml();
  damaged_input();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
