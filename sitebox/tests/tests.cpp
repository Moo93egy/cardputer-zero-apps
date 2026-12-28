// Unit tests: no network, no graphics. The real network is tested by tools/net-lab.sh.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <unistd.h>

#include "box/box.h"
#include "box/messages.h"

using namespace sitebox;
using namespace sitebox::net;
using nlohmann::json;

static int g_failed = 0, g_count = 0;
#define CHECK(c) (++g_count, (c) ? void() : (void)(++g_failed, std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c)))

static uint32_t ip(const char* s) {
  uint32_t v = 0;
  ip_from_text(s, v);
  return v;
}

// ---------- addresses ----------

static void test_addresses() {
  uint32_t a = 0;
  int p = 0;
  CHECK(address_from_text("10.1.2.3/16", a, p) && a == ip("10.1.2.3") && p == 16);
  CHECK(address_from_text("192.168.50.1", a, p) && p == 24);
  CHECK(!address_from_text("192.168.50.1/", a, p) && !address_from_text("192.168.50.1/33", a, p) && !address_from_text("192.168.50", a, p));
  CHECK(good_fixed_address(ip("192.168.50.1"), 24) && !good_fixed_address(ip("192.168.50.0"), 24) && !good_fixed_address(ip("192.168.50.255"), 24) && !good_fixed_address(ip("8.8.8.8"), 24));
  CHECK(mac_from_text("00-80-63-AA-bb-0c") == "00:80:63:aa:bb:0c" && mac_from_text("0080.63aa.bb0c") == "00:80:63:aa:bb:0c");
  CHECK(mac_from_text("01:80:63:aa:bb:0c").empty() && mac_from_text("00:80:63:aa:bb").empty() && mac_from_text("hello").empty());
  CHECK(maker_of("00:80:63:00:00:01") == "Hirschmann" && maker_of("00:1b:1b:00:00:01") == "Siemens" && maker_of("02:00:00:00:00:01").empty());
}

static void test_config() {
  Config c;
  CHECK(check(c).empty());
  CHECK(to_json(from_json(to_json(c))) == to_json(c));
  const auto wrong = [](void (*edit)(Config&)) { Config x; edit(x); return !check(x).empty(); };
  CHECK(wrong([](Config& x) { x.address = "8.8.8.8"; }));
  CHECK(wrong([](Config& x) { x.first = "192.168.50.10"; }));
  CHECK(wrong([](Config& x) { x.first = "192.168.50.20", x.last = "192.168.50.10"; }));
  CHECK(wrong([](Config& x) { x.first = "192.168.51.10", x.last = "192.168.51.20"; }));
  CHECK(wrong([](Config& x) { x.router = "10.0.0.1"; }));
  CHECK(wrong([](Config& x) { x.user = "tech"; }));
  CHECK(wrong([](Config& x) { x.tftp = x.ftp = false; }));
  CHECK(wrong([](Config& x) { x.devices = {{"00:80:63:00:00:01", "", "192.168.50.1"}}; }));
  CHECK(wrong([](Config& x) { x.devices = {{"00:80:63:00:00:01", "", "192.168.50.9"}, {"00:80:63:00:00:02", "", "192.168.50.9"}}; }));
  CHECK(wrong([](Config& x) { x.devices = {{"00:80:63:00:00:01", "", ""}, {"00-80-63-00-00-01", "", ""}}; }));
  CHECK(range_of(c, ip("10.1.2.3"), 16).first == ip("10.1.2.100") && range_of(c, ip("10.1.2.3"), 28).last == ip("10.1.2.14"));
}

// ---------- DHCP ----------

struct Reply {
  uint32_t to = 0, yours = 0, server = 0, next = 0;
  std::map<int, std::string> options;
  int type() const { return options.count(53) ? options.at(53)[0] : 0; }
};

