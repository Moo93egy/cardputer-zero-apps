// The demo: the real server code on a made-up network, for the screenshots and for a look without a network.
#include <ctime>
#include <random>

#include "dns/server.h"
#include "platform/platform.h"
#include "ui/link.h"

namespace zonekeeper::ui {
namespace {
using namespace dns;

uint32_t ip(const char* s) {
  uint32_t v = 0;
  ip_from_text(s, v);
  return v;
}

class DemoLink : public Link {
 public:
  DemoLink() {
    Env e;
    e.interfaces = [this] {
      std::vector<Interface> v{{"wlan0", true, ip("192.168.20.5"), 24, ip("192.168.20.1")}};
      if (wired_) v.push_back({"eth0", false, wired_, prefix_, 0});
      return v;
    };
    e.idle_ports = [this] { return wired_ ? std::vector<IdlePort>{} : std::vector<IdlePort>{{"eth0", "no address"}}; };
    e.hold_address = [this](const std::string&, uint32_t a, int prefix) {
      wired_ = a, prefix_ = prefix;
      return std::string();
    };
    e.neighbours = [] {
      return std::map<uint32_t, std::string>{{ip("192.168.20.1"), "02:00:5e:00:20:01"}, {ip("192.168.20.10"), "02:00:5e:00:20:10"},
                                             {ip("192.168.20.21"), "02:00:5e:00:20:21"}, {ip("192.168.20.34"), "02:00:5e:00:20:34"},
                                             {ip("192.168.20.40"), "02:00:5e:00:20:40"}, {ip("192.168.20.57"), "02:00:5e:00:20:57"}};
    };
    e.network_servers = [] { return std::vector<uint32_t>{ip("192.168.20.1")}; };
    e.now_ms = [] { return static_cast<int64_t>(platform::tick_ms()); };
    e.unix_time = [] { return static_cast<int64_t>(std::time(nullptr)); };
    e.sockets = false;
    Config c;
    c.enabled = true;
    c.networks = {{"wlan0", "192.168.20.0/24", "02:00:5e:00:20:01"}};
    Zone z;
    z.name = "home.arpa";
    z.entries = {{"files", "CNAME", "nas", 0}, {"wiki", "CNAME", "nas", 0}, {"*.apps", "A", "192.168.20.10", 0}, {"@", "MX", "10 nas", 0},
                 {"@", "TXT", "the lab at home", 0}, {"_http._tcp", "SRV", "0 5 80 nas", 0}};
    Zone lab;
    lab.name = "lab.home.arpa";
    lab.entries = {{"plc", "A", "10.0.8.20", 0}, {"panel", "A", "10.0.8.21", 0}};
    c.zones = {z, lab};
    c.machines = {{"02:00:5e:00:20:10", "nas", "home.arpa", "192.168.20.10", true, Answers::All},
                  {"02:00:5e:00:20:21", "laptop", "home.arpa", "192.168.20.21", true, Answers::All},
                  {"02:00:5e:00:20:40", "camera", "home.arpa", "192.168.20.40", true, Answers::LocalOnly}};
    check(c);
    server_ = std::make_unique<Server>(loop_, e, c, [](const Config&) { return true; });
    server_->fake_upstream = [](const Message& q, Message& a) {
      const std::string n = name_to_text(q.qname);
      a.qr = true;
      if (q.qtype == kPTR) {
        const std::map<std::string, std::string> names = {{"34.20.168.192.in-addr.arpa", "phone.lan"}, {"1.20.168.192.in-addr.arpa", "router.lan"}};
        const auto it = names.find(n);
        Name d;
        if (it != names.end() && name_from_text(it->second, d)) a.answers.push_back({q.qname, kPTR, kIN, 600, d});
        else a.rcode = kNxDomain;
        return true;
      }
      if (q.qtype != kA) return true;
      std::string d;
      put32(d, 0xCB007100u + static_cast<uint32_t>(std::hash<std::string>{}(n) % 250 + 1));  // 203.0.113.x, for examples
      a.answers.push_back({q.qname, kA, kIN, 600, d});
      return true;
    };
    server_->tick();
    for (int i = 0; i < 60; ++i) traffic();
  }

  nlohmann::json call(const nlohmann::json& r) override {
    server_->tick();
    if (r.value("do", "") == "questions") traffic();
    nlohmann::json out = {{"ok", false}, {"error", "no answer"}};
    server_->request(r, [&](nlohmann::json j) { out = std::move(j); });
    return out;
  }

 private:
  void traffic() {
    static const char* const kFrom[] = {"192.168.20.21", "192.168.20.34", "192.168.20.21", "192.168.20.40", "192.168.20.10"};
    static const char* const kNames[] = {"nas.home.arpa", "files.home.arpa", "www.example.com", "photos.apps.home.arpa", "updates.example.net", "plc.lab.home.arpa",
                                         "mail.example.org", "laptop.home.arpa", "printer.home.arpa", "time.example.com"};
    Message q;
    q.id = 1, q.rd = true, q.has_question = true, q.qtype = kA;
    name_from_text(kNames[rng_() % 10], q.qname);
    const std::string p = build(q, 512);
    server_->ask(reinterpret_cast<const uint8_t*>(p.data()), p.size(), ip(kFrom[rng_() % 5]), ip("192.168.20.5"), false, nullptr);
  }

  uint32_t wired_ = 0;  // the Ethernet port's fixed address
  int prefix_ = 24;
  Loop loop_;
  std::unique_ptr<Server> server_;
  std::mt19937 rng_{7};
};
}  // namespace

std::shared_ptr<Link> make_demo_link() { return std::make_shared<DemoLink>(); }

}  // namespace zonekeeper::ui
