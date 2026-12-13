#include "demo/demo_server.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <mutex>
#include <sstream>
#include <vector>

#include <nlohmann/json.hpp>

#include "demo/demo_cert.h"

namespace proxzero::demo {
namespace {

using json = nlohmann::json;

std::string decode(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) {
      out += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
      i += 2;
    } else if (s[i] == '+') {
      out += ' ';
    } else {
      out += s[i];
    }
  }
  return out;
}

std::map<std::string, std::string> parse_form(const std::string& s) {
  std::map<std::string, std::string> out;
  std::stringstream ss(s);
  std::string kv;
  while (std::getline(ss, kv, '&')) {
    const auto eq = kv.find('=');
    if (eq == std::string::npos) out[decode(kv)] = "";
    else out[decode(kv.substr(0, eq))] = decode(kv.substr(eq + 1));
  }
  return out;
}

std::vector<std::string> split_path(const std::string& p) {
  std::vector<std::string> out;
  std::stringstream ss(p);
  std::string part;
  while (std::getline(ss, part, '/')) {
    if (!part.empty()) out.push_back(decode(part));
  }
  return out;
}

constexpr double GiB = 1024.0 * 1024 * 1024;
constexpr double MiB = 1024.0 * 1024;

struct Guest {
  int vmid;
  std::string type, node, name, status, tags;
  int cores;
  double maxmem, maxdisk;
  double load;  // typical CPU use 0..1
  bool tmpl = false;
  long long started = 0;
  std::string lock;
  std::string ostype;
};

struct Snap {
  std::string name, description, parent;
  long long time;
  bool vmstate;
};

struct Vol {
  std::string node;  // empty: shared
  std::string storage, volid, content, format, notes;
  double size;
  long long ctime;
  int vmid;
  bool prot = false;
};

struct DemoTask {
  std::string upid, node, type, id, user;
  long long start = 0, end = 0;  // end 0: running
  std::string status;
  std::vector<std::string> log;
  json on_done;  // a state change applied when it ends
};