struct Lab {
  Dhcp d;
  Config c;
  std::vector<Reply> replies;
  std::map<uint32_t, std::string> there;  // machines with an address of their own
  int64_t now = 1000000;
  int others = 0;
  Lab() {
    d.send = [this](const std::string& p, uint32_t to) {
      const auto* b = reinterpret_cast<const uint8_t*>(p.data());
      Reply r;
      r.to = to, r.yours = get32(b + 16), r.next = get32(b + 20);
      for (size_t at = 240; at + 1 < p.size() && b[at] != 255 && b[at]; at += 2u + b[at + 1]) r.options[b[at]] = p.substr(at + 2, b[at + 1]);
      if (r.options.count(54)) r.server = get32(reinterpret_cast<const uint8_t*>(r.options[54].data()));
      replies.push_back(r);
      CHECK(p.size() >= 300);
    };
    d.poke = [](uint32_t) {};
    d.neighbours = [this] { return there; };
    d.other_server = [this] { ++others; };
    set();
  }
  void set() {
    CHECK(check(c).empty());
    d.configure(c, ip("192.168.50.1"), 24);
  }
  std::string packet(const char* mac, int type, uint32_t asked = 0, uint32_t server = 0, uint32_t client = 0, const std::string& more = "") {
    std::string p("\1\1\6", 3);
    p.resize(236, '\0');
    uint8_t m[6];
    mac_to_bytes(mac, m);
    p.replace(28, 6, reinterpret_cast<const char*>(m), 6);
    std::string ci;
    put32(ci, client);
    p.replace(12, 4, ci);
    if (type) {
      put32(p, 0x63825363);
      p += "\x35\x01", p += static_cast<char>(type);
      if (asked) p += "\x32\x04", put32(p, asked);
      if (server) p += "\x36\x04", put32(p, server);
      p += more + '\xFF';
    }
    return p;
  }
  Reply ask(const std::string& p) {
    replies.clear();
    d.packet(reinterpret_cast<const uint8_t*>(p.data()), p.size(), now, now / 1000);
    for (int i = 0; i < 25 && replies.empty(); ++i) now += 100, d.tick(now, now / 1000);
    return replies.empty() ? Reply{} : replies.back();
  }
  uint32_t get(const char* mac) {
    const Reply o = ask(packet(mac, 1));
    if (o.type() != 2) return 0;
    const Reply a = ask(packet(mac, 3, o.yours, ip("192.168.50.1")));
    return a.type() == 5 ? a.yours : 0;
  }
};
static const char *const A = "00:80:63:00:00:01", *const B = "00:80:63:00:00:02", *const C = "00:80:63:00:00:03";

