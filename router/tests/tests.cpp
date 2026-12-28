// Unit tests: no network, no graphics. The real thing is tested by tools/net-lab.sh.
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "router/router.h"
#include "web/auth.h"
#include "web/http.h"

using namespace zerorouter;
using namespace zerorouter::net;
using nlohmann::json;

static int g_failed = 0, g_count = 0;
#define CHECK(c) (++g_count, (c) ? void() : (void)(++g_failed, std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c)))

static const std::string A = "02:00:00:00:0a:01", B = "02:00:00:00:0b:01", E0 = "02:00:00:00:0e:01";
static uint32_t ip(const char* s) {
  uint32_t v = 0;
  ip_from_text(s, v);
  return v;
}
static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

static Config sample() {
  Config c;
  c.out.port = E0;
  Network a, b;
  a.id = 1, a.name = "Office", a.address = "192.168.10.1/24", a.ports = {A};
  b.id = 2, b.name = "Line", b.address = "192.168.20.1/24", b.ports = {B + "/20"}, b.no_gateway = true, b.internet = false;
  c.networks = {a, b};
  c.vlans = {B + "/20"};
  return c;
}
template <typename F>
static std::string wrong(F edit) {
  Config c = sample();
  edit(c);
  return check(c);
}

static void test_config() {
  Config c = sample();
  CHECK(check(c).empty());
  CHECK(to_json(from_json(to_json(c))) == to_json(c));
  CHECK(good_key(A) && good_key(A + "/4094") && good_key("wlan0") && !good_key(A + "/0") && !good_key(A + "/5000") && !good_key("wlan0/3") && !good_key("eth0; reboot") && !good_key(""));
  // The two sides must not use the same addresses, and a port has one job.
  CHECK(!wrong([](Config& x) { x.out.fixed = true, x.out.address = "192.168.10.9/24"; }).empty());
  CHECK(!wrong([](Config& x) { x.networks[1].address = "192.168.10.129/25"; }).empty());
  CHECK(!wrong([](Config& x) { x.networks[1].ports = {A}; }).empty());
  CHECK(!wrong([](Config& x) { x.networks[0].address = "8.8.8.8/24"; }).empty());
  CHECK(!wrong([](Config& x) { x.networks[0].first = "192.168.20.5", x.networks[0].last = "192.168.20.9"; }).empty());
  CHECK(!wrong([](Config& x) { x.networks[0].name = "a\nb"; }).empty());
  // A hotspot needs a name and a good password.
  CHECK(!wrong([](Config& x) { x.networks[0].ports.push_back("wlan0"); }).empty());
  CHECK(!wrong([](Config& x) { x.networks[0].ports.push_back("wlan0"), x.hotspots = {{"wlan0", "Zero", "short", false}}; }).empty());
  CHECK(wrong([](Config& x) { x.networks[0].ports.push_back("wlan0"), x.hotspots = {{"wlan0", "Zero", "long enough", false}}; }).empty());
  // Machines, forwards, mappings.
  CHECK(!wrong([](Config& x) { x.machines = {{"00-1B-1B-00-00-01", "PLC", "192.168.10.1", false}}; }).empty());
  CHECK(!wrong([](Config& x) { x.machines = {{"00-1B-1B-00-00-01", "PLC", "10.0.0.7", false}}; }).empty());
  CHECK(!wrong([](Config& x) { x.forwards = {{"", false, 22, "192.168.10.5", 0}}; }).empty());
  CHECK(!wrong([](Config& x) { x.forwards = {{"", false, 80, "192.168.10.5", 0}, {"", false, 80, "192.168.10.6", 0}}; }).empty());
  CHECK(wrong([](Config& x) { x.forwards = {{"", false, 80, "192.168.10.5", 0}, {"", true, 80, "192.168.10.6", 0}}; }).empty());
  CHECK(wrong([](Config& x) { x.maps = {{"10.0.50.0/24", "192.168.20.0/24"}}; }).empty());
  CHECK(!wrong([](Config& x) { x.maps = {{"10.0.50.0/24", "192.168.20.0/25"}}; }).empty());
  CHECK(!wrong([](Config& x) { x.maps = {{"10.0.50.0/24", "192.168.0.0/16"}}; }).empty());
  CHECK(!wrong([](Config& x) { x.maps = {{"10.0.0.5", "192.168.20.5"}, {"10.0.0.6", "192.168.20.5"}}; }).empty());
  CHECK(!wrong([](Config& x) { x.routes = {{"10.20.0.0/16", "eth0"}}; }).empty());
  CHECK(!wrong([](Config& x) { x.names = {{"nas.home\naddress=/bank/1.2.3.4", "192.168.10.5"}}; }).empty());
  // Nothing of the keys may end a line in FRRouting's settings.
  CHECK(!wrong([](Config& x) { x.dyn.protocol = "ospf", x.dyn.key = "a b"; }).empty());
  CHECK(!wrong([](Config& x) { x.dyn.protocol = "bgp", x.dyn.peer = "10.0.0.1\nexit"; }).empty());
  CHECK(!wrong([](Config& x) { x.web.on = true; }).empty());
  Config o = sample();
  o.dyn.area = "5";
  CHECK(check(o).empty() && o.dyn.area == "0.0.0.5");
  const Range r = range_of(o.networks[0]);
  CHECK(r.first == ip("192.168.10.100") && r.last == ip("192.168.10.199"));
}