class DemoServer : public net::Http {
 public:
  DemoServer() {
    const long long now = std::time(nullptr);
    boot_ = now - 23 * 86400 - 4 * 3600;
    auto g = [&](int id, const char* type, const char* node, const char* name, bool run, int cores, double mem,
                 double disk, double load, const char* tags, const char* os) {
      Guest x{id, type, node, name, run ? "running" : "stopped", tags, cores, mem, disk, load, false, 0, "", ""};
      x.started = run ? now - (id % 7 + 2) * 86400 - id * 977 : 0;
      x.ostype = os;
      guests_.push_back(x);
    };
    g(100, "qemu", "pve1", "home-assistant", true, 2, 4 * GiB, 32 * GiB, 0.06, "smart-home", "l26");
    g(101, "qemu", "pve1", "truenas", true, 4, 16 * GiB, 32 * GiB, 0.11, "storage;nas", "l26");
    g(102, "qemu", "pve1", "win11", false, 4, 8 * GiB, 128 * GiB, 0.25, "desktop", "win11");
    g(103, "qemu", "pve2", "ubuntu-dev", true, 4, 8 * GiB, 64 * GiB, 0.18, "dev", "l26");
    g(104, "qemu", "pve2", "k3s-master", true, 2, 4 * GiB, 40 * GiB, 0.09, "k8s", "l26");
    g(105, "qemu", "pve2", "debian-13-tmpl", false, 2, 2 * GiB, 16 * GiB, 0, "", "l26");
    guests_.back().tmpl = true;
    g(200, "lxc", "pve1", "pihole", true, 1, 512 * MiB, 8 * GiB, 0.02, "dns", "debian");
    g(201, "lxc", "pve1", "jellyfin", true, 4, 4 * GiB, 32 * GiB, 0.14, "media", "debian");
    g(202, "lxc", "pve2", "nginx-proxy", true, 1, 1 * GiB, 8 * GiB, 0.03, "web", "debian");
    g(203, "lxc", "pve2", "nextcloud", false, 2, 4 * GiB, 64 * GiB, 0.08, "web", "debian");
    g(204, "lxc", "pve1", "wireguard", true, 1, 256 * MiB, 4 * GiB, 0.01, "vpn", "alpine");

    snaps_[100] = {{"before-update", "Before HA 2026.11 update", "", now - 23 * 86400, false},
                   {"stable-2026-12", "Works, all integrations OK", "before-update", now - 8 * 86400, true}};
    snaps_[201] = {{"pre-upgrade", "Jellyfin 10.11", "", now - 15 * 86400, false}};
    snaps_[103] = {};

    // Backups: nightly at 03:00 for the last few days.
    std::tm tm{};
    const time_t t0 = static_cast<time_t>(now);
    localtime_r(&t0, &tm);
    tm.tm_hour = 3, tm.tm_min = 0, tm.tm_sec = 0;
    const long long last3 = static_cast<long long>(mktime(&tm)) - (tm.tm_hour > 3 ? 0 : 0);
    for (int day = 0; day < 4; ++day) {
      for (const Guest& x : guests_) {
        if (x.tmpl || x.vmid == 102) continue;
        const long long when = last3 - day * 86400 + (x.vmid % 50) * 60;
        if (when > now) continue;
        char name[96];
        std::tm bt{};
        const time_t bt0 = static_cast<time_t>(when);
        localtime_r(&bt0, &bt);
        std::snprintf(name, sizeof(name), "vzdump-%s-%d-%04d_%02d_%02d-%02d_%02d_%02d.%s", x.type.c_str(), x.vmid,
                      bt.tm_year + 1900, bt.tm_mon + 1, bt.tm_mday, bt.tm_hour, bt.tm_min, bt.tm_sec,
                      x.type == "qemu" ? "vma.zst" : "tar.zst");
        Vol v{"", "nas-backup", std::string("nas-backup:backup/") + name, "backup", x.type == "qemu" ? "vma.zst" : "tar.zst",
              x.name, x.maxdisk * (0.08 + (x.vmid % 5) * 0.03), when, x.vmid};
        v.prot = day == 3 && x.vmid == 100;
        vols_.push_back(v);
      }
    }
    vols_.push_back({"pve1", "local", "local:iso/debian-13.2.0-amd64-netinst.iso", "iso", "iso", "", 784 * MiB, now - 30 * 86400, 0});
    vols_.push_back({"pve1", "local", "local:iso/ubuntu-24.04.3-live-server-amd64.iso", "iso", "iso", "", 3.1 * GiB, now - 60 * 86400, 0});
    vols_.push_back({"pve1", "local", "local:iso/virtio-win-0.1.271.iso", "iso", "iso", "", 709 * MiB, now - 45 * 86400, 0});
    vols_.push_back({"pve1", "local", "local:vztmpl/debian-13-standard_13.1-2_amd64.tar.zst", "vztmpl", "tzst", "", 123 * MiB, now - 50 * 86400, 0});
    vols_.push_back({"pve1", "local", "local:vztmpl/alpine-3.22-default_20250617_amd64.tar.xz", "vztmpl", "txz", "", 3 * MiB, now - 90 * 86400, 0});
    for (const Guest& x : guests_) {
      const std::string st = "local-lvm";
      const std::string disk = x.type == "qemu" ? "vm-" + std::to_string(x.vmid) + "-disk-0" : "vm-" + std::to_string(x.vmid) + "-disk-0";
      vols_.push_back({x.node, st, st + ":" + disk, x.type == "qemu" ? "images" : "rootdir", "raw", "", x.maxdisk, now - 200 * 86400, x.vmid});
    }

    // History of tasks.
    auto old = [&](const char* node, const char* type, const std::string& id, long long ago, int secs, const char* status,
                   std::vector<std::string> log) {
      DemoTask t;
      t.node = node, t.type = type, t.id = id, t.user = "root@pam";
      t.start = now - ago;
      t.end = t.start + secs;
      t.status = status;
      t.log = std::move(log);
      t.upid = make_upid(t);
      tasks_.push_back(t);
    };
    old("pve1", "vzdump", "", 9 * 3600, 1260, "OK",
        {"INFO: starting new backup job: vzdump --mode snapshot --compress zstd --storage nas-backup --all 1",
         "INFO: Starting Backup of VM 100 (qemu)", "INFO: status = running", "INFO: backup mode: snapshot",
         "INFO: creating vzdump archive 'vzdump-qemu-100.vma.zst'", "INFO: transferred 32.00 GiB in 212 seconds",
         "INFO: archive file size: 4.10GB", "INFO: Finished Backup of VM 100 (00:03:34)",
         "INFO: Backup job finished successfully", "TASK OK"});
    old("pve2", "vzdump", "", 9 * 3600 - 60, 980, "OK", {"INFO: Backup job finished successfully", "TASK OK"});
    old("pve1", "qmstart", "102", 26 * 3600, 2, "start failed: QEMU exited with code 1",
        {"kvm: -device vfio-pci,host=0000:01:00.0: vfio 0000:01:00.0: failed to open /dev/vfio/12: Device or resource busy",
         "TASK ERROR: start failed: QEMU exited with code 1"});
    old("pve1", "aptupdate", "", 30 * 3600, 14, "OK", {"starting apt-get update", "Hit:1 http://deb.debian.org/debian trixie InRelease",
                                                       "Reading package lists...", "TASK OK"});
    old("pve2", "vzsnapshot", "201", 15 * 86400, 3, "OK", {"TASK OK"});
    old("pve1", "qmsnapshot", "100", 8 * 86400, 41, "OK", {"saving VM state and RAM using storage 'local-lvm'", "completed saving the VM state in 38s", "TASK OK"});
    old("pve2", "vzstop", "203", 2 * 86400, 4, "OK", {"TASK OK"});
    old("pve1", "qmigrate", "104", 3 * 86400, 31, "OK", {"starting migration of VM 104 to node 'pve2' (192.168.1.12)", "migration finished successfully (duration 00:00:31)", "TASK OK"});
    old("pve2", "vncproxy", "103", 5 * 3600, 600, "OK", {"TASK OK"});
    old("pve1", "vzdump", "201", 50 * 3600, 400, "WARNINGS: 1", {"WARN: unable to detect lxc-console", "TASK WARNINGS: 1"});
  }

  net::HttpResponse send(const net::HttpRequest& q) override {
    std::lock_guard<std::mutex> lock(mutex_);
    net::HttpResponse r;
    const std::string& url = q.url;
    const bool selfsigned = url.find("selfsigned.demo") != std::string::npos;
    if (selfsigned) {
      if (q.want_certificate) r.certificate_pem = kDemoCertificate;
      if (!q.tls.insecure && q.tls.pinned_key.empty()) {
        r.status = 0;
        r.tls_untrusted = true;
        r.error = "SSL peer certificate or SSH remote key was not OK";
        return r;
      }
    }
    if (url.find(".demo") == std::string::npos && url.find("demo.pve") == std::string::npos) {
      r.error = "Could not resolve host";
      return r;
    }
    const auto api = url.find("/api2/json");
    if (api == std::string::npos) {
      r.status = 404;
      r.reason = "Not found";
      return r;
    }
    std::string path = url.substr(api + 10);
    std::string query;
    const auto qm = path.find('?');
    if (qm != std::string::npos) {
      query = path.substr(qm + 1);
      path = path.substr(0, qm);
    }
    auto params = parse_form(q.method == "GET" || q.method == "DELETE" ? query : q.body);
    tick();
    json data;
    int status = 200;
    std::string reason = "OK";
    if (path != "/access/ticket" && !authorized(q)) {
      r.status = 401;
      r.reason = "No ticket";
      r.body = "{\"data\":null}";
      return r;
    }
    route(q.method, split_path(path), params, data, status, reason);
    r.status = status;
    r.reason = reason;
    json body;
    body["data"] = data;
    r.body = body.dump();
    return r;
  }