static void test_dhcp() {
  const uint32_t zero = ip("192.168.50.1"), first = ip("192.168.50.100");
  {
    Lab l;
    CHECK(l.get(A) == first && l.get(B) == first + 1 && l.get(A) == first && l.d.active(l.now) == 2);
    const Reply r = l.ask(l.packet(A, 3, 0, 0, first));  // renews
    CHECK(r.type() == 5 && r.to == first && r.yours == first && r.server == zero);
    CHECK(get32(reinterpret_cast<const uint8_t*>(r.options.at(1).data())) == ip("255.255.255.0") && get32(reinterpret_cast<const uint8_t*>(r.options.at(51).data())) == 3600);
    CHECK(!r.options.count(3) && !r.options.count(6) && !r.options.count(42) && !r.options.count(66));
    CHECK(l.ask(l.packet(C, 3, ip("10.0.0.5"))).type() == 6);         // moved here from another network
    CHECK(l.ask(l.packet(C, 3, first)).type() == 6);                  // A has it
    CHECK(l.ask(l.packet(C, 3, first + 50)).type() == 5);             // remembers one that is free
    l.ask(l.packet(A, 7, 0, zero, first));                            // gives it back
    CHECK(l.d.active(l.now) == 2);
    l.now += 3700 * 1000;
    CHECK(l.d.active(l.now) == 0 && l.get(B) == first + 1);           // late, and still its old one
  }
  {  // taken by a machine that did not ask
    Lab l;
    l.there[first] = "02:00:00:00:00:99";
    CHECK(l.get(A) == first + 1);
    l.ask(l.packet(A, 4, first + 1, zero));                            // the device found one itself
    CHECK(l.get(A) == first + 2);
    l.there[first + 2] = A;                                            // its own answer is no conflict
    l.now += 120000;
    CHECK(l.get(A) == first + 2);
  }
  {  // chosen addresses
    Lab l;
    CHECK(l.get(B) == first);
    l.c.devices = {{A, "switch", "192.168.50.20"}, {C, "", "192.168.50.101"}};
    l.set();
    CHECK(l.get(A) == ip("192.168.50.20"));
    CHECK(l.get("00:80:63:00:00:04") == first + 2);                    // not .101, that is C's
    l.c.devices = {{B, "", "192.168.50.30"}};
    l.set();
    CHECK(l.ask(l.packet(B, 3, 0, 0, first)).type() == 6 && l.get(B) == ip("192.168.50.30"));
    l.there[ip("192.168.50.40")] = "02:00:00:00:00:99";
    l.c.devices = {{B, "", "192.168.50.40"}};
    l.set();
    CHECK(l.ask(l.packet(B, 1)).type() == 0 && l.d.devices(l.now).dump().find("192.168.50.40 is in use by 02:00") != std::string::npos);
  }
  {  // BOOTP
    Lab l;
    CHECK(l.ask(l.packet(A, 0)).to == 0 && l.d.devices(l.now)[0]["state"] == "asks");
    l.c.devices = {{A, "", "192.168.50.20"}};
    l.set();
    const Reply r = l.ask(l.packet(A, 0));
    CHECK(r.yours == ip("192.168.50.20") && r.type() == 0 && !r.options.count(51));
  }
  {  // full, and an old address is used again
    Lab l;
    l.c.first = l.c.last = "192.168.50.60";
    l.set();
    CHECK(l.get(A) == ip("192.168.50.60") && l.get(B) == 0 && l.d.full());
    l.now += 3700 * 1000;
    CHECK(l.get(B) == ip("192.168.50.60") && !l.d.full());
  }
  {  // others, options, damage
    Lab l;
    l.ask(l.packet(A, 3, first, ip("192.168.50.9")));
    CHECK(l.replies.empty() && l.others == 1);
    l.c.bootfile = "a.cfg", l.d.links = {true, true, true};
    l.set();
    const std::string wants("\x37\x04\x2A\x42\x43\x07", 6);
    Reply r = l.ask(l.packet(A, 1, 0, 0, 0, wants));
    CHECK(r.next == zero && r.options[67] == "a.cfg" && r.options[66] == "192.168.50.1" && r.options.count(42) && r.options.count(7) && !r.options.count(28));
    r = l.ask(l.packet(A, 1, 0, 0, 0, std::string("\x52\x04\x01\x02\x41\x42", 6)));
    CHECK(r.options[82] == std::string("\x01\x02\x41\x42", 4));
    const std::string good = l.packet(A, 1);
    std::string relayed = good;
    relayed[24] = 10;
    CHECK(l.ask(relayed).to == 0);
    unsigned seed = 7;
    for (int i = 0; i < 20000; ++i) {
      std::string p = l.packet(A, 1, first, zero, 0, wants);
      for (int k = 0; k < 6; ++k) p[static_cast<size_t>(rand_r(&seed)) % p.size()] = static_cast<char>(rand_r(&seed));
      p.resize(static_cast<size_t>(rand_r(&seed)) % (p.size() + 1));
      l.d.packet(reinterpret_cast<const uint8_t*>(p.data()), p.size(), l.now += 10, 5);
    }
    Lab n;
    n.d.load(l.d.save());
    CHECK(n.d.save() == l.d.save());
  }
}

// ---------- files, time, messages ----------