static void test_plan() {
  Config c = sample();
  c.forwards = {{"", false, 8080, "192.168.10.5", 80}};
  c.maps = {{"10.0.0.60", "192.168.10.5"}, {"10.0.0.64/30", "192.168.20.8/30"}, {"10.9.0.0/24", "192.168.20.0/24"}};
  Live l;
  l.ports = {{E0, "eth0"}, {A, "usb0"}, {B, "usb1"}}, l.out_ip = ip("10.0.0.100"), l.dns = {"10.0.0.1"};
  const std::string rules = nft_rules(c, l);
  CHECK(has(rules, "iifname \"eth0\" fib daddr type local tcp dport 8080 dnat ip to 192.168.10.5:80"));
  CHECK(has(rules, "ip daddr 10.0.0.60 dnat ip to 192.168.10.5") && has(rules, "dnat ip prefix to ip daddr map { 10.9.0.0/24 : 192.168.20.0/24 }"));
  CHECK(has(rules, "iifname \"zr1\" oifname \"eth0\" accept") && !has(rules, "iifname \"zr2\" oifname \"eth0\" accept"));
  CHECK(has(rules, "iifname != \"zr2\" oifname \"zr2\" masquerade") && !has(rules, "tcp dport 80 accept"));
  c.web.on = true, c.web.tailscale = false;
  CHECK(has(nft_rules(c, l), "tcp dport 80 drop"));
  // 1:1 addresses in the outside's own network belong to the Zero too, the others come by a route.
  CHECK((extra_addresses(c, l) == std::vector<uint32_t>{ip("10.0.0.60"), ip("10.0.0.64"), ip("10.0.0.65"), ip("10.0.0.66"), ip("10.0.0.67")}));
  l.dhcp_paused = {1};
  const std::string dns = dnsmasq_conf(c, l, "/x/leases");
  CHECK(has(dns, "no-dhcp-interface=zr1\n") && !has(dns, "set:zr1") && has(dns, "set:zr2") && has(dns, "server=10.0.0.1@eth0"));
  const NmPlan p = nm_plan(c, l.ports);
  CHECK(p.up.size() == 6);  // 2 bridges, adapter, VLAN, outside, and the cable below the VLAN
  CHECK(iface_of(B + "/4094", l.ports).size() <= 15 && iface_of(B + "/20", l.ports) != iface_of(B + "/21", l.ports));
  // An adapter that is not there has no profile; it gets one when it comes.
  l.ports.erase(A);
  CHECK(nm_plan(c, l.ports).up.size() == 5);
  c.dyn.protocol = "ospf";
  CHECK(has(frr_conf(c, l).set, "interface zr1\n ip ospf area 0.0.0.0\n ip ospf passive") && has(frr_conf(c, l).undo, "no ip ospf passive") && frr_conf(c, l).mark == "router ospf");
  c.dyn.protocol = "off";
  CHECK(frr_conf(c, l).set.empty());
}

