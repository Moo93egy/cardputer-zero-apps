// Unit tests: no network, no graphics. The real thing is tested by tools/net-lab.sh.
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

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

// What the older version saved has to work unchanged.
static void test_old_settings() {
  const json old = json::parse(R"({"boot":false,"tailnet":false,"revision":20,"vlans":[],"hotspots":[],"machines":[],"forwards":[],"maps":[],"routes":[],"names":[],
    "out":{"port":"wlan0","fixed":false,"address":"","gateway":"","dns":"","nat":true,"main":true,"ssh":true},
    "networks":[{"id":1,"name":"Network 1","address":"192.168.10.1/24","ports":["02:00:00:00:0a:01","02:00:00:00:0b:01"],"dhcp":true,"first":"","last":"","lease":3600,"internet":true,"reach":false,"open":false,"no_gateway":false,"limit":0},
                {"id":2,"name":"Network 2","address":"192.168.20.1/24","ports":["02:00:00:00:0e:01"],"dhcp":true,"first":"","last":"","lease":3600,"internet":true,"reach":false,"open":false,"no_gateway":false,"limit":0}],
    "dyn":{"protocol":"off","announce":true,"inside":false,"area":"0.0.0.0","key":"","hello":10,"dead":40,"own_as":65001,"peer_as":65000,"peer":""},
    "web":{"on":true,"port":80,"outside":false,"tailscale":false,"password":"kept"}})");
  Config c = from_json(old);
  CHECK(check(c).empty());
  const json now = to_json(c);
  for (const auto& [k, v] : old.items()) {
    if (k == "networks") for (size_t i = 0; i < v.size(); ++i) for (const auto& [f, x] : v[i].items()) CHECK(now[k][i][f] == x);
    else if (v.is_object()) for (const auto& [f, x] : v.items()) CHECK(now[k][f] == x);
    else CHECK(now[k] == v);
  }
  CHECK(!c.advanced && c.probe && !c.networks[0].guest);
}