static void test_files(const std::string& dir) {
  std::string o;
  CHECK(Files::resolve("/a/b.cfg", "", o) && o == "a/b.cfg");
  CHECK(Files::resolve("..\\b.cfg", "a", o) && o == "b.cfg");
  CHECK(Files::resolve("", "a", o) && o == "a" && Files::resolve("/", "a", o) && o.empty());
  for (const char* bad : {"../x", "/a/../../x", "/.hidden", "a/.ssh/x", "a\nb"}) CHECK(!Files::resolve(bad, "", o));
  Files f(dir + "/files");
  std::string part, e;
  CHECK(f.begin_store("a.cfg", Store::No, part, e) < 0);
  int fd = f.begin_store("a.cfg", Store::NewOnly, part, e);
  CHECK(fd >= 0 && write(fd, "one", 3) == 3);
  std::vector<Files::Item> l;
  CHECK(f.list("", l) && l.empty());  // not to be seen while it comes in
  CHECK(f.finish_store(fd, part, "a.cfg", Store::NewOnly, e) && f.list("", l) && l.size() == 1);
  CHECK(f.begin_store("a.cfg", Store::NewOnly, part, e) < 0 && f.begin_store("no/a.cfg", Store::NewOnly, part, e) < 0);
  fd = f.begin_store("a.cfg", Store::Replace, part, e);
  f.abort_store(fd, part);
  uint64_t size = 0;
  fd = f.open_read("a.cfg", size, e);
  CHECK(fd >= 0 && size == 3);
  close(fd);
  std::filesystem::create_symlink("/etc", dir + "/files/etc");
  CHECK(f.open_read("etc/passwd", size, e) < 0 && f.open_read("", size, e) < 0);
  CHECK(f.make_folder("d", e) && f.rename("a.cfg", "d/b.cfg", Store::Replace, e) && !f.remove("d", e) && f.remove("d/b.cfg", e) && f.remove("d", e));
}

static void test_time() {
  Loop loop;
  Env env;
  int64_t now = 1800000000, checked = now - 100;
  env.unix_time = [&] { return now; };
  env.clock = [&] { return Clock{checked}; };
  TimeServer t(loop, env);
  std::string q(48, '\0');
  q[0] = 0x23;
  q.replace(40, 8, "ABCDEFGH");
  std::string a = t.answer(q, 1, 5, 6);
  CHECK(a.size() == 48 && a[0] == 0x24 && a[1] == 5 && a.substr(24, 8) == "ABCDEFGH" && t.quality().source == "internet");
  checked = 0;
  a = t.answer(q, 1, 5, 6);
  CHECK(a[1] == 10 && t.quality().source == "unknown");
  t.set_by_hand(now - 5);
  CHECK(t.quality().source == "hand");
  now = 1000;
  a = t.answer(q, 1, 5, 6);
  CHECK(static_cast<uint8_t>(a[0]) == 0xE4 && a[1] == 16 && t.quality().source == "wrong");
  CHECK(t.answer(q.substr(0, 47), 1, 5, 6).empty() && t.answer(a, 1, 5, 6).empty());
}

static void test_messages() {
  Message m = parse_syslog("<187>Dec 28 09:15:00 sw-1 port[12]: Link down\n");
  CHECK(m.severity == 3 && m.facility == 23 && m.host == "sw-1" && m.app == "port" && m.text == "Link down");
  m = parse_syslog("<34>1 2026-12-28T09:15:00Z plc.site app 12 ID [x@1 a=\"]\"][y@1] \xEF\xBB\xBFHello there");
  CHECK(m.severity == 2 && m.host == "plc.site" && m.app == "app" && m.text == "Hello there");
  m = parse_syslog("<34>1 - - - - - - only text");
  CHECK(m.host.empty() && m.app.empty() && m.text == "only text");
  m = parse_syslog("just words, no header");
  CHECK(m.severity == 5 && m.text == "just words, no header");
  m = parse_syslog("<13>Dec  8 09:15:00 port: up");
  CHECK(m.host.empty() && m.app == "port" && m.text == "up");
  m = parse_syslog("<999>x: y");
  CHECK(m.severity == 5 && m.text == "y");
  unsigned seed = 3;
  const std::string base = "<34>1 2026-12-28T09:15:00Z plc.site app 12 ID [x@1 a=\"]\"][y@1] Dec 28 09:15:00 a[1]: b";
  for (int i = 0; i < 50000; ++i) {
    std::string p = base.substr(static_cast<size_t>(rand_r(&seed)) % base.size());
    for (int k = 0; k < 3; ++k) p[static_cast<size_t>(rand_r(&seed)) % p.size()] = " <>[]:\"\\-1"[rand_r(&seed) % 10];
    parse_syslog(p.substr(0, static_cast<size_t>(rand_r(&seed)) % (p.size() + 1)));
  }
}

// ---------- the box: when may it hand out addresses ----------