static void test_web() {
  using namespace web;
  CHECK(hex(sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(hex(sha256(std::string(1000, 'a'))) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
  CHECK(hex(pbkdf2("password", "salt", 4096)) == "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");  // RFC 7914's algorithm, known value
  const std::string h = hash_password("correct horse");
  CHECK(check_password("correct horse", h) && !check_password("correct horsf", h) && !check_password("", "") && h != hash_password("correct horse"));
  Sessions s;
  const std::string t = s.open(100);
  CHECK(s.valid(t, 200) && !s.valid("", 200) && !s.valid(t + "x", 200) && s.valid(t, 3700) && !s.valid(t, 7400));
  for (int i = 0; i < 4; ++i) s.failed("a", 0);
  CHECK(s.wait("a", 0) == 0);
  s.failed("a", 0);
  CHECK(s.wait("a", 0) == 30 && s.wait("b", 0) == 0 && s.wait("a", 31) == 0);
  Request r;
  CHECK(parse("POST /api HTTP/1.1\r\nCookie: a=1; zerorouter=tok ; b=2\r\nContent-Length: 2\r\n\r\n{", r) == Parsed::More);
  CHECK(parse("POST /api HTTP/1.1\r\nCookie: a=1; zerorouter=tok ; b=2\r\nContent-Length: 2\r\n\r\n{}", r) == Parsed::Done && r.body == "{}" && r.cookie("zerorouter") == "tok" && r.cookie("c").empty());
  CHECK(parse("GET /\r\n\r\n", r) == Parsed::Bad && parse(std::string(20000, 'a'), r) == Parsed::Bad);
  CHECK(parse("POST / HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n", r) == Parsed::Bad && parse("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n", r) == Parsed::Bad);
  CHECK(parse("POST / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\nab", r) == Parsed::Bad);
}

static void test_router() {
  char dir[] = "/tmp/zerorouter-test-XXXXXX";
  if (!mkdtemp(dir)) std::abort();
  int64_t now = 100000;
  bool plugged = true;
  uint32_t other = ip("192.168.10.254");
  Env e;
  e.real = false;
  e.ports = [&] {
    std::vector<Port> p{{E0, "eth0", "", false, true, true, 100, 1}};
    if (plugged) p.push_back({A, "usb0", "", false, false, true, 1000, 1});
    return p;
  };
  e.address = [](const std::string& i) { return i == "eth0" ? Address{ip("10.0.0.100"), 24} : i == "zr1" ? Address{ip("192.168.10.1"), 24} : i == "zr2" ? Address{ip("192.168.20.1"), 24} : Address{}; };
  e.gateway = [](const std::string&) { return ip("10.0.0.1"); };
  e.neighbours = [] { return std::map<uint32_t, Neighbour>{{ip("192.168.10.7"), {"00:1b:1b:00:00:01", "zr1"}}}; };
  e.counters = [](const std::string&) { return Counters{}; };
  e.run = [](const std::vector<std::string>&, const std::string&, std::string&) { return -1; };
  e.read = [](const std::string&) { return std::string(); };
  e.write = [](const std::string&, const std::string&) { return true; };
  e.search_dhcp = [&](const std::string&, const std::function<void(Search)>& done) { done({"", other}); };
  e.taken = [](const std::string&, const std::vector<uint32_t>&) { return std::set<uint32_t>{}; };
  e.now_ms = [&] { return now; };
  e.unix_time = [] { return int64_t{1000}; };
  {
    Router r(e, {dir, dir});
    const auto ask = [&](const json& q) {
      json a;
      r.request(q, [&](const json& j) { a = j; });
      return a;
    };
    CHECK(ask({{"do", "switch"}, {"on", true}})["ok"] == false);  // nothing chosen yet
    json c = to_json(sample());
    CHECK(ask({{"do", "set"}, {"config", c}})["ok"] == true);
    CHECK(ask({{"do", "set"}, {"config", c}})["stale"] == true);  // made from older settings
    CHECK(ask({{"do", "set"}, {"config", 5}})["ok"] == false && ask({{"do", "set"}, {"config", {{"networks", 7}}}})["ok"] == false && ask({{"do", 1}})["ok"] == false);
    // The helper gets its plan at once when it has another one, and otherwise when something changes.
    json plan;
    r.request({{"do", "plan"}, {"have", ""}}, [&](const json& j) { plan = j; });
    CHECK(plan["on"] == false && plan["add"].empty());
    const std::string have = plan["hash"];
    plan = nullptr;
    r.request({{"do", "plan"}, {"have", have}}, [&](const json& j) { plan = j; });
    CHECK(plan.is_null());
    CHECK(ask({{"do", "switch"}, {"on", true}})["on"] == true && plan["on"] == true && !plan["add"].empty());
    // Another DHCP server: ours is silent, until the other one is gone.
    json s = ask({{"do", "status"}});
    CHECK(s["networks"][0]["dhcp"] == "other" && s["state"] == "problem");
    other = 0, now += 16000, r.tick(), r.tick();
    s = ask({{"do", "status"}});
    CHECK(s["networks"][0]["dhcp"] == "on" && s["networks"][0]["machines"] == 1);
    CHECK(ask({{"do", "machines"}})["machines"][0]["maker"] == "Siemens");
    // The adapter is pulled out: the plan changes, its job stays.
    plan = nullptr;
    r.request({{"do", "plan"}, {"have", ""}}, [&](const json& j) { plan = j; });
    const std::string with = plan["hash"];
    plugged = false, r.tick();
    r.request({{"do", "plan"}, {"have", with}}, [&](const json& j) { plan = j; });
    CHECK(plan["hash"] != with);
    CHECK(ask({{"do", "password"}, {"password", "short"}})["ok"] == false && ask({{"do", "password"}, {"password", "long enough"}})["ok"] == true);
    // The page's settings never overwrite the password.
    c = ask({{"do", "config"}})["config"];
    c["web"]["password"] = "x", c["web"]["on"] = true;
    CHECK(ask({{"do", "set"}, {"config", c}})["config"]["web"]["password"] != "x");
  }
  {
    Router again(e, {dir, dir});
    CHECK(again.on());  // the same start of the Zero: goes on
    std::filesystem::remove(std::string(dir) + "/on.json");
    Router fresh(e, {dir, dir});
    CHECK(!fresh.on());
  }
  std::filesystem::remove_all(dir);
}

int main() {
  test_config();
  test_plan();
  test_web();
  test_router();
  std::printf("%d checks, %d failed\n", g_count, g_failed);
  return g_failed ? 1 : 0;
}
