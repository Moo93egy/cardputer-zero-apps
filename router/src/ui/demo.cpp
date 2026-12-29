// The demo: the real router code on made-up ports, for the screenshots and for a look without cables.
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>

#include "platform/platform.h"
#include "router/router.h"
#include "ui/link.h"

namespace zerorouter::ui {
namespace {
using namespace net;

Address at(const std::string& s) {
  Address a;
  address_from_text(s, a.ip, a.prefix);
  return a;
}

class DemoLink : public Link {
 public:
  DemoLink() {
    char dir[] = "/tmp/zerorouter-demo-XXXXXX";
    dir_ = mkdtemp(dir) ? dir : "/tmp";
    Env e;
    e.real = false;
    e.ports = [] {
      return std::vector<Port>{{"02:00:5e:10:00:01", "eth0", "USB 10/100 LAN", false, true, true, 100, 1}, {"02:00:5e:10:4c:68", "enx02005e104c68", "USB 10/100/1000 LAN", false, false, true, 1000, 1},
                               {"02:00:5e:10:9a:2f", "enx02005e109a2f", "USB 10/100/1000 LAN", false, false, true, 100, 1}, {"wlan0", "wlan0", "", true, true, true, 0, 1}, {"wl02005e10d0c4", "wlx02005e10d0c4", "802.11ac dongle", true, false, true, 0, 1, "mt76x2u"}};
    };
    if (std::getenv("ZEROROUTER_DEMO_ASLEEP")) e.asleep = [] { return std::vector<Asleep>{{"UB91", true}, {"802.11ax WLAN", false}}; };
    e.address = [](const std::string& i) { return at(i == "eth0" ? "10.20.30.57/24" : i == "zr1" ? "192.168.10.1/24" : i == "zr2" ? "192.168.20.1/24" : i == "wlan0" ? "172.20.4.20/24" : ""); };
    e.gateway = [](const std::string& i) { return i == "eth0" ? at("10.20.30.1").ip : i == "wlan0" ? at("172.20.4.1").ip : 0u; };
    e.probe = [](const std::string& i, const std::function<void(int)>& done) { done(i == "eth0" ? 14 : 31); };
    e.wake = [](const std::string&, const std::string&) { return true; };
    e.neighbours = [] {
      std::map<uint32_t, Neighbour> n;
      n[at("192.168.10.102").ip] = {"b8:27:eb:33:08:15", "zr1"}, n[at("192.168.10.103").ip] = {"00:80:63:4a:10:02", "zr1"}, n[at("192.168.10.117").ip] = {"00:d8:61:5c:21:90", "zr1"};
      n[at("192.168.20.11").ip] = {"00:1b:1b:33:08:15", "zr2"}, n[at("192.168.20.12").ip] = {"00:1b:1b:33:0a:41", "zr2"};
      return n;
    };
    e.counters = [this](const std::string& i) {
      // The sum of a speed that goes up and down.
      const double t = static_cast<double>(e_now());
      const auto sum = [t](double speed) { return static_cast<uint64_t>(speed * (t + 9000 * (1 - std::cos(t / 11000)) * .6 + 2500 * (1 - std::cos(t / 3100)) * .5)); };
      return i == "eth0" ? Counters{sum(2550), sum(410)} : i == "zr1" || i == "enx02005e104c68" ? Counters{sum(390), sum(2480)} : Counters{sum(4), sum(9)};
    };
    e.run = [](const std::vector<std::string>& a, const std::string&, std::string& out) {
      const auto t = static_cast<uint64_t>(e_now());
      if (a[0] == "nft" && a[1] == "-j") {
        const auto one = [](const std::string& ip, uint64_t bytes) { return R"({"elem":{"val":")" + ip + R"(","counter":{"packets":1,"bytes":)" + std::to_string(bytes) + "}}}"; };
        const uint64_t f = a.back() == "up" ? 1 : 9;
        out = R"({"nftables":[{"set":{"elem":[)" + one("192.168.10.117", 90000000 * f + t * 160 * f) + "," + one("192.168.10.102", 14000000 * f + t * 90 * f) + "," + one("192.168.20.11", 40000 + t / 4) + "]}}]}";
      } else if (a[0] == "nmcli" && a.size() > 5 && a[5] == "wifi") out = "82:5180 MHz:WPA2:Workshop\n64:2437 MHz:WPA2 WPA3:Office\n41:2412 MHz::Guests\n";
      else if (a[0] == "nmcli" && a[1] == "-t") out = "GENERAL.CONNECTION:" + std::string(a.back() == "wlan0" ? "Workshop" : "") + "\nWIFI-PROPERTIES.AP:yes\nWIFI-PROPERTIES.5GHZ:yes\n";
      else if (a[0] == "nmcli") out = "10.20.30.1\n";
      else if (a[0] == "ip" && a[1] == "-j") out = R"([{"dst":"default","gateway":"10.20.30.1","dev":"eth0","protocol":"dhcp"},{"dst":"10.20.30.0/24","dev":"eth0","protocol":"kernel"},{"dst":"10.44.0.0/16","gateway":"10.20.30.2","dev":"eth0","protocol":"ospf"},{"dst":"10.45.8.0/22","gateway":"10.20.30.2","dev":"eth0","protocol":"ospf"},{"dst":"192.168.10.0/24","dev":"zr1","protocol":"kernel"},{"dst":"192.168.20.0/24","dev":"zr2","protocol":"kernel"}])";
      else if (a[0] == "vtysh") out = R"({"neighbors":{"10.20.30.2":[{"nbrState":"Full/DR","ifaceAddress":"10.20.30.2"}]}})";
      else return -1;
      return 0;
    };
    e.read = [](const std::string& p) {
      if (p.size() < 6 || p.substr(p.size() - 6) != "leases") return std::string();
      const std::string until = std::to_string(std::time(nullptr) + 3000);
      return until + " b8:27:eb:33:08:15 192.168.10.102 raspberrypi *\n" + until + " 00:80:63:4a:10:02 192.168.10.103 * *\n" + until + " 00:d8:61:5c:21:90 192.168.10.117 office-laptop *\n";
    };
    e.tailscale = [this](const std::string& method, const std::string& path, const std::string& body, std::string& out) {
      if (method == "PATCH") told_ = nlohmann::json::parse(body)["AdvertiseRoutes"];
      nlohmann::json led = told_;
      led.push_back("100.64.0.7/32");
      out = path == "prefs" ? nlohmann::json{{"AdvertiseRoutes", told_}}.dump()
                            : nlohmann::json{{"BackendState", "Running"}, {"TUN", true}, {"Self", {{"DNSName", "zero.example.ts.net."}, {"TailscaleIPs", {"100.64.0.7"}}, {"AllowedIPs", led}, {"KeyExpiry", "2027-06-20T10:00:00Z"}}}}.dump();
      return 200;
    };
    e.write = [](const std::string&, const std::string&) { return true; };
    e.search_dhcp = [](const std::string&, const std::function<void(Search)>& done) { done({}); };
    e.taken = [](const std::string&, const std::vector<uint32_t>&) { return std::set<uint32_t>{}; };
    e.now_ms = [this] { return e_now(); };
    e.unix_time = [] { return static_cast<int64_t>(std::time(nullptr)); };
    if (!std::getenv("ZEROROUTER_DEMO_EMPTY")) {
      Config c;
      c.out.port = "02:00:5e:10:00:01";
      Network office, line;
      office.id = 1, office.name = "Office", office.address = "192.168.10.1/24", office.ports = {"02:00:5e:10:4c:68"};
      line.id = 2, line.name = "Line 1", line.address = "192.168.20.1/24", line.ports = {"02:00:5e:10:9a:2f"}, line.dhcp = false, line.no_gateway = true;
      c.networks = {office, line};
      c.machines = {{"00:1b:1b:33:08:15", "PLC line 1", "192.168.20.11", false}, {"00:1b:1b:33:0a:41", "PLC line 2", "192.168.20.12", false}, {"00:80:63:4a:10:02", "Office switch", "", false}};
      c.forwards = {{"Panel", false, 8080, "192.168.20.12", 80}};
      c.maps = {{"10.20.30.61", "192.168.20.11"}};
      c.names = {{"nas.home", "192.168.10.102"}};
      c.routes = {{"172.16.8.0/24", "192.168.10.103"}};
      c.dyn.protocol = "ospf";
      c.remote.shares = {{0, "192.168.20.11"}, {0, "192.168.20.12", 80, false, 8080}};
      std::ofstream(dir_ + "/config.json") << to_json(c);
    }
    router_ = std::make_unique<Router>(e, Folders{dir_, dir_});
    if (!std::getenv("ZEROROUTER_DEMO_EMPTY")) call({{"do", "switch"}, {"on", true}});
  }
  ~DemoLink() override {
    router_.reset();
    std::error_code ec;
    if (dir_.rfind("/tmp/zerorouter-demo-", 0) == 0) std::filesystem::remove_all(dir_, ec);
  }

  nlohmann::json call(const nlohmann::json& r) override {
    router_->tick();
    nlohmann::json out = {{"ok", false}, {"error", "no answer"}};
    router_->request(r, [&](const nlohmann::json& j) { out = j; });
    return out;
  }

 private:
  static int64_t e_now() { return static_cast<int64_t>(platform::tick_ms()) + 1000; }
  nlohmann::json told_ = nlohmann::json::array();
  std::string dir_;
  std::unique_ptr<Router> router_;
};
}  // namespace

std::shared_ptr<Link> make_demo_link() { return std::make_shared<DemoLink>(); }

}  // namespace zerorouter::ui