static void test_setup() {
  Config c;
  CHECK(!quick_setup(c, {{"from", "wlan0"}}, {}).empty() && !quick_setup(c, {{"from", A}, {"to", {A}}}, {}).empty());
  CHECK(quick_setup(c, {{"from", "wlan0"}, {"to", {A, B}}}, {"192.168.10.0/24"}).empty());
  CHECK(c.networks.size() == 1 && c.networks[0].address == "192.168.11.1/24" && c.networks[0].dhcp && c.networks[0].internet && c.out.nat);
  // It repairs what is there, and keeps the rest.
  c = sample();
  c.networks[0].dhcp = c.networks[0].internet = false, c.machines = {{"00:1b:1b:00:00:01", "PLC", "192.168.20.7", false}};
  CHECK(quick_setup(c, {{"from", "wlan0"}, {"to", {A, E0}}}, {}).empty());
  CHECK(c.out.port == "wlan0" && c.networks.size() == 2 && c.networks[0].dhcp && c.networks[0].internet && c.networks[1].ports.size() == 1 && c.machines.size() == 1);
  // A dongle joins a Wi-Fi, another one is the hotspot.
  const std::string d1 = "wl00c0caa1b2c3", d2 = "wl00c0caa1b2c4";
  CHECK(good_key(d1));
  CHECK(!quick_setup(c, {{"from", d1}, {"to", {d2}}}, {}).empty());  // a hotspot needs a name
  CHECK(quick_setup(c, {{"from", d1}, {"wifi_name", "Cafe"}, {"wifi_password", "long enough"}, {"to", {A, d2}}, {"hotspot", {{"name", "Zero"}, {"password", "long enough"}, {"five", true}}}}, {}).empty());
  const json p = nm_plan(c, {{A, "usb0"}, {B, "usb1"}, {d1, "wlan1"}, {d2, "wlan2"}}).add;
  const std::string plan = p.dump();
  CHECK(has(plan, "\"zerorouter-outside\",\"ifname\",\"wlan1\"") && has(plan, "\"ssid\",\"Cafe\"") && has(plan, "\"ifname\",\"wlan2\"") && has(plan, "\"802-11-wireless.channel\",\"36\""));
  CHECK(!has(plan, "\"ifname\",\"wl00"));
  c.networks[0].guest = true, c.networks[0].limit_up = 8;
  Live l;
  l.ports = {{A, "usb0"}, {d1, "wlan1"}}, l.standby = "eth0";
  const std::string rules = nft_rules(c, l);
  CHECK(has(rules, "iifname { \"zr1\" } goto guest") && has(rules, "limit rate over 1000 kbytes/second") && has(rules, "iifname \"eth0\" goto outside"));
  c.dns = "9.9.9.9 1.1.1.1";
  CHECK(check(c).empty() && c.dns == "9.9.9.9, 1.1.1.1" && has(dnsmasq_conf(c, l, "x"), "server=9.9.9.9@wlan1\nserver=1.1.1.1@wlan1\n"));
  c.dns = "9.9.9.9\nx";
  CHECK(!check(c).empty());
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

// Hints with a cure, the internet check, and the backup.
static void test_help() {
  char dir[] = "/tmp/zerorouter-test-XXXXXX";
  if (!mkdtemp(dir)) std::abort();
  int64_t now = 100000;
  std::map<std::string, int> answers{{"eth0", 12}, {"wlan0", 30}};
  bool somebody = false;
  Env e;
  e.real = false;
  e.ports = [] { return std::vector<Port>{{E0, "eth0", "", false, true, true, 100, 1}, {A, "usb0", "", false, false, true, 1000, 1}, {"wlan0", "wlan0", "", true, true, true, 0, 1}}; };
  e.address = [](const std::string& i) { return i == "eth0" ? Address{ip("10.0.0.100"), 24} : i == "wlan0" ? Address{ip("172.16.0.9"), 24} : i == "zr1" ? Address{ip("192.168.10.1"), 24} : Address{}; };
  e.gateway = [](const std::string& i) { return i == "eth0" ? ip("10.0.0.1") : i == "wlan0" ? ip("172.16.0.1") : 0u; };
  e.neighbours = [&] { return somebody ? std::map<uint32_t, Neighbour>{{ip("192.168.10.7"), {"00:1b:1b:00:00:01", "zr1"}}} : std::map<uint32_t, Neighbour>{}; };
  e.counters = [](const std::string&) { return Counters{}; };
  uint64_t bytes = 1000;
  e.run = [&](const std::vector<std::string>& a, const std::string&, std::string& out) {
    if (a[0] == "nft") return out = R"({"nftables":[{"metainfo":{}},{"set":{"name":"up","elem":[{"elem":{"val":"192.168.10.7","counter":{"packets":1,"bytes":)" + std::to_string(bytes) + "}}}]}}]}", 0;
    if (a[0] == "nmcli" && a[4] == "device" && a[5] == "wifi") return out = "70:2437 MHz:WPA2:My\\:Net\n90:5180 MHz:WPA2:Fast\n40:2437 MHz::Fast\n", 0;
    if (a[0] == "nmcli" && a[3].find("WIFI") != std::string::npos) return out = "GENERAL.CONNECTION:My Net\nWIFI-PROPERTIES.AP:no\nWIFI-PROPERTIES.5GHZ:yes\n", 0;
    return -1;
  };
  e.read = [](const std::string&) { return std::string(); };
  e.write = [](const std::string&, const std::string&) { return true; };
  e.search_dhcp = [](const std::string&, const std::function<void(Search)>& done) { done({}); };
  e.taken = [](const std::string&, const std::vector<uint32_t>&) { return std::set<uint32_t>{}; };
  e.probe = [&](const std::string& i, const std::function<void(int)>& done) { done(answers[i]); };
  e.now_ms = [&] { return now; };
  e.unix_time = [&] { return now / 1000; };
  Router r(e, {dir, dir});
  const auto ask = [&](const json& q) {
    json a;
    r.request(q, [&](const json& j) { a = j; });
    return a;
  };
  const auto wait = [&](int seconds) { for (int i = 0; i < seconds * 2; ++i) now += 500, r.tick(); };
  r.tick();
  json s = ask({{"do", "status"}});
  CHECK(s["hints"][0]["id"] == "setup" && s["set_up"] == false && s["suggestion"]["from"] == E0 && s["suggestion"]["to"] == json{A});
  s = ask({{"do", "setup"}, {"from", E0}, {"to", {A}}, {"web", true}, {"web_password", "long enough"}});
  CHECK(s["ok"] == true && s["on"] == true && s["web"]["password"] == true && s["web"]["urls"][0] == "http://192.168.10.1");
  wait(3);
  s = ask({{"do", "status"}});
  CHECK(s["outside"]["online"]["state"] == "yes" && s["outside"]["online"]["ms"] == 12 && s["state"] == "on");
  // 0.1.0 said "Working" here.
  json c = ask({{"do", "config"}})["config"];
  c["networks"][0]["dhcp"] = false, c["out"]["backup"] = "wlan0";
  CHECK(ask({{"do", "set"}, {"config", c}})["ok"] == true);
  s = ask({{"do", "status"}});
  CHECK(s["state"] == "waiting" && s["hints"][0]["id"] == "dhcp:1" && s["text"] == s["hints"][0]["text"]);
  CHECK(ask({{"do", "fix"}, {"id", "dhcp:1"}})["hints"].empty() && ask({{"do", "fix"}, {"id", "dhcp:9"}})["ok"] == false);
  // The internet goes away, and comes back.
  answers["eth0"] = -1, wait(45);
  s = ask({{"do", "status"}});
  CHECK(s["outside"]["on_backup"] == true && s["outside"]["port"] == "wlan0" && s["state"] == "on");
  answers["eth0"] = 15, wait(10);
  CHECK(ask({{"do", "status"}})["outside"]["on_backup"] == true);  // not at the first sign
  wait(30);
  CHECK(ask({{"do", "status"}})["outside"]["on_backup"] == false);
  answers["eth0"] = answers["wlan0"] = -1, wait(60);
  s = ask({{"do", "status"}});
  CHECK(s["state"] == "waiting" && s["outside"]["online"]["state"] == "none" && s["outside"]["on_backup"] == false);
  // Who used how much, also when the counters start again.
  somebody = true, wait(3);
  ask({{"do", "machines"}}), bytes = 5000, now += 2000;
  CHECK(ask({{"do", "machines"}})["machines"][0]["up"] == 5000);
  bytes = 100, now += 2000;
  CHECK(ask({{"do", "machines"}})["machines"][0]["up"] == 5100);
  const std::string events = ask({{"do", "events"}}).dump();
  CHECK(has(events, "joined for the first time") && has(events, "Internet is back on Built-in port"));
  CHECK(ask({{"do", "history"}})["series"]["outside"]["in"].size() > 10);
  const json near = ask({{"do", "scan"}, {"port", "wlan0"}})["networks"];
  CHECK(near.size() == 2 && near[0]["name"] == "Fast" && near[0]["five"] == true && near[1]["name"] == "My:Net");
  std::filesystem::remove_all(dir);
}

// Access from home, with a Tailscale that only writes down what it is told.
static void test_remote() {
  CHECK(!wrong([](Config& x) { x.remote.shares = {{0, "192.168.10.5", 22}}; }).empty());        // the Zero's own SSH
  CHECK(wrong([](Config& x) { x.remote.shares = {{0, "192.168.10.5", 22, false, 2222}}; }).empty());
  CHECK(!wrong([](Config& x) { x.remote.shares = {{0, "10.1.1.1"}}; }).empty() && !wrong([](Config& x) { x.remote.shares = {{0, "192.168.10.1"}}; }).empty());
  CHECK(!wrong([](Config& x) { x.remote.shares = {{1}, {1}}; }).empty() && !wrong([](Config& x) { x.remote.shares = {{0, "192.168.10.5", 80}, {0, "192.168.10.6", 80}}; }).empty());
  CHECK(!wrong([](Config& x) { x.networks[0].away = "192.168.20.0/24"; }).empty() && !wrong([](Config& x) { x.networks[0].away = "10.77.0.0/16"; }).empty() && !wrong([](Config& x) { x.networks[0].away = "8.8.8.0/24"; }).empty());
  Config c = sample();
  c.networks[1].away = "10.77.2.9", c.remote.keep = true;
  c.remote.shares = {{1}, {0, "192.168.20.7"}, {0, "192.168.20.8", 80, false, 8080}, {5}};
  CHECK(check(c).empty() && c.networks[1].away == "10.77.2.0/24" && c.remote.shares.size() == 3 && !c.remote.keep);  // network 5 is gone, and the router doesn't start by itself
  CHECK((remote_routes(c) == std::vector<std::string>{"192.168.10.0/24", "10.77.2.7/32"}));
  CHECK(to_json(from_json(to_json(c))) == to_json(c));
  Live l;
  CHECK(has(nft_rules(c, l), "chain remote {\n    drop\n") && !has(nft_rules(c, l), "8080"));
  l.remote = true;
  const std::string rules = nft_rules(c, l);
  CHECK(has(rules, "chain remote {\n    oifname \"zr1\" accept\n    ip daddr 192.168.20.7 accept\n    ip daddr 192.168.20.8 tcp dport 80 accept\n    drop\n"));
  CHECK(has(rules, "iifname \"tailscale0\" ip daddr 10.77.2.0/24 dnat ip prefix to ip daddr map { 10.77.2.0/24 : 192.168.20.0/24 }"));
  CHECK(rules.find("goto remote") < rules.find("ct state established,related accept", rules.find("chain forward")));

  char dir[] = "/tmp/zerorouter-test-XXXXXX";
  if (!mkdtemp(dir)) std::abort();
  int64_t now = 100000, clock = 1800000000;
  bool may = true;
  json told = {"0.0.0.0/0", "10.99.0.0/24"};
  const json before = told;
  int writes = 0;
  std::string body;
  Env e;
  e.real = false;
  e.ports = [] { return std::vector<Port>{{E0, "eth0", "", false, true, true, 100, 1}, {A, "usb0", "", false, false, true, 1000, 1}}; };
  e.address = [](const std::string& i) { return i == "eth0" ? Address{ip("10.0.0.100"), 24} : Address{}; };
  e.gateway = [](const std::string&) { return ip("10.0.0.1"); };
  e.neighbours = [] { return std::map<uint32_t, Neighbour>{}; };
  e.counters = [](const std::string&) { return Counters{}; };
  e.run = [](const std::vector<std::string>&, const std::string&, std::string&) { return -1; };
  e.read = [](const std::string&) { return std::string(); };
  e.write = [](const std::string&, const std::string&) { return true; };
  e.search_dhcp = [](const std::string&, const std::function<void(Search)>& done) { done({}); };
  e.taken = [](const std::string&, const std::vector<uint32_t>&) { return std::set<uint32_t>{}; };
  e.now_ms = [&] { return now; };
  e.unix_time = [&] { return clock; };
  e.tailscale = [&](const std::string& method, const std::string& path, const std::string& b, std::string& out) {
    if (path != "prefs") return out = json{{"BackendState", "Running"}, {"Self", {{"TailscaleIPs", {"100.64.0.7", "fd7a::7"}}, {"AllowedIPs", {"100.64.0.7/32", "192.168.10.0/24"}}}}}.dump(), 200;
    if (method == "PATCH") {
      if (!may) return out = "prefs write access denied", 403;
      body = b, ++writes, told = json::parse(b)["AdvertiseRoutes"];
    }
    return out = json{{"AdvertiseRoutes", told}, {"WantRunning", true}}.dump(), 200;
  };
  const auto ask = [](Router& r, const json& q) {
    json a;
    r.request(q, [&](const json& j) { a = j; });
    return a;
  };
  const auto later = [&](Router& r, int64_t s) { now += s * 1000, clock += s, r.tick(); };
  json ours = before;
  ours.push_back("192.168.10.0/24");
  {
    Router r(e, {dir, dir});
    CHECK(ask(r, {{"do", "remote_switch"}, {"on", true}})["ok"] == false);
    Config x = sample();
    x.remote.shares = {{1}}, x.remote.hours = 1;
    ask(r, {{"do", "set"}, {"config", to_json(x)}});
    CHECK(ask(r, {{"do", "remote_switch"}, {"on", true}})["ok"] == false);  // the router is off
    ask(r, {{"do", "switch"}, {"on", true}});
    CHECK(writes == 0);
    may = false;
    json s = ask(r, {{"do", "remote_switch"}, {"on", true}});
    CHECK(s["step"] == "allow" && s["command"] == "sudo tailscale set --advertise-routes=0.0.0.0/0,10.99.0.0/24,192.168.10.0/24" && told == before);
    may = true, later(r, 6);
    CHECK(told == ours && ask(r, {{"do", "remote"}})["step"] == "ready" && writes == 1);
    CHECK(json::parse(body).size() == 2 && json::parse(body)["AdvertiseRoutesSet"] == true);  // nothing else is ever sent
    CHECK(ask(r, {{"do", "status"}})["remote"]["left_text"] == "1 h");
    // Time is up.
    later(r, 3590);
    CHECK(told == ours);
    later(r, 10);
    CHECK(told == before && ask(r, {{"do", "status"}})["remote"]["open"] == false && has(ask(r, {{"do", "events"}}).dump(), "the time is up"));
    // With the router off it closes, and stays closed when the router comes back.
    ask(r, {{"do", "remote_switch"}, {"on", true}}), ask(r, {{"do", "switch"}, {"on", false}});
    CHECK(told == before);
    ask(r, {{"do", "switch"}, {"on", true}});
    CHECK(told == before);
    // What the person shared themselves is not taken away.
    told.push_back("192.168.10.0/24");
    ask(r, {{"do", "remote_switch"}, {"on", true}}), ask(r, {{"do", "remote_switch"}, {"on", false}});
    CHECK(told == ours);
    told = before;
    ask(r, {{"do", "remote_switch"}, {"on", true}});
  }
  CHECK(told == before);  // the service ended
  {
    Router r(e, {dir, dir});
    r.tick();
    CHECK(told == ours);  // an update: it goes on
  }
  told = ours;
  json left = json::parse(R"({"on":true,"since":1,"until":0,"ours":["192.168.10.0/24"]})");
  std::ofstream(std::string(dir) + "/remote.json") << left;
  std::filesystem::remove(std::string(dir) + "/on.json");
  e.tailscale = [&](const std::string& method, const std::string&, const std::string& b, std::string& out) {
    if (method == "PATCH") told = json::parse(b)["AdvertiseRoutes"];
    return out = json{{"AdvertiseRoutes", told}, {"BackendState", "Running"}}.dump(), 200;
  };
  {
    Router r(e, {dir, dir});  // after a power cut, with the router off
    CHECK(!r.on() && !r.idle());
    r.tick();
    CHECK(told == before && r.idle());
    // Asked to open again after a restart; but the clock is still wrong then.
    json x = ask(r, {{"do", "config"}})["config"];
    x["boot"] = true, x["remote"]["keep"] = true, x["remote"]["hours"] = 8;
    ask(r, {{"do", "set"}, {"config", x}}), ask(r, {{"do", "switch"}, {"on", true}}), ask(r, {{"do", "remote_switch"}, {"on", true}});
    CHECK(told == ours);
  }
  {
    const std::string state = std::string(dir) + "/state", run = std::string(dir) + "/run";
    std::filesystem::create_directory(state), std::filesystem::create_directory(run);
    for (const char* f : {"/on.json", "/remote.json", "/config.json"}) std::filesystem::copy_file(std::string(dir) + f, state + f);
    clock -= 5000000;
    Router r(e, {state, run});
    r.tick();
    CHECK(r.on() && told == before && ask(r, {{"do", "remote"}})["step"] == "clock");
    clock += 5000060, now += 6000, r.tick();
    CHECK(told == ours);
  }
  std::filesystem::remove_all(dir);
}

// A USB Wi-Fi without a network port: after ten seconds it is reported, with and without a driver.
static void test_asleep() {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("zr-asleep-" + std::to_string(getpid())), usb = dir / "usb", mod = dir / "mod";
  const auto put = [](const fs::path& p, const std::string& t) { fs::create_directories(p.parent_path()), std::ofstream(p) << t << "\n"; };
  const auto device = [&](const std::string& at, const char* v, const char* p, const char* name) { put(usb / at / "idVendor", v), put(usb / at / "idProduct", p), put(usb / at / "product", name); };
  put(mod / "modules.alias", "alias usb:v0CF3p9271d*dc*dsc*dp*ic*isc*ip*in* ath9k_htc\nalias usb:v0BDAp8153d*dc*dsc*dp*icFFisc*ip*in* r8152\nalias usb:v0BDAp8812d*dc*dsc*dp*ic*isc*ip*in* rtw88_8812au");
  put(mod / "modules.dep", "kernel/drivers/net/wireless/ath/ath9k/ath9k_htc.ko.xz: kernel/net/wireless/cfg80211.ko.xz\nkernel/drivers/net/usb/r8152.ko.xz:\nkernel/drivers/net/wireless/realtek/rtw88/rtw88-8812au.ko.xz:");
  device("1-1.2", "0cf3", "9271", "UB91"), device("1-1.1", "0bda", "8153", "LAN"), device("1-1.3", "046d", "c52b", "USB Receiver"), device("1-1.4", "a69c", "0001", "AX WLAN\x01"), device("1-1.5", "0bda", "8812", "");
  fs::create_directories(usb / "1-1.5" / "1-1.5:1.0" / "net" / "wlan1");
  put(usb / "1-1.2:1.0" / "bInterfaceClass", "ff");
  AsleepSearch s(usb, mod);
  CHECK(s.step(0).empty() && s.step(9000).empty());
  auto r = s.step(12000);
  std::sort(r.begin(), r.end(), [](const Asleep& a, const Asleep& b) { return a.name < b.name; });
  CHECK(r.size() == 2 && r[0].name == "AX WLAN" && !r[0].driver && r[1].name == "UB91" && r[1].driver);
  // It keeps falling off the bus: still reported. Started, or gone for good: not any more.
  fs::rename(usb / "1-1.2", dir / "away");
  CHECK(s.step(16000).size() == 2);
  fs::rename(dir / "away", usb / "1-1.2"), fs::remove_all(usb / "1-1.4");
  CHECK(s.step(18000).size() == 2 && s.step(28000).size() == 1);
  fs::create_directories(usb / "1-1.2" / "1-1.2:1.0" / "net" / "wlan1");
  CHECK(s.step(31000).empty());
  CHECK(AsleepSearch(dir / "none", dir / "none").step(0).empty());
  fs::remove_all(dir);
}

int main() {
  test_asleep();
  test_config();
  test_old_settings();
  test_setup();
  test_help();
  test_plan();
  test_web();
  test_router();
  test_remote();
  std::printf("%d checks, %d failed\n", g_count, g_failed);
  return g_failed ? 1 : 0;
}
