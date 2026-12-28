// The demo: the real server code on a made-up network, for the screenshots and for a look without a cable.
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>

#include "box/box.h"
#include "platform/platform.h"
#include "ui/link.h"

namespace sitebox::ui {
namespace {
using namespace net;

uint32_t ip(const char* s) {
  uint32_t v = 0;
  ip_from_text(s, v);
  return v;
}

class DemoLink : public Link {
 public:
  DemoLink() {
    char dir[] = "/tmp/sitebox-demo-XXXXXX";
    dir_ = mkdtemp(dir) ? dir : "/tmp";
    std::filesystem::create_directories(dir_ + "/files/backup");
    for (const auto& [name, size] : {std::pair<const char*, int>{"switch-firmware-9.4.bin", 18874368}, {"line-1.cfg", 6212}, {"line-2.cfg", 6388}, {"panel-project.zip", 4404019}, {"readme.txt", 812}}) {
      std::ofstream(dir_ + "/files/" + name) << 'x';
      std::filesystem::resize_file(dir_ + "/files/" + name, static_cast<uintmax_t>(size));
    }
    Env e;
    e.interfaces = [this] {
      std::vector<Interface> v{{"wlan0", true, ip("192.168.20.5"), 24}};
      if (wired_) v.push_back({"eth0", false, wired_, prefix_});
      return v;
    };
    e.wired_ports = [] { return std::vector<WiredPort>{{"eth0", true, 1}}; };
    e.hold_address = [this](const std::string&, uint32_t a, int prefix) { return wired_ = a, prefix_ = prefix, std::string(); };
    e.neighbours = [] { return std::map<uint32_t, std::string>{}; };
    // Set in the script: another server is there.
    e.search_dhcp = [](const std::string&, const std::function<void(Search)>& done) { done({"", std::getenv("SITEBOX_DEMO_OTHER") ? ip("192.168.50.254") : 0}); };
    e.set_clock = [](int64_t, const std::function<void(std::string)>& done) { done(""); };
    e.clock = [] { return Clock{static_cast<int64_t>(std::time(nullptr)) - 7500}; };
    e.now_ms = [] { return static_cast<int64_t>(platform::tick_ms()); };
    e.unix_time = [] { return static_cast<int64_t>(std::time(nullptr)); };
    e.sockets = false;
    Config c;
    c.devices = {{"00:80:63:4a:10:02", "Switch line 1", "192.168.50.11"}, {"00:80:63:4a:10:7c", "Switch line 2", "192.168.50.12"}, {"00:1b:1b:33:08:15", "PLC line 1", "192.168.50.21"}};
    const auto keep = [](const std::string&, const nlohmann::json&) { return true; };
    box_ = std::make_unique<Box>(loop_, e, dir_, c, Keeper{keep, keep});
    for (const char* s : {"dhcp", "files", "time", "log"}) call({{"do", "switch"}, {"service", s}, {"on", true}});
    box_->tick();
    box_->dhcp().send = [](const std::string&, uint32_t) {};
    for (const char* s : {"00:80:63:4a:10:02", "00:80:63:4a:10:7c", "00:1b:1b:33:08:15", "00:a0:45:21:7f:03", "00:30:de:0c:55:19"}) ask(s, 1), ask(s, 3);
    ask("00:00:bc:3e:90:41", 0);
    const auto now = static_cast<int64_t>(std::time(nullptr));
    Transfers& t = box_->transfers();
    const auto one = [&](const char* way, const char* from, const char* name, bool store, uint64_t size, uint64_t done, const char* error) {
      const uint64_t id = t.begin(way, ip(from), name, store, size, now - 60);
      t.progress(id, done);
      if (done == size || *error) t.end(id, error);
    };
    one("TFTP", "192.168.50.11", "line-1.cfg", false, 6212, 6212, "");
    one("TFTP", "192.168.50.12", "line-2.cfg", false, 6388, 6388, "");
    one("TFTP", "192.168.50.12", "backup/line-2.cfg", true, 0, 0, "devices may not store files");
    one("FTP", "192.168.50.21", "panel-project.zip", false, 4404019, 4404019, "");
    one("TFTP", "192.168.50.11", "switch-firmware-9.4.bin", false, 18874368, 8493465, "");
    std::string q(48, '\0');
    q[0] = '\x23';
    for (const char* s : {"192.168.50.11", "192.168.50.12", "192.168.50.21", "192.168.50.11"}) box_->time_server().answer(q, ip(s), 1, 1);
    Messages& m = box_->messages();
    m.add(ip("192.168.50.11"), "<134>system: Cold start");
    m.add(ip("192.168.50.12"), "<134>system: Cold start");
    m.add(ip("192.168.50.11"), "<133>port: Port 1/3 link up, 1000 Mbit/s");
    m.add(ip("192.168.50.21"), "<30>plc: Program loaded, 212 blocks");
    m.add(ip("192.168.50.12"), "<132>port: Port 1/7 link down");
    m.add(ip("192.168.50.12"), "<131>power: Power supply 2 has failed");
    m.add(ip("192.168.50.11"), "<134>config: File line-1.cfg loaded from 192.168.50.1");
    m.add(ip("192.168.50.12"), "<133>port: Port 1/7 link up, 100 Mbit/s");
    m.add(ip("192.168.50.21"), "<28>plc: Module 3 does not answer");
  }
  ~DemoLink() override {
    box_.reset();
    std::error_code ec;
    if (dir_.rfind("/tmp/sitebox-demo-", 0) == 0) std::filesystem::remove_all(dir_, ec);
  }

  nlohmann::json call(const nlohmann::json& r) override {
    box_->tick();
    nlohmann::json out = {{"ok", false}, {"error", "no answer"}};
    box_->request(r, [&](nlohmann::json j) { out = std::move(j); });
    return out;
  }

 private:
  // A device asks: 1 and 3 are the two steps of DHCP, 0 is BOOTP.
  void ask(const char* mac, int type) {
    std::string p("\1\1\6", 3);
    p.resize(236, '\0');
    uint8_t m[6];
    mac_to_bytes(mac, m);
    p.replace(28, 6, reinterpret_cast<const char*>(m), 6);
    if (type) {
      put32(p, 0x63825363);
      p += "\x35\x01", p += static_cast<char>(type);
      if (type == 3) for (const auto& d : box_->dhcp().devices(platform::tick_ms())) {
        if (d["mac"] == mac) p += "\x32\x04", put32(p, ip(d["ip"].get<std::string>().c_str()));
      }
      p += '\xFF';
    }
    box_->dhcp_packet(reinterpret_cast<const uint8_t*>(p.data()), p.size());
  }
  std::string dir_;
  uint32_t wired_ = 0;
  int prefix_ = 24;
  Loop loop_;
  std::unique_ptr<Box> box_;
};
}  // namespace

std::shared_ptr<Link> make_demo_link() { return std::make_shared<DemoLink>(); }

}  // namespace sitebox::ui