static void test_box(const std::string& dir) {
  Loop loop;
  int64_t now = 1000;
  uint32_t held = 0;
  bool cable = false;
  int64_t changes = 1;
  int searches = 0;
  std::vector<Interface> wifi{{"wlan0", true, ip("192.168.1.5"), 24}};
  Env e;
  e.interfaces = [&] { auto v = wifi; if (held && cable) v.push_back({"eth0", false, held, 24}); return v; };
  e.wired_ports = [&] { return std::vector<WiredPort>{{"eth0", cable, changes}}; };
  e.neighbours = [] { return std::map<uint32_t, std::string>{}; };
  e.hold_address = [&](const std::string&, uint32_t a, int) { return held = a, std::string(); };
  std::function<void(Search)> answer;
  e.search_dhcp = [&](const std::string&, std::function<void(Search)> d) { ++searches, answer = std::move(d); };
  e.set_clock = [](int64_t, const std::function<void(std::string)>& d) { d(""); };
  e.clock = [] { return Clock{}; };
  e.now_ms = [&] { return now; };
  e.unix_time = [&] { return int64_t{1800000000} + now / 1000; };
  e.sockets = false;
  json run;
  const Keeper keep{[](const std::string&, const json&) { return true; }, [&](const std::string&, const json& j) { return run = j, true; }};
  Box b(loop, e, dir, Config{}, keep);
  const auto call = [&](const json& j) { json r; b.request(j, [&](json a) { r = std::move(a); }); return r; };
  const auto pass = [&](int ms) { for (int i = 0; i < ms; i += 100) now += 100, b.tick(); };
  const auto state = [&] { return call({{"do", "status"}})["dhcp"]["state"].get<std::string>(); };
  pass(1000);
  CHECK(state() == "off" && !held && !b.any_on());
  call({{"do", "switch"}, {"service", "dhcp"}, {"on", true}});
  pass(1000);
  CHECK(state() == "waiting" && !held && searches == 0 && run["dhcp"] == true);  // no cable
  cable = true, ++changes;
  pass(1500);
  CHECK(held == ip("192.168.50.1") && searches == 1 && state() == "waiting");
  answer({"", ip("192.168.50.9")});
  pass(1000);
  CHECK(state() == "problem" && call({{"do", "status"}})["dhcp"]["other"] == "192.168.50.9");
  pass(31000);
  CHECK(searches == 2 && state() == "problem");  // looks again, still silent
  answer({"", 0});
  pass(1000);
  CHECK(state() == "on");
  held = 0;  // NetworkManager clears the port for a moment
  pass(1000);
  CHECK(held && state() == "on" && searches == 2);
  ++changes;  // the cable was out and in between two looks
  pass(1500);
  CHECK(state() == "waiting" && searches == 3);
  answer({"no", 0});
  pass(1000);
  CHECK(state() == "problem");
  wifi[0].address = ip("192.168.50.77");  // the Wi-Fi has the same network
  pass(1000);
  CHECK(!held && state() == "problem");
  wifi[0].address = ip("192.168.1.5");
  json c = call({{"do", "config"}})["config"];
  c["fixed"] = false;
  CHECK(call({{"do", "set"}, {"config", c}})["ok"] == true && call({{"do", "set"}, {"config", c}}).value("stale", false));
  pass(1000);
  CHECK(!held && state() != "on");  // never without an address of its own
  call({{"do", "switch"}, {"service", "dhcp"}, {"on", false}});
  CHECK(!b.any_on() && call({{"do", "nonsense"}})["ok"] == false && call({{"do", "switch"}})["ok"] == false);
  CHECK(call({{"do", "delete"}, {"path", "../config.json"}})["ok"] == false);
}

int main() {
  char t[] = "/tmp/sitebox-tests-XXXXXX";
  const std::string dir = mkdtemp(t);
  test_addresses();
  test_config();
  test_dhcp();
  test_files(dir);
  test_time();
  test_messages();
  std::filesystem::remove_all(dir + "/files");
  test_box(dir);
  std::filesystem::remove_all(dir);
  std::printf("%d checks, %d failed\n", g_count, g_failed);
  return g_failed != 0;
}
