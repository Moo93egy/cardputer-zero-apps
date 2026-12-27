// Unit tests: packets, zones, answers, forwarding rules, machines, settings. No framework: plain checks.
// Real sockets, dig, BIND and a router are used by tools/dns-lab.sh.
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>

#include "daemon/store.h"
#include "dns/server.h"

namespace {
int g_failed = 0, g_checks = 0;
#define CHECK(cond)                                                        \
  do {                                                                     \
    ++g_checks;                                                            \
    if (!(cond)) {                                                         \
      ++g_failed;                                                          \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                      \
  } while (0)

using namespace zonekeeper;
using namespace zonekeeper::dns;
using nlohmann::json;

Name N(const std::string& s) {
  Name n;
  CHECK(name_from_text(s, n));
  return n;
}
uint32_t IP(const std::string& s) {
  uint32_t v = 0;
  CHECK(ip_from_text(s, v));
  return v;
}

std::string question(const std::string& name, uint16_t type, bool edns = true, uint16_t id = 7) {
  Message m;
  m.id = id, m.rd = true, m.has_question = true, m.qname = N(name), m.qtype = type, m.edns = edns;
  return build(m, 65535);
}

// A server without sockets on a pretend network.
struct Rig {
  Loop loop;
  std::vector<Interface> nets{{"wlan0", true, IP("192.168.7.5"), 24, IP("192.168.7.1")}};
  std::map<uint32_t, std::string> arp{{IP("192.168.7.1"), "02:00:00:00:00:01"}, {IP("192.168.7.20"), "02:00:00:00:00:20"}, {IP("192.168.7.30"), "02:00:00:00:00:30"}};
  std::vector<uint32_t> dns{IP("192.168.7.1")};
  std::vector<IdlePort> idle;
  std::vector<std::string> holds;
  std::string hold_error;
  int64_t ms = 1000000, unix_time = 1798300000;
  int asked = 0, saves = 0;
  bool save_ok = true;
  std::unique_ptr<Server> s;

  explicit Rig(Config c = basic()) {
    Env e;
    e.interfaces = [this] { return nets; };
    e.idle_ports = [this] { return idle; };
    e.hold_address = [this](const std::string& iface, uint32_t a, int prefix) {
      holds.push_back(iface + " " + ip_to_text(a) + "/" + std::to_string(prefix));
      return hold_error;
    };
    e.neighbours = [this] { return arp; };
    e.network_servers = [this] { return dns; };
    e.now_ms = [this] { return ms; };
    e.unix_time = [this] { return unix_time; };
    e.sockets = false;
    s = std::make_unique<Server>(loop, e, std::move(c), [this](const Config&) { ++saves; return save_ok; });
    s->fake_upstream = [this](const Message& q, Message& a) {
      ++asked;
      a.qr = true, a.ra = true;
      if (q.qtype == kA) a.answers.push_back({q.qname, kA, kIN, 100, std::string("\x5d\xb8\xd8\x22", 4)});
      else return false;
      return true;
    };
  }
  static Config basic() {
    Config c;
    c.enabled = true;
    c.networks = {{"wlan0", "192.168.7.0/24", "02:00:00:00:00:01"}};
    Zone z;
    z.name = "home.arpa";
    z.entries = {{"nas", "A", "192.168.7.20", 0}, {"files", "CNAME", "nas", 0}, {"web", "CNAME", "www.example.com", 0}, {"*.apps", "A", "192.168.7.40", 0},
                 {"@", "MX", "10 nas", 0}, {"info", "TXT", "hello there", 0}, {"deep.under", "A", "192.168.7.41", 0}, {"_http._tcp", "SRV", "0 5 80 nas", 0}};
    c.zones = {z};
    CHECK(check(c).empty());
    return c;
  }
  Message ask(const std::string& name, uint16_t type, const std::string& from = "192.168.7.30", bool tcp = false) {
    Message m;
    m.rcode = 999;
    raw(question(name, type), from, tcp, [&](const std::vector<std::string>& v) { CHECK(!v.empty() && parse(reinterpret_cast<const uint8_t*>(v[0].data()), v[0].size(), m)); });
    return m;
  }
  void raw(const std::string& q, const std::string& from, bool tcp, Server::Reply r) {
    s->ask(reinterpret_cast<const uint8_t*>(q.data()), q.size(), IP(from), IP("192.168.7.5"), tcp, std::move(r));
  }
  json call(json r) {
    json out;
    s->request(r, [&](json j) { out = std::move(j); });
    return out;
  }
  json change(const std::function<void(json&)>& f) {
    json c = call({{"do", "config"}})["config"];
    f(c);
    return call({{"do", "set"}, {"config", c}});
  }
};

void test_names() {
  Name n;
  CHECK(name_from_text("Nas.Home.arpa.", n) && name_to_text(n) == "Nas.Home.arpa" && lower(n) == N("nas.home.arpa"));
  CHECK(!name_from_text("a..b", n) && !name_from_text("", n) && !name_from_text(std::string(64, 'a'), n));
  CHECK(name_from_text(std::string(63, 'a'), n));
  std::string longest;
  for (int i = 0; i < 127; ++i) longest += "a.";
  CHECK(name_from_text(longest, n) && n.size() == 255 && !name_from_text(longest + "a", n));
  CHECK(is_under(N("a.home.arpa"), N("home.arpa")) && is_under(N("home.arpa"), N("home.arpa")) && !is_under(N("ahome.arpa"), N("home.arpa")));
  uint32_t ip = 0;
  CHECK(name_to_text(reverse_name(IP("192.168.7.20"))) == "20.7.168.192.in-addr.arpa" && ip_from_reverse(reverse_name(IP("192.168.7.20")), ip) && ip == IP("192.168.7.20"));
  CHECK(!ip_from_reverse(N("300.7.168.192.in-addr.arpa"), ip) && !ip_from_reverse(N("7.168.192.in-addr.arpa"), ip));
  CHECK(is_private(IP("172.31.0.1")) && !is_private(IP("172.32.0.1")) && !is_private(IP("9.9.9.9")));
}

void test_packets() {
  // Compressed names come back in full; a rewritten packet means the same.
  Message m;
  m.id = 5, m.qr = true, m.has_question = true, m.qname = N("a.example.com"), m.qtype = kMX, m.edns = true, m.dnssec_ok = true;
  m.answers.push_back({N("a.example.com"), kMX, kIN, 60, std::string("\0\12", 2) + N("mail.example.com")});
  m.additional.push_back({N("mail.example.com"), kA, kIN, 60, "\1\2\3\4"});
  const std::string p = build(m, 65535);
  Message r;
  CHECK(parse(reinterpret_cast<const uint8_t*>(p.data()), p.size(), r) && r.answers.size() == 1 && r.answers[0].data == m.answers[0].data && r.dnssec_ok && r.additional.size() == 1);
  CHECK(record_text(r.answers[0]) == "10 mail.example.com");
  const std::string cut = build(m, 40);
  CHECK(parse(reinterpret_cast<const uint8_t*>(cut.data()), cut.size(), r) && r.tc && r.answers.empty() && r.edns);
  // A pointer to itself and a pointer forward must not hang or read outside.
  std::string evil = question("a.b", kA, false);
  evil[12] = '\xC0', evil[13] = '\x0C';
  CHECK(!parse(reinterpret_cast<const uint8_t*>(evil.data()), evil.size(), r));
  evil[13] = '\x20';
  CHECK(!parse(reinterpret_cast<const uint8_t*>(evil.data()), evil.size(), r));
  for (size_t n = 0; n < p.size(); ++n) CHECK(!parse(reinterpret_cast<const uint8_t*>(p.data()), n, r));
}

void test_random_packets() {
  Rig rig;
  std::mt19937 rng(42);
  std::vector<std::string> seeds = {question("nas.home.arpa", kA), question("web.home.arpa", kANY), question("home.arpa", kAXFR), question("x.apps.home.arpa", kMX, false)};
  int answers = 0;
  for (int i = 0; i < 60000; ++i) {
    std::string p = seeds[rng() % seeds.size()];
    const int edits = 1 + static_cast<int>(rng() % 5);
    for (int k = 0; k < edits; ++k) {
      const unsigned what = rng() % 4;
      if (what == 0 && p.size() > 1) p.resize(rng() % p.size());
      else if (what == 1) p += static_cast<char>(rng());
      else if (!p.empty()) p[rng() % p.size()] = static_cast<char>(rng());
    }
    rig.raw(p, "192.168.7.30", rng() & 1, [&](const std::vector<std::string>& v) {
      ++answers;
      Message m;
      for (const auto& a : v) CHECK(parse(reinterpret_cast<const uint8_t*>(a.data()), a.size(), m) && m.qr);
    });
  }
  CHECK(answers > 10000);
}

void test_zone_answers() {
  Rig r;
  auto m = r.ask("NAS.home.arpa", kA);
  CHECK(m.rcode == 0 && m.aa && m.answers.size() == 1 && record_text(m.answers[0]) == "192.168.7.20" && name_to_text(m.qname) == "NAS.home.arpa");
  m = r.ask("nas.home.arpa", kAAAA);
  CHECK(m.rcode == 0 && m.answers.empty() && m.authority.size() == 1 && m.authority[0].type == kSOA);
  CHECK(r.ask("nothing.home.arpa", kA).rcode == kNxDomain);
  CHECK(r.ask("under.home.arpa", kA).rcode == 0);  // exists because of deep.under
  m = r.ask("files.home.arpa", kA);
  CHECK(m.answers.size() == 2 && m.answers[0].type == kCNAME && record_text(m.answers[1]) == "192.168.7.20");
  m = r.ask("files.home.arpa", kCNAME);
  CHECK(m.answers.size() == 1);
  m = r.ask("web.home.arpa", kA);  // an alias to a name on the internet
  CHECK(m.rcode == 0 && m.answers.size() == 2 && record_text(m.answers[1]) == "93.184.216.34");
  m = r.ask("shop.apps.home.arpa", kA);
  CHECK(m.answers.size() == 1 && name_to_text(m.answers[0].name) == "shop.apps.home.arpa");
  CHECK(r.ask("apps.home.arpa", kA).rcode == 0);
  m = r.ask("home.arpa", kNS);
  CHECK(m.answers.size() == 1 && record_text(m.answers[0]) == "ns.home.arpa");
  m = r.ask("ns.home.arpa", kA);
  CHECK(m.answers.size() == 1 && record_text(m.answers[0]) == "192.168.7.5");
  m = r.ask("home.arpa", kSOA);
  CHECK(m.answers.size() == 1 && m.answers[0].type == kSOA);
  m = r.ask("_http._tcp.home.arpa", kSRV);
  CHECK(record_text(m.answers.at(0)) == "0 5 80 nas.home.arpa");
  CHECK(record_text(r.ask("info.home.arpa", kTXT).answers.at(0)) == "hello there");
  // short names, reverse names
  m = r.ask("nas", kA);
  CHECK(m.rcode == 0 && m.answers.size() == 2 && record_text(m.answers[1]) == "192.168.7.20");
  m = r.ask("20.7.168.192.in-addr.arpa", kPTR);
  CHECK(record_text(m.answers.at(0)) == "nas.home.arpa");
  CHECK(record_text(r.ask("5.7.168.192.in-addr.arpa", kPTR).answers.at(0)) == "ns.home.arpa");
  CHECK(record_text(r.ask("localhost", kA).answers.at(0)) == "127.0.0.1");
}

void test_alias_loop() {
  Config c = Rig::basic();
  c.zones[0].entries.push_back({"a", "CNAME", "b", 0});
  c.zones[0].entries.push_back({"b", "CNAME", "a", 0});
  CHECK(check(c).empty());
  Rig r(c);
  CHECK(r.ask("a.home.arpa", kA).rcode == kServFail);
}

void test_forwarding() {
  Rig r;
  auto m = r.ask("www.example.com", kA);
  CHECK(m.rcode == 0 && !m.aa && r.asked == 1 && m.answers[0].ttl == 100);
  r.ms += 40000;
  m = r.ask("WWW.example.com", kA);
  CHECK(r.asked == 1 && m.answers[0].ttl == 60);  // from memory, with the time that is left
  r.ms += 61000;
  r.ask("www.example.com", kA);
  CHECK(r.asked == 2);
  CHECK(r.ask("fails.example.com", kAAAA).rcode == kServFail);
  // Names of the local network never leave it.
  const int before = r.asked;
  for (const char* n : {"printer.local", "x.lan", "y.internal", "single", "use-application-dns.net", "z.localhost"}) r.ask(n, kA);
  CHECK(r.asked == before && r.ask("printer.local", kA).rcode == kNxDomain && r.ask("use-application-dns.net", kA).rcode == kNxDomain);
  // Private reverse names go to a private server (the router) only.
  r.ask("99.7.168.192.in-addr.arpa", kA);
  CHECK(r.asked == before + 1);
  CHECK(r.change([](json& c) { c["upstreams"] = {"9.9.9.9"}; })["ok"] == true);
  CHECK(r.ask("98.7.168.192.in-addr.arpa", kA).rcode == kNxDomain && r.asked == before + 1);
}

void test_who_may_ask() {
  Rig r;
  bool answered = false;
  r.raw(question("nas.home.arpa", kA), "203.0.113.9", false, [&](const auto&) { answered = true; });
  CHECK(!answered);  // not on this network: no reply at all
  // An answer is never answered, so two servers can't talk forever.
  std::string p = question("nas.home.arpa", kA);
  p[2] = static_cast<char>(p[2] | 0x80);
  r.raw(p, "192.168.7.30", false, [&](const auto&) { answered = true; });
  CHECK(!answered);

  CHECK(r.change([](json& c) { c["machines"] = {{{"mac", "02:00:00:00:00:30"}, {"ip", "192.168.7.30"}, {"answers", "local"}}}; })["ok"] == true);
  CHECK(r.ask("nas.home.arpa", kA).rcode == 0 && r.ask("www.example.com", kA).rcode == kNxDomain && r.ask("web.home.arpa", kA).answers.size() == 1);
  CHECK(r.ask("www.example.com", kA, "192.168.7.20").rcode == 0);
  CHECK(r.change([](json& c) { c["machines"][0]["answers"] = "none"; })["ok"] == true);
  CHECK(r.ask("nas.home.arpa", kA).rcode == kRefused);
  // The rule belongs to the machine, not to its address.
  r.arp.erase(IP("192.168.7.30"));
  r.arp[IP("192.168.7.31")] = "02:00:00:00:00:30";
  r.ms += 10000;
  r.s->tick();
  CHECK(r.ask("nas.home.arpa", kA, "192.168.7.31").rcode == kRefused);
}

void test_transfer() {
  Config c = Rig::basic();
  for (int i = 0; i < 900; ++i) c.zones[0].entries.push_back({"host-" + std::to_string(i), "TXT", std::string(60, 'x'), 0});
  c.zones[0].secondaries = {"192.168.7.20", "10.9.9.9"};
  CHECK(check(c).empty());
  Rig r(c);
  CHECK(r.ask("home.arpa", kAXFR, "192.168.7.30", true).rcode == kRefused);
  CHECK(r.ask("home.arpa", kAXFR, "192.168.7.20", false).rcode == kRefused);
  std::vector<Record> all;
  size_t packets = 0;
  r.raw(question("home.arpa", kAXFR), "192.168.7.20", true, [&](const std::vector<std::string>& v) {
    packets = v.size();
    for (const auto& s : v) {
      Message m;
      CHECK(parse(reinterpret_cast<const uint8_t*>(s.data()), s.size(), m));
      all.insert(all.end(), m.answers.begin(), m.answers.end());
    }
  });
  CHECK(packets > 1 && all.front().type == kSOA && all.back().type == kSOA && all.size() == 900 + 8 + 2 + 2);
  // A secondary on another network may ask about the zone, but not use us for the internet.
  CHECK(r.ask("home.arpa", kSOA, "10.9.9.9").rcode == 0 && r.ask("www.example.com", kA, "10.9.9.9").rcode == kNxDomain && r.asked == 0);
}

void test_machines() {
  Rig r;
  r.s->tick();
  json list = r.call({{"do", "machines"}})["machines"];
  CHECK(list.size() == 3);
  CHECK(r.change([](json& c) { c["machines"] = {{{"mac", "02:00:00:00:00:30"}, {"name", "Laptop"}, {"zone", "home.arpa"}, {"ip", "192.168.7.30"}}}; })["ok"] == true);
  CHECK(record_text(r.ask("laptop.home.arpa", kA).answers.at(0)) == "192.168.7.30");
  CHECK(record_text(r.ask("30.7.168.192.in-addr.arpa", kPTR).answers.at(0)) == "laptop.home.arpa");
  const uint32_t serial = r.s->config().zones[0].serial;
  // The machine gets a new address: the name goes with it and secondaries see a new serial.
  r.arp.erase(IP("192.168.7.30"));
  r.arp[IP("192.168.7.77")] = "02:00:00:00:00:30";
  r.ms += 10000;
  r.s->tick();
  CHECK(record_text(r.ask("laptop.home.arpa", kA).answers.at(0)) == "192.168.7.77" && r.s->config().zones[0].serial > serial);
  // Not when the person switched that off, and not while the old address still answers.
  CHECK(r.change([](json& c) { c["machines"][0]["follow"] = false; })["ok"] == true);
  r.arp.erase(IP("192.168.7.77"));
  r.arp[IP("192.168.7.78")] = "02:00:00:00:00:30";
  r.ms += 10000;
  r.s->tick();
  CHECK(record_text(r.ask("laptop.home.arpa", kA).answers.at(0)) == "192.168.7.77");
  CHECK(r.change([](json& c) { c["machines"][0]["follow"] = true, c["machines"][0]["ip"] = "192.168.7.78"; })["ok"] == true);
  r.arp[IP("192.168.7.79")] = "02:00:00:00:00:30";
  r.ms += 10000;
  r.s->tick();
  CHECK(record_text(r.ask("laptop.home.arpa", kA).answers.at(0)) == "192.168.7.78");
  list = r.call({{"do", "machines"}})["machines"];
  int laptops = 0;
  for (const auto& m : list) laptops += m["mac"] == "02:00:00:00:00:30";
  CHECK(laptops == 1);
}

void test_networks() {
  Rig r;
  CHECK(r.call({{"do", "status"}})["networks"][0]["serving"] == true);
  // Another Wi-Fi with the same numbers: a different router, so no answers there.
  r.arp[IP("192.168.7.1")] = "02:00:00:00:00:99";
  r.ms += 4000;
  r.s->tick();
  json n = r.call({{"do", "status"}})["networks"][0];
  CHECK(n["serving"] == false && n["agreed"] == false && n["known"] == true);
  r.arp.erase(IP("192.168.7.1"));
  r.ms += 4000;
  r.s->tick();
  CHECK(r.call({{"do", "status"}})["networks"][0]["known"] == false);
  // The router now hands out this device as name server: the router stays the upstream server.
  r.dns = {IP("192.168.7.5")};
  r.ms += 4000;
  r.s->tick();
  CHECK(r.call({{"do", "status"}})["upstreams"] == json({"192.168.7.1"}));
}

// Ethernet is listed and can be chosen before the cable is in.
void test_wired_port() {
  Rig r;
  const auto later = [&] { r.ms += 4000; r.s->tick(); return r.call({{"do", "status"}})["networks"]; };
  r.idle = {{"eth0", "no cable"}};
  json n = later();
  CHECK(n.size() == 2 && n[1]["iface"] == "eth0" && n[1]["idle"] == "no cable" && n[1]["agreed"] == false && n[1]["serving"] == false);
  // Not chosen: the cable alone starts nothing.
  const Interface wired{"eth0", false, IP("10.0.8.1"), 24, 0};
  r.idle.clear(), r.nets.push_back(wired);
  CHECK(later()[1]["serving"] == false);
  r.nets.pop_back(), r.idle = {{"eth0", "no cable"}};
  later();
  CHECK(r.change([](json& c) { c["networks"].push_back({{"iface", "eth0"}, {"subnet", "*"}, {"gateway", ""}}); })["ok"] == true);
  n = later();
  CHECK(n[1]["agreed"] == true && n[1]["serving"] == false);
  r.idle.clear(), r.nets.push_back(wired);
  n = later();
  CHECK(n.size() == 2 && n[1]["serving"] == true && n[1]["address"] == "10.0.8.1");
  r.nets.back() = {"eth0", false, IP("172.16.4.9"), 16, IP("172.16.0.1")};  // another network, its router not known yet
  n = later();
  CHECK(n[1]["serving"] == true && n[1]["address"] == "172.16.4.9");
  CHECK(r.change([](json& c) { c["networks"].erase(1); })["ok"] == true);
  CHECK(later()[1]["serving"] == false);
  // It never holds for Wi-Fi.
  CHECK(r.change([](json& c) { c["networks"] = {{{"iface", "wlan0"}, {"subnet", "*"}, {"gateway", ""}}}; })["ok"] == true);
  CHECK(later()[0]["serving"] == false);
}

void test_fixed_address() {
  Rig r;
  const auto later = [&] { r.ms += 4000; r.holds.clear(); r.s->tick(); return r.call({{"do", "status"}})["networks"]; };
  const auto set = [&](const std::string& a) { return r.change([a](json& c) { c["fixed"] = {{{"iface", "eth0"}, {"address", a}}}; }); };
  r.idle = {{"eth0", "no cable"}};
  later();
  for (const char* bad : {"", "x", "192.168.50", "192.168.50.0", "192.168.50.255", "192.168.50.1/31", "192.168.50.1/", "192.168.50.1/8", "8.8.8.8", "100.100.100.100", "127.0.0.1", "169.254.1.1", "172.32.0.1/16"}) CHECK(set(bad)["ok"] == false);
  // The Wi-Fi's own numbers, also inside a larger network.
  CHECK(set("192.168.7.1")["ok"] == false && set("192.168.1.1/16")["ok"] == false);
  CHECK(set(" 192.168.50.1 ")["config"]["fixed"][0]["address"] == "192.168.50.1/24");
  json n = later();
  CHECK(r.holds.empty() && n[1]["agreed"] == true && n[1]["serving"] == false);  // no cable: nothing is set
  r.idle = {{"eth0", "no address"}};
  later();
  CHECK(r.holds == std::vector<std::string>{"eth0 192.168.50.1/24"});
  r.hold_error = "Another machine has this address";
  CHECK(later()[1]["error"] == r.hold_error);
  r.hold_error.clear();
  r.idle.clear(), r.nets.push_back({"eth0", false, IP("192.168.50.1"), 24, 0});
  n = later();
  CHECK(r.holds.empty() && n[1]["serving"] == true && n[1]["error"] == "");
  // A second address, from the network, is a different matter.
  r.nets.push_back({"eth0", false, IP("172.16.4.9"), 16, 0});
  n = later();
  CHECK(n[1]["serving"] == true && n[2]["serving"] == false);
  r.nets.pop_back();
  // Cable out: the address goes. Moved to a Wi-Fi with the same numbers: it goes too, and says why.
  r.nets.back().cable = false;
  later();
  CHECK(r.holds == std::vector<std::string>{"eth0 0.0.0.0/0"});
  r.nets.back().cable = true;
  r.nets.back().address = IP("192.168.50.1");
  later();
  r.nets.pop_back(), r.idle = {{"eth0", "no address"}};
  r.nets[0].address = IP("192.168.50.77"), r.nets[0].gateway = 0;
  n = later();
  CHECK(std::count(r.holds.begin(), r.holds.end(), "eth0 192.168.50.1/24") == 0 && n[1]["error"].get<std::string>().find("Wi-Fi already uses") == 0);
  CHECK(r.change([](json& c) { c["short_names"] = false; })["ok"] == true);  // other settings can still be changed
  r.nets[0].address = IP("192.168.7.5");
  later();
  r.holds.clear();
  CHECK(r.change([](json& c) { c["enabled"] = false; })["ok"] == true);
  CHECK(r.holds == std::vector<std::string>{"eth0 0.0.0.0/0"});
}

void test_settings() {
  Rig r;
  const auto refused = [&](const std::function<void(json&)>& f) { return r.change(f)["ok"] == false; };
  CHECK(refused([](json& c) { c["zones"][0]["name"] = "office.local"; }));
  CHECK(refused([](json& c) { c["zones"].push_back(c["zones"][0]); }));
  CHECK(refused([](json& c) { c["zones"][0]["entries"].push_back({{"name", "nas"}, {"type", "CNAME"}, {"value", "x"}}); }));
  CHECK(refused([](json& c) { c["zones"][0]["entries"].push_back({{"name", "nas"}, {"type", "A"}, {"value", "192.168.7.20"}}); }));
  CHECK(refused([](json& c) { c["zones"][0]["entries"].push_back({{"name", "x"}, {"type", "A"}, {"value", "192.168.7.300"}}); }));
  CHECK(refused([](json& c) { c["zones"][0]["entries"].push_back({{"name", "@"}, {"type", "CNAME"}, {"value", "x"}}); }));
  CHECK(refused([](json& c) { c["zones"][0]["entries"].push_back({{"name", "a.*"}, {"type", "A"}, {"value", "1.2.3.4"}}); }));
  CHECK(refused([](json& c) { c["machines"] = {{{"name", "files"}, {"zone", "home.arpa"}, {"ip", "192.168.7.9"}}}; }));
  CHECK(refused([](json& c) { c["upstreams"] = {"127.0.0.1"}; }));
  CHECK(refused([](json& c) { c["zones"] = 5; }));
  CHECK(refused([](json& c) { c["revision"] = 9999; }));
  CHECK(r.saves == 0 && r.s->config().revision == 0);
  r.save_ok = false;
  CHECK(refused([](json& c) { c["enabled"] = false; }) && r.s->enabled());
  r.save_ok = true;
  const uint32_t serial = r.s->config().zones[0].serial;
  CHECK(r.change([](json& c) { c["short_names"] = false; })["ok"] == true && r.s->config().zones[0].serial == serial);
  CHECK(r.ask("nas", kA).rcode == kNxDomain);
  CHECK(r.change([](json& c) { c["zones"][0]["ttl"] = 60; })["ok"] == true && r.s->config().zones[0].serial > serial);

  char dir[] = "/tmp/zk-test-XXXXXX";
  CHECK(mkdtemp(dir) != nullptr);
  bool damaged = true;
  CHECK(store::load(dir, &damaged).zones.empty() && !damaged);
  CHECK(store::save(dir, r.s->config()));
  CHECK(to_json(store::load(dir, &damaged)) == to_json(r.s->config()) && !damaged);
  std::ofstream(std::string(dir) + "/config.json") << "{\"zones\": [";
  CHECK(store::load(dir, &damaged).zones.empty() && damaged);
  CHECK(std::filesystem::exists(std::string(dir) + "/config.damaged.json"));
  std::filesystem::remove_all(dir);
}

void test_requests() {
  Rig r;
  json a = r.call({{"do", "lookup"}, {"name", "files.home.arpa"}, {"type", "A"}});
  CHECK(a["ok"] == true && a["answers"].size() == 2 && a["own"] == true);
  CHECK(r.call({{"do", "nonsense"}})["ok"] == false && r.call({{"do", 5}})["ok"] == false);
  r.ask("nas.home.arpa", kA);
  json q = r.call({{"do", "questions"}})["questions"];
  CHECK(q.size() == 1 && q[0]["how"] == "local" && q[0]["answer"] == "192.168.7.20");  // tests from the app are not listed
  CHECK(r.change([](json& c) { c["keep_questions"] = false; })["ok"] == true);
  r.ask("nas.home.arpa", kA);
  CHECK(r.call({{"do", "questions"}})["questions"].empty());
  const std::string z = r.call({{"do", "export"}, {"zone", "home.arpa"}})["text"];
  CHECK(z.find("$ORIGIN home.arpa.") == 0 && z.find("info.home.arpa.\t300\tIN\tTXT\t\"hello there\"") != std::string::npos);
}

void test_system_files() {
  const auto arp = parse_arp("IP address HW type Flags HW address Mask Device\n192.168.7.1 0x1 0x2 AA:00:00:00:00:01 * wlan0\n192.168.7.9 0x1 0x0 00:00:00:00:00:00 * wlan0\n");
  CHECK(arp.size() == 1 && arp.begin()->second == "aa:00:00:00:00:01");
  CHECK(parse_default_gateway("Iface Destination Gateway Flags\nwlan0\t00000000\t0107A8C0\t0003\n", "wlan0") == IP("192.168.7.1"));
  CHECK(parse_resolv_conf("nameserver 100.100.100.100\nnameserver 127.0.0.53\nnameserver fe80::1\nnameserver 192.168.7.1\n") == std::vector<uint32_t>{IP("192.168.7.1")});
}
}  // namespace

int main() {
  test_names();
  test_packets();
  test_zone_answers();
  test_alias_loop();
  test_forwarding();
  test_who_may_ask();
  test_transfer();
  test_machines();
  test_networks();
  test_wired_port();
  test_fixed_address();
  test_settings();
  test_requests();
  test_system_files();
  test_random_packets();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