 private:
  bool authorized(const net::HttpRequest& q) const {
    for (const auto& h : q.headers) {
      if (h.first == "Authorization" && h.second.find("PVEAPIToken=") == 0) return true;
      if (h.first == "Cookie" && h.second.find("PVEAuthCookie=PVE:") == 0 && h.second.find("!tfa!") == std::string::npos) return true;
    }
    return false;
  }

  static std::string make_upid(const DemoTask& t) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "UPID:%s:%08X:%08X:%08llX:%s:%s:%s:", t.node.c_str(), 1000 + static_cast<unsigned>(t.start % 50000),
                  0x1234u, static_cast<unsigned long long>(t.start), t.type.c_str(), t.id.c_str(), t.user.c_str());
    return buf;
  }

  Guest* find(int vmid) {
    for (auto& g : guests_) if (g.vmid == vmid) return &g;
    return nullptr;
  }

  // Ends running tasks after a moment and applies what they do.
  void tick() {
    const long long now = std::time(nullptr);
    for (auto& t : tasks_) {
      if (t.end != 0 || now - t.start < 2) continue;
      t.end = now;
      t.status = "OK";
      t.log.push_back("TASK OK");
      if (t.on_done.is_object()) apply(t.on_done);
    }
  }

  void apply(const json& c) {
    Guest* g = find(c.value("vmid", 0));
    const std::string what = c.value("do", "");
    if (what == "status" && g) {
      g->status = c.value("status", "stopped");
      g->started = g->status == "running" ? std::time(nullptr) : 0;
      g->lock.clear();
    } else if (what == "snapshot" && g) {
      snaps_[g->vmid].push_back(Snap{c.value("name", ""), c.value("description", ""), current_parent(g->vmid),
                                     static_cast<long long>(std::time(nullptr)), c.value("vmstate", false)});
      g->lock.clear();
    } else if (what == "delsnapshot" && g) {
      auto& v = snaps_[g->vmid];
      v.erase(std::remove_if(v.begin(), v.end(), [&](const Snap& s) { return s.name == c.value("name", ""); }), v.end());
      g->lock.clear();
    } else if (what == "backup" && g) {
      char name[96];
      std::tm bt{};
      const time_t t0 = std::time(nullptr);
      localtime_r(&t0, &bt);
      std::snprintf(name, sizeof(name), "vzdump-%s-%d-%04d_%02d_%02d-%02d_%02d_%02d.%s", g->type.c_str(), g->vmid,
                    bt.tm_year + 1900, bt.tm_mon + 1, bt.tm_mday, bt.tm_hour, bt.tm_min, bt.tm_sec,
                    g->type == "qemu" ? "vma.zst" : "tar.zst");
      const std::string st = c.value("storage", "nas-backup");
      vols_.insert(vols_.begin(), Vol{"", st, st + ":backup/" + name, "backup", "zst", g->name, g->maxdisk * 0.12,
                                      static_cast<long long>(t0), g->vmid});
      g->lock.clear();
    } else if (what == "migrate" && g) {
      g->node = c.value("target", g->node);
      g->lock.clear();
    } else if (what == "template" && g) {
      g->tmpl = true;
    } else if (what == "clone" && g) {
      Guest n = *g;
      n.vmid = c.value("newid", 0);
      n.name = c.value("name", g->name + "-clone");
      n.status = "stopped";
      n.tmpl = false;
      n.started = 0;
      guests_.push_back(n);
    } else if (what == "destroy" && g) {
      const int id = g->vmid;
      guests_.erase(std::remove_if(guests_.begin(), guests_.end(), [&](const Guest& x) { return x.vmid == id; }), guests_.end());
    }
  }

  std::string current_parent(int vmid) {
    auto& v = snaps_[vmid];
    return v.empty() ? "" : v.back().name;
  }

  std::string start_task(const std::string& node, const std::string& type, const std::string& id, json on_done,
                         std::vector<std::string> log = {}) {
    DemoTask t;
    t.node = node, t.type = type, t.id = id, t.user = "root@pam";
    t.start = std::time(nullptr);
    t.on_done = std::move(on_done);
    t.log = log.empty() ? std::vector<std::string>{"starting " + type} : std::move(log);
    t.upid = make_upid(t);
    // Keep one UPID per second unique.
    for (const auto& o : tasks_) if (o.upid == t.upid) t.upid += "x";
    tasks_.push_back(t);
    return t.upid;
  }

  json guest_json(const Guest& g) const {
    const long long now = std::time(nullptr);
    const bool run = g.status == "running";
    const double phase = std::sin(static_cast<double>(now) / 37.0 + g.vmid);
    json j = {{"id", g.type + "/" + std::to_string(g.vmid)}, {"type", g.type}, {"vmid", g.vmid}, {"node", g.node},
              {"name", g.name}, {"status", g.status}, {"maxcpu", g.cores}, {"maxmem", g.maxmem},
              {"maxdisk", g.maxdisk}, {"template", g.tmpl ? 1 : 0}, {"tags", g.tags}};
    j["cpu"] = run ? std::max(0.0, g.load * (1 + 0.4 * phase)) : 0;
    j["mem"] = run ? g.maxmem * (0.35 + 0.25 * g.load * 4 + 0.05 * phase) : 0;
    j["disk"] = g.type == "lxc" ? g.maxdisk * 0.41 : 0;
    j["uptime"] = run ? now - g.started : 0;
    j["netin"] = run ? (now - g.started) * 3500.0 * (g.vmid % 9 + 1) : 0;
    j["netout"] = run ? (now - g.started) * 1200.0 * (g.vmid % 7 + 1) : 0;
    j["diskread"] = run ? (now - g.started) * 9000.0 : 0;
    j["diskwrite"] = run ? (now - g.started) * 6000.0 : 0;
    if (!g.lock.empty()) j["lock"] = g.lock;
    if (g.vmid == 100 || g.vmid == 200) j["hastate"] = "started";
    return j;
  }

  json node_json(const std::string& n) const {
    const long long now = std::time(nullptr);
    const bool online = n != "pve3";
    const double cpus = n == "pve1" ? 16 : 8;
    const double maxmem = n == "pve1" ? 64 * GiB : 32 * GiB;
    double cpu = 0.03, mem = 3.2 * GiB;
    for (const Guest& g : guests_) {
      if (g.node != n || g.status != "running") continue;
      cpu += g.load * g.cores / cpus;
      mem += g.maxmem * 0.55;
    }
    cpu *= 1 + 0.15 * std::sin(static_cast<double>(now) / 23.0);
    json j = {{"id", "node/" + n}, {"type", "node"}, {"node", n}, {"status", online ? "online" : "offline"}};
    if (online) {
      j["cpu"] = cpu;
      j["maxcpu"] = cpus;
      j["mem"] = mem;
      j["maxmem"] = maxmem;
      j["disk"] = 18.4 * GiB;
      j["maxdisk"] = 94 * GiB;
      j["uptime"] = now - boot_ - (n == "pve2" ? 86400 * 9 : 0);
    }
    return j;
  }

  struct StoreDef {
    std::string storage, type, content;
    double total, used;
    bool shared;
  };

  std::vector<StoreDef> stores(const std::string& node) const {
    std::vector<StoreDef> s = {
        {"local", "dir", "iso,vztmpl,backup", 94 * GiB, 18.4 * GiB, false},
        {"local-lvm", "lvmthin", "images,rootdir", node == "pve1" ? 1.8 * 1024 * GiB : 900 * GiB,
         node == "pve1" ? 612 * GiB : 288 * GiB, false},
        {"nas-backup", "nfs", "backup", 8 * 1024 * GiB, 5.9 * 1024 * GiB, true},
    };
    if (node == "pve1") s.push_back({"ceph-pool", "rbd", "images", 3 * 1024 * GiB, 1.1 * 1024 * GiB, true});
    return s;
  }

  json rrd(const std::string& tf, double cpus, double maxmem, double base, int seed) const {
    const long long now = std::time(nullptr);
    long long step = 60;
    if (tf == "day") step = 1800;
    else if (tf == "week") step = 10800;
    else if (tf == "month") step = 43200;
    else if (tf == "year") step = 604800;
    json a = json::array();
    for (int i = 70; i >= 0; --i) {
      const long long t = (now / step - i) * step;
      const double x = static_cast<double>(t) / static_cast<double>(step);
      const double wave = 0.5 + 0.5 * std::sin(x / 6.0 + seed) * std::cos(x / 17.0 + seed * 0.3);
      const double spike = (static_cast<long long>(x) % 23 == seed % 23) ? 0.5 : 0;
      json p = {{"time", t}, {"maxcpu", cpus}, {"maxmem", maxmem}};
      p["cpu"] = std::min(1.0, base * (0.6 + wave) + spike * base);
      p["mem"] = maxmem * (0.45 + 0.15 * wave);
      p["netin"] = 40000 * (0.3 + wave) * (seed % 5 + 1) + spike * 900000;
      p["netout"] = 15000 * (0.3 + wave) * (seed % 3 + 1);
      p["diskread"] = 120000 * wave;
      p["diskwrite"] = 300000 * (1 - wave) + spike * 2e6;
      p["loadavg"] = cpus * base * (0.6 + wave);
      p["iowait"] = 0.01 + 0.02 * wave;
      p["memused"] = p["mem"];
      p["memtotal"] = maxmem;
      p["swapused"] = 0.2 * GiB * wave;
      p["rootused"] = 18.4 * GiB;
      a.push_back(p);
    }
    return a;
  }

  void route(const std::string& m, const std::vector<std::string>& p, std::map<std::string, std::string>& f, json& data,
             int& status, std::string& reason) {
    auto fail = [&](int code, const std::string& why) {
      status = code;
      reason = why;
      data = nullptr;
    };
    const size_t n = p.size();
    const long long now = std::time(nullptr);
    if (n == 1 && p[0] == "version") {
      data = {{"version", "9.1.2"}, {"release", "9.1"}, {"repoid", "demo"}};
      return;
    }
    if (n == 2 && p[0] == "access" && p[1] == "ticket" && m == "POST") {
      const std::string user = f["username"];
      const std::string pw = f["password"];
      if (!f["tfa-challenge"].empty()) {
        if (pw == "totp:123456" || pw.rfind("recovery:", 0) == 0) {
          data = {{"username", user}, {"ticket", "PVE:" + user + ":DEMO::sig"}, {"CSRFPreventionToken", "demo-csrf"}};
        } else {
          fail(401, "authentication failure");
        }
        return;
      }
      if (pw != "demo" && pw.rfind("PVE:", 0) != 0) {
        fail(401, "authentication failure");
        return;
      }
      if (user == "tfa@pve" && pw.rfind("PVE:", 0) != 0) {
        data = {{"username", user},
                {"ticket", "PVE:!tfa!%7B%22totp%22%3Atrue%2C%22recovery%22%3A%5B0%2C1%2C3%5D%7D:DEMO::sig"},
                {"NeedTFA", 1}};
        return;
      }
      data = {{"username", user}, {"ticket", "PVE:" + user + ":DEMO::sig"}, {"CSRFPreventionToken", "demo-csrf"}};
      return;
    }
    if (n >= 2 && p[0] == "cluster") {
      if (p[1] == "resources") {
        data = json::array();
        for (const char* nd : {"pve1", "pve2", "pve3"}) data.push_back(node_json(nd));
        for (const Guest& g : guests_) data.push_back(guest_json(g));
        for (const char* nd : {"pve1", "pve2"}) {
          for (const auto& s : stores(nd)) {
            data.push_back({{"id", "storage/" + std::string(nd) + "/" + s.storage}, {"type", "storage"}, {"node", nd},
                            {"storage", s.storage}, {"status", "available"}, {"plugintype", s.type},
                            {"content", s.content}, {"disk", s.used}, {"maxdisk", s.total}, {"shared", s.shared ? 1 : 0}});
          }
        }
        data.push_back({{"id", "storage/pve3/local"}, {"type", "storage"}, {"node", "pve3"}, {"storage", "local"}, {"status", "unknown"}});
        return;
      }
      if (p[1] == "status") {
        data = json::array({{{"type", "cluster"}, {"name", "homelab"}, {"quorate", 1}, {"nodes", 3}, {"version", 7}},
                            {{"type", "node"}, {"name", "pve1"}, {"ip", "192.168.1.11"}, {"online", 1}, {"local", 1}, {"nodeid", 1}},
                            {{"type", "node"}, {"name", "pve2"}, {"ip", "192.168.1.12"}, {"online", 1}, {"nodeid", 2}},
                            {{"type", "node"}, {"name", "pve3"}, {"ip", "192.168.1.13"}, {"online", 0}, {"nodeid", 3}}});
        return;
      }
      if (p[1] == "tasks") {
        data = json::array();
        for (const auto& t : tasks_) {
          json j = {{"upid", t.upid}, {"node", t.node}, {"type", t.type}, {"id", t.id}, {"user", t.user}, {"starttime", t.start}};
          if (t.end) j["endtime"] = t.end, j["status"] = t.status;
          data.push_back(j);
        }
        return;
      }
      if (p[1] == "nextid") {
        int id = 100;
        while (find(id)) ++id;
        data = std::to_string(id);
        return;
      }
      if (p[1] == "log") {
        data = json::array();
        const char* msgs[] = {"successful auth for user 'root@pam'", "starting task UPID:pve1:vzdump", "end task UPID:pve1:vzdump OK",
                              "VM 102 qmp command failed", "successful auth for user 'monitor@pve'"};
        for (int i = 0; i < 5; ++i)
          data.push_back({{"time", now - i * 1800}, {"node", i % 2 ? "pve2" : "pve1"}, {"tag", "pvedaemon"}, {"msg", msgs[i]}});
        return;
      }
    }
    if (n >= 2 && p[0] == "nodes") {
      const std::string node = p[1];
      if (node == "pve3") {
        fail(595, "Connection refused");
        return;
      }
      if (n == 3 && p[2] == "status") {
        if (m == "POST") {
          data = start_task(node, f["command"] == "reboot" ? "reboot" : "shutdown", "", json());
          return;
        }
        const json nj = node_json(node);
        data = {{"cpu", nj["cpu"]}, {"wait", 0.012}, {"uptime", nj["uptime"]},
                {"cpuinfo", {{"cpus", nj["maxcpu"]}, {"sockets", 1}, {"model", node == "pve1" ? "AMD Ryzen 7 5700G with Radeon Graphics" : "Intel(R) Core(TM) i5-8500T CPU @ 2.10GHz"}}},
                {"loadavg", {"0.84", "0.91", "0.77"}},
                {"memory", {{"used", nj["mem"]}, {"total", nj["maxmem"]}, {"free", nj["maxmem"].get<double>() - nj["mem"].get<double>()}}},
                {"swap", {{"used", 0.1 * GiB}, {"total", 8 * GiB}}},
                {"rootfs", {{"used", 18.4 * GiB}, {"total", 94 * GiB}}},
                {"kversion", "Linux 6.17.2-1-pve #1 SMP PREEMPT_DYNAMIC PMX 6.17.2-1"},
                {"current-kernel", {{"release", "6.17.2-1-pve"}}},
                {"pveversion", "pve-manager/9.1.2/demo"},
                {"boot-info", {{"mode", "efi"}, {"secureboot", 0}}}};
        return;
      }
      if (n == 3 && p[2] == "rrddata") {
        data = rrd(f["timeframe"], node == "pve1" ? 16 : 8, node == "pve1" ? 64 * GiB : 32 * GiB, 0.12, node == "pve1" ? 1 : 2);
        return;
      }
      if (n == 3 && (p[2] == "termproxy" || p[2] == "vncshell")) {
        data = {{"port", 5900}, {"ticket", "PVEVNC:DEMO"}, {"user", "root@pam"}, {"upid", start_task(node, "vncshell", "", json())}};
        return;
      }
      if (n == 3 && p[2] == "tasks") {
        data = json::array();
        const int vmid = std::atoi(f["vmid"].c_str());
        for (auto it = tasks_.rbegin(); it != tasks_.rend(); ++it) {
          const auto& t = *it;
          if (t.node != node) continue;
          if (vmid && t.id != std::to_string(vmid)) continue;
          json j = {{"upid", t.upid}, {"node", t.node}, {"type", t.type}, {"id", t.id}, {"user", t.user}, {"starttime", t.start}};
          if (t.end) j["endtime"] = t.end, j["status"] = t.status;
          else j["status"] = "running";
          data.push_back(j);
        }
        return;
      }
      if (n >= 4 && p[2] == "tasks") {
        DemoTask* t = nullptr;
        for (auto& x : tasks_) if (x.upid == p[3]) t = &x;
        if (!t) {
          fail(404, "no such task");
          return;
        }
        if (m == "DELETE") {
          t->end = now;
          t->status = "interrupted by signal";
          t->log.push_back("received interrupt");
          t->log.push_back("TASK ERROR: interrupted by signal");
          return;
        }
        if (n == 5 && p[4] == "log") {
          data = json::array();
          int i = 1;
          for (const auto& l : t->log) data.push_back({{"n", i++}, {"t", l}});
          return;
        }
        if (n == 5 && p[4] == "status") {
          data = {{"status", t->end ? "stopped" : "running"}, {"upid", t->upid}, {"node", t->node}, {"type", t->type}};
          if (t->end) data["exitstatus"] = t->status;
          return;
        }
      }
      if (n == 3 && p[2] == "storage") {
        data = json::array();
        const std::string want = f["content"];
        for (const auto& s : stores(node)) {
          if (!want.empty() && s.content.find(want) == std::string::npos) continue;
          data.push_back({{"storage", s.storage}, {"type", s.type}, {"content", s.content}, {"active", 1}, {"enabled", 1},
                          {"shared", s.shared ? 1 : 0}, {"used", s.used}, {"total", s.total}, {"avail", s.total - s.used}});
        }
        return;
      }
      if (n >= 5 && p[2] == "storage" && p[4] == "content") {
        if (m == "DELETE" && n == 6) {
          const std::string volid = p[5];
          vols_.erase(std::remove_if(vols_.begin(), vols_.end(), [&](const Vol& v) { return v.volid == volid; }), vols_.end());
          data = start_task(node, "imgdel", "", json());
          return;
        }
        data = json::array();
        const int vmid = std::atoi(f["vmid"].c_str());
        for (const auto& v : vols_) {
          if (v.storage != p[3]) continue;
          if (!v.node.empty() && v.node != node) continue;
          if (!f["content"].empty() && v.content != f["content"]) continue;
          if (vmid && v.vmid != vmid) continue;
          json j = {{"volid", v.volid}, {"content", v.content}, {"format", v.format}, {"size", v.size}, {"ctime", v.ctime}};
          if (v.vmid) j["vmid"] = v.vmid;
          if (!v.notes.empty()) j["notes"] = v.notes;
          if (v.prot) j["protected"] = 1;
          data.push_back(j);
        }
        return;
      }
      if (n == 3 && p[2] == "vzdump" && m == "POST") {
        const int vmid = std::atoi(f["vmid"].c_str());
        Guest* g = find(vmid);
        if (!g) {
          fail(500, "guest " + f["vmid"] + " not found");
          return;
        }
        g->lock = "backup";
        data = start_task(node, "vzdump", f["vmid"], {{"do", "backup"}, {"vmid", vmid}, {"storage", f["storage"]}},
                          {"INFO: starting new backup job: vzdump " + f["vmid"] + " --mode " + f["mode"] + " --storage " + f["storage"] +
                               " --compress " + f["compress"],
                           "INFO: Starting Backup of VM " + f["vmid"] + " (" + g->type + ")", "INFO: backup mode: " + f["mode"],
                           "INFO: creating vzdump archive", "INFO: transferred 4.21 GiB in 2 seconds (demo)",
                           "INFO: Finished Backup of VM " + f["vmid"], "INFO: Backup job finished successfully"});
        return;
      }
      if (n == 3 && p[2] == "services") {
        data = json::array();
        const char* svcs[][3] = {{"pveproxy", "PVE API Proxy Server", "running"}, {"pvedaemon", "PVE API Daemon", "running"},
                                 {"pvestatd", "PVE Status Daemon", "running"}, {"pve-cluster", "The Proxmox VE cluster filesystem", "running"},
                                 {"corosync", "Corosync Cluster Engine", "running"}, {"pve-firewall", "Proxmox VE firewall", "running"},
                                 {"spiceproxy", "PVE SPICE Proxy Server", "running"}, {"chrony", "chrony, an NTP client/server", "running"},
                                 {"sshd", "OpenBSD Secure Shell server", "running"}, {"postfix", "Postfix Mail Transport Agent", "running"},
                                 {"cron", "Regular background program processing daemon", "running"},
                                 {"ksmtuned", "Kernel Samepage Merging (KSM) Tuning Daemon", "stopped"},
                                 {"systemd-timesyncd", "Network Time Synchronization", "stopped"}};
        for (auto& s : svcs) {
          const std::string st = service_state_.count(s[0]) ? service_state_[s[0]] : s[2];
          data.push_back({{"service", s[0]}, {"name", s[0]}, {"desc", s[1]}, {"state", st}, {"active-state", st == "running" ? "active" : "inactive"},
                          {"unit-state", std::string(s[0]) == "systemd-timesyncd" ? "masked" : "enabled"}});
        }
        return;
      }
      if (n == 5 && p[2] == "services" && m == "POST") {
        service_state_[p[3]] = p[4] == "stop" ? "stopped" : "running";
        data = start_task(node, "srv" + p[4], p[3], json());
        return;
      }
      if (n == 4 && p[2] == "apt" && p[3] == "update") {
        if (m == "POST") {
          data = start_task(node, "aptupdate", "", json(), {"starting apt-get update", "Reading package lists..."});
          return;
        }
        data = json::array({{{"Package", "pve-manager"}, {"OldVersion", "9.1.1"}, {"Version", "9.1.2"}, {"Title", "Proxmox Virtual Environment Management Tools"}},
                            {{"Package", "proxmox-kernel-6.17"}, {"OldVersion", "6.17.2-1"}, {"Version", "6.17.4-1"}, {"Title", "Latest Proxmox Kernel Image"}},
                            {{"Package", "qemu-server"}, {"OldVersion", "9.0.21"}, {"Version", "9.0.23"}, {"Title", "Qemu Server Tools"}},
                            {{"Package", "openssl"}, {"OldVersion", "3.5.1-1"}, {"Version", "3.5.1-1+deb13u1"}, {"Title", "Secure Sockets Layer toolkit"}},
                            {{"Package", "tzdata"}, {"OldVersion", "2025b-4"}, {"Version", "2025c-0+deb13u1"}, {"Title", "time zone and daylight-saving time data"}}});
        return;
      }
      if (n == 3 && (p[2] == "journal" || p[2] == "syslog")) {
        data = json::array();
        const char* lines[] = {"pvedaemon[1123]: <root@pam> successful auth for user 'root@pam'",
                               "pveproxy[2210]: worker 2211 finished", "pveproxy[2210]: starting 1 worker(s)",
                               "pvestatd[1050]: status update time (5.112 seconds)", "kernel: vmbr0: port 3(tap100i0) entered forwarding state",
                               "systemd[1]: Started session-142.scope - Session 142 of User root.",
                               "pvescheduler[3110]: starting task UPID:pve1:vzdump", "chronyd[880]: Selected source 192.168.1.1",
                               "pve-ha-lrm[1201]: successfully acquired lock 'ha_agent_pve1_lock'", "smartd[700]: Device: /dev/nvme0, SMART Health Status: OK"};
        const int lim = std::max(1, std::atoi(f[p[2] == "journal" ? "lastentries" : "limit"].c_str()));
        for (int i = 0; i < lim && i < 40; ++i) {
          const time_t t = static_cast<time_t>(now - (40 - i) * 97);
          std::tm tm{};
          localtime_r(&t, &tm);
          char stamp[40];
          std::strftime(stamp, sizeof(stamp), "%b %d %H:%M:%S", &tm);
          const std::string l = std::string(stamp) + " " + node + " " + lines[i % 10];
          if (p[2] == "journal") data.push_back(l);
          else data.push_back({{"n", i + 1}, {"t", l}});
        }
        return;
      }
      if (n == 3 && (p[2] == "qemu" || p[2] == "lxc") && m == "POST") {
        // restore
        const int vmid = std::atoi(f["vmid"].c_str());
        if (find(vmid) && f["force"] != "1") {
          fail(500, "unable to restore VM " + f["vmid"] + " - VM " + f["vmid"] + " already exists on node '" + node + "'");
          return;
        }
        data = start_task(node, p[2] == "qemu" ? "qmrestore" : "vzrestore", f["vmid"], json(),
                          {"restore vma archive: " + f["archive"] + f["ostemplate"], "progress 100% (read 4294967296 bytes)", "rescan volumes..."});
        return;
      }
      if (n >= 4 && (p[2] == "qemu" || p[2] == "lxc")) {
        const int vmid = std::atoi(p[3].c_str());
        Guest* g = find(vmid);
        if (!g || g->type != p[2]) {
          fail(500, "Configuration file 'nodes/" + node + "/" + p[2] + "/" + p[3] + ".conf' does not exist");
          return;
        }
        const std::string type = g->type;
        const std::string pre = type == "qemu" ? "qm" : "vz";
        if (n == 4 && m == "DELETE") {
          if (g->status == "running") {
            fail(500, "VM " + p[3] + " is running - destroy failed");
            return;
          }
          data = start_task(node, pre + "destroy", p[3], {{"do", "destroy"}, {"vmid", vmid}});
          return;
        }
        if (n == 6 && p[4] == "status" && p[5] == "current") {
          data = guest_json(*g);
          data["qmpstatus"] = g->status;
          data["cpus"] = g->cores;
          data["agent"] = type == "qemu" ? 1 : 0;
          data["maxswap"] = type == "lxc" ? 512 * MiB : 0;
          data["swap"] = 0;
          if (g->vmid == 100 || g->vmid == 200) data["ha"] = {{"managed", 1}, {"state", "started"}};
          if (g->status == "running") data["pid"] = 4000 + g->vmid;
          if (type == "qemu" && g->status == "running") data["running-machine"] = "pc-q35-10.1+pve0";
          return;
        }
        if (n == 6 && p[4] == "status" && m == "POST") {
          const std::string a = p[5];
          std::string next = g->status;
          if (a == "start" || a == "resume") {
            if (a == "start" && g->status == "running") {
              fail(500, "VM " + p[3] + " already running");
              return;
            }
            next = "running";
          } else if (a == "stop" || a == "shutdown") {
            next = "stopped";
          } else if (a == "suspend") {
            next = f["todisk"] == "1" ? "stopped" : "paused";
          }
          if (g->status != "running" && (a == "shutdown" || a == "reboot" || a == "reset" || a == "suspend")) {
            fail(500, "VM " + p[3] + " not running");
            return;
          }
          if (vmid == 102 && a == "start") {
            data = start_task(node, pre + "start", p[3], json(),
                              {"kvm: -device vfio-pci,host=0000:01:00.0: vfio 0000:01:00.0: failed to open /dev/vfio/12: Device or resource busy"});
            tasks_.back().end = now + 1;
            tasks_.back().status = "start failed: QEMU exited with code 1";
            tasks_.back().log.push_back("TASK ERROR: start failed: QEMU exited with code 1");
            return;
          }
          data = start_task(node, pre + a, p[3], {{"do", "status"}, {"vmid", vmid}, {"status", next}});
          return;
        }
        if (n == 5 && p[4] == "config") {
          if (type == "qemu") {
            data = {{"name", g->name}, {"ostype", g->ostype}, {"cores", g->cores}, {"sockets", 1}, {"cpu", "x86-64-v2-AES"},
                    {"memory", std::to_string(static_cast<int>(g->maxmem / MiB))}, {"balloon", 0}, {"bios", "ovmf"},
                    {"machine", "q35"}, {"boot", "order=scsi0;ide2;net0"}, {"onboot", 1}, {"agent", "1"},
                    {"scsihw", "virtio-scsi-single"},
                    {"scsi0", "local-lvm:vm-" + p[3] + "-disk-0,iothread=1,size=" + std::to_string(static_cast<int>(g->maxdisk / GiB)) + "G"},
                    {"efidisk0", "local-lvm:vm-" + p[3] + "-disk-1,efitype=4m,size=4M"},
                    {"ide2", "none,media=cdrom"}, {"net0", "virtio=BC:24:11:5E:" + std::to_string(10 + vmid % 80) + ":0A,bridge=vmbr0,firewall=1"},
                    {"vga", "std"}, {"smbios1", "uuid=0b8a4e2e-demo"}, {"vmgenid", "demo"}, {"tags", g->tags}, {"digest", "x"},
                    {"description", "Managed%20by%20ProxZero%20demo"}};
            if (vmid == 102) data["hostpci0"] = "0000:01:00.0,pcie=1";
          } else {
            data = {{"hostname", g->name}, {"ostype", g->ostype}, {"arch", "amd64"}, {"cores", g->cores},
                    {"memory", static_cast<int>(g->maxmem / MiB)}, {"swap", 512}, {"onboot", 1}, {"unprivileged", 1},
                    {"features", "nesting=1"}, {"rootfs", "local-lvm:vm-" + p[3] + "-disk-0,size=" + std::to_string(static_cast<int>(g->maxdisk / GiB)) + "G"},
                    {"net0", "name=eth0,bridge=vmbr0,firewall=1,hwaddr=BC:24:11:2A:" + std::to_string(10 + vmid % 80) + ":01,ip=dhcp,type=veth"},
                    {"tags", g->tags}, {"digest", "x"}};
          }
          return;
        }
        if (n == 5 && p[4] == "rrddata") {
          data = rrd(f["timeframe"], g->cores, g->maxmem, g->status == "running" ? g->load : 0, vmid);
          if (g->status != "running") {
            for (auto& pt : data) pt["cpu"] = 0, pt["mem"] = 0, pt["netin"] = 0, pt["netout"] = 0;
          }
          return;
        }
        if (n == 5 && p[4] == "snapshot") {
          if (m == "POST") {
            const std::string name = f["snapname"];
            if (name.empty()) {
              fail(400, "Parameter verification failed.");
              data = nullptr;
              return;
            }
            g->lock = "snapshot";
            data = start_task(node, pre + "snapshot", p[3],
                              {{"do", "snapshot"}, {"vmid", vmid}, {"name", name}, {"description", f["description"]}, {"vmstate", f["vmstate"] == "1"}},
                              {"snapshotting 'drive-scsi0' (local-lvm:vm-" + p[3] + "-disk-0)"});
            return;
          }
          data = json::array();
          for (const auto& s : snaps_[vmid]) {
            json j = {{"name", s.name}, {"description", s.description}, {"snaptime", s.time}};
            if (!s.parent.empty()) j["parent"] = s.parent;
            if (s.vmstate) j["vmstate"] = 1;
            data.push_back(j);
          }
          json cur = {{"name", "current"}, {"description", "You are here!"}, {"running", g->status == "running" ? 1 : 0}};
          if (!snaps_[vmid].empty()) cur["parent"] = snaps_[vmid].back().name;
          data.push_back(cur);
          return;
        }
        if (n >= 6 && p[4] == "snapshot") {
          if (m == "DELETE") {
            data = start_task(node, pre + "delsnapshot", p[3], {{"do", "delsnapshot"}, {"vmid", vmid}, {"name", p[5]}});
            return;
          }
          if (n == 7 && p[6] == "rollback") {
            data = start_task(node, pre + "rollback", p[3], json());
            return;
          }
        }
        if (n == 5 && p[4] == "migrate" && m == "POST") {
          g->lock = "migrate";
          data = start_task(node, type == "qemu" ? "qmigrate" : "vzmigrate", p[3], {{"do", "migrate"}, {"vmid", vmid}, {"target", f["target"]}},
                            {"starting migration of " + std::string(type == "qemu" ? "VM " : "CT ") + p[3] + " to node '" + f["target"] + "'"});
          return;
        }
        if (n == 5 && p[4] == "clone" && m == "POST") {
          data = start_task(node, pre + "clone", p[3], {{"do", "clone"}, {"vmid", vmid}, {"newid", std::atoi(f["newid"].c_str())},
                                                        {"name", f[type == "qemu" ? "name" : "hostname"]}});
          return;
        }
        if (n == 5 && p[4] == "template" && m == "POST") {
          if (g->status == "running") {
            fail(500, "you can't convert a running VM to a template");
            return;
          }
          data = start_task(node, pre + "template", p[3], {{"do", "template"}, {"vmid", vmid}});
          return;
        }
        if (n == 5 && (p[4] == "termproxy" || p[4] == "vncproxy") && m == "POST") {
          data = {{"port", 5900 + vmid % 100}, {"ticket", "PVEVNC:DEMO"}, {"user", "root@pam"}, {"password", "demo1234"},
                  {"upid", start_task(node, p[4] == "vncproxy" ? "vncproxy" : "termproxy", p[3], json())}};
          return;
        }
      }
    }
    fail(501, "Method '" + m + " /" + (p.empty() ? std::string() : p[0]) + "...' not implemented");
  }

  std::mutex mutex_;
  long long boot_ = 0;
  std::vector<Guest> guests_;
  std::map<int, std::vector<Snap>> snaps_;
  std::vector<Vol> vols_;
  std::vector<DemoTask> tasks_;
  std::map<std::string, std::string> service_state_;
};

}  // namespace

std::unique_ptr<net::Http> make_demo_server() { return std::make_unique<DemoServer>(); }

bool is_demo_url(const std::string& base_url) {
  return base_url.find("demo.pve") != std::string::npos || base_url.find("selfsigned.demo") != std::string::npos;
}

}  // namespace proxzero::demo
