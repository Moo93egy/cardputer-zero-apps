// Proxmox VE: nodes, guests, storage, failed tasks of the last day, and each node's CPU and memory
// over 24 hours (Proxmox keeps those itself). Uses an API token: "token_id" (user@realm!name) and "token_secret".
#include <algorithm>
#include <ctime>
#include <set>

#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

class Proxmox : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    json j;
    std::string err;
    if (!get(http, "/api2/json/cluster/resources", j, err)) return error_state(err);

    const std::string only_node = cfg_.str("node");
    std::vector<Line> nodes, guests, storage;
    std::vector<std::string> online_nodes;
    std::string busiest;
    double busiest_cpu = 0;
    int running = 0, guests_n = 0, nodes_up = 0, nodes_n = 0;
    double cpu = 0, maxcpu = 0, mem = 0, maxmem = 0;
    Health h = Health::Ok;

    for (const json& it : j.value("data", json::array())) {
      const std::string type = it.value("type", std::string());
      const std::string node = it.value("node", std::string());
      if (!only_node.empty() && node != only_node) continue;
      const std::string status = it.value("status", std::string("unknown"));
      if (type == "node") {
        ++nodes_n;
        const bool online = status == "online";
        if (online) ++nodes_up, online_nodes.push_back(node);
        const double c = it.value("cpu", 0.0), mc = it.value("maxcpu", 1.0);
        const double m = it.value("mem", 0.0), mm = it.value("maxmem", 1.0);
        cpu += c * mc;
        maxcpu += mc;
        mem += m;
        maxmem += mm;
        Line l;
        l.label = node;
        if (!online) {
          l.health = Health::Down;
          l.value = status;
          h = Health::Down;
        } else {
          const double mem_pct = mm > 0 ? m * 100 / mm : 0;
          l.health = mem_pct > 90 || c > 0.9 ? Health::Warn : Health::Ok;
          l.value = "CPU " + fmt::percent(c * 100, 0) + " · RAM " + fmt::percent(mem_pct, 0) + " · up " +
                    fmt::duration(it.value("uptime", 0LL));
          h = worst(h, l.health);
        }
        nodes.push_back(l);
      } else if (type == "qemu" || type == "lxc") {
        if (it.value("template", 0) == 1) continue;
        ++guests_n;
        Line l;
        l.label = std::to_string(it.value("vmid", 0)) + " " + it.value("name", std::string("?"));
        if (status == "running") {
          ++running;
          l.health = Health::Ok;
          if (it.value("cpu", 0.0) > busiest_cpu) busiest_cpu = it.value("cpu", 0.0), busiest = it.value("name", std::string("?"));
          const double mm = it.value("maxmem", 0.0);
          l.value = std::string(type == "lxc" ? "CT" : "VM") + " · CPU " + fmt::percent(it.value("cpu", 0.0) * 100, 0) +
                    (mm > 0 ? " · " + fmt::bytes(it.value("mem", 0.0)) : "");
        } else {
          l.health = Health::Unknown;
          l.value = std::string(type == "lxc" ? "CT " : "VM ") + status;
        }
        guests.push_back(l);
      } else if (type == "storage" && cfg_.flag("show_storage", true)) {
        const double d = it.value("disk", 0.0), md = it.value("maxdisk", 0.0);
        if (md <= 0) continue;
        const double pct = d * 100 / md;
        Line l;
        l.label = "disk " + it.value("storage", std::string("?")) + (nodes_n > 1 || only_node.empty() ? "@" + node : "");
        l.health = pct > 90 ? Health::Warn : Health::Ok;
        l.value = fmt::percent(pct, 0) + " of " + fmt::bytes(md);
        h = worst(h, l.health);
        storage.push_back(l);
      }
    }
    std::sort(guests.begin(), guests.end(), [](const Line& a, const Line& b) {
      if (a.health != b.health) return a.health == Health::Ok;
      return a.label < b.label;
    });

    WidgetState s;
    if (nodes_n == 0) return error_state("No nodes visible (token rights?)");
    const std::vector<Line> tasks = failed_tasks(http, only_node);
    if (!tasks.empty()) h = worst(h, Health::Warn);
    s.health = h;
    s.metric = maxcpu > 0 ? cpu * 100 / maxcpu : NAN;
    s.value = "CPU " + fmt::percent(s.metric, 0);
    s.caption = std::to_string(running) + "/" + std::to_string(guests_n) + " guests · RAM " +
                fmt::percent(maxmem > 0 ? mem * 100 / maxmem : 0, 0);
    if (nodes_up < nodes_n) s.caption = std::to_string(nodes_n - nodes_up) + " node(s) offline";
    s.metric_label = "CPU %";
    s.highlights.push_back({Health::Ok, std::to_string(running) + "/" + std::to_string(guests_n) + " guests running",
                            busiest.empty() ? "" : busiest + " " + fmt::percent(busiest_cpu * 100, 0) + " CPU"});
    if (std::time(nullptr) - graphs_at_ >= 300) load_graphs(http, online_nodes);
    s.graphs = graphs_;
    s.lines = tasks;
    s.lines.insert(s.lines.end(), nodes.begin(), nodes.end());
    s.lines.insert(s.lines.end(), guests.begin(), guests.end());
    s.lines.insert(s.lines.end(), storage.begin(), storage.end());
    return s;
  }

 private:
  bool get(Http& http, const std::string& path, json& out, std::string& err) {
    HttpRequest r = req("GET", path);
    r.headers.push_back({"Authorization", "PVEAPIToken=" + cfg_.str("token_id") + "=" + cfg_.str("token_secret")});
    return parse_json(http.request(r), out, err);
  }

  // Tasks (backups, replication, migrations) whose last run in the past 24 hours failed.
  std::vector<Line> failed_tasks(Http& http, const std::string& only_node) {
    std::vector<Line> out;
    json j;
    std::string err;
    if (!get(http, "/api2/json/cluster/tasks", j, err) || !j.contains("data") || !j["data"].is_array()) return out;
    std::vector<json> tasks = j["data"].get<std::vector<json>>();
    std::sort(tasks.begin(), tasks.end(),
              [](const json& a, const json& b) { return fmt::num(a, "starttime") > fmt::num(b, "starttime"); });
    // Closing a console counts as a failed task in Proxmox; nobody needs to hear about that.
    static const std::set<std::string> kConsoles = {"vncproxy", "vncshell", "termproxy", "spiceproxy", "spiceshell"};
    std::set<std::string> seen;
    const double now = static_cast<double>(std::time(nullptr));
    for (const json& t : tasks) {
      const std::string type = fmt::str(t, "type"), status = fmt::str(t, "status"), node = fmt::str(t, "node");
      if (status.empty() || kConsoles.count(type) || (!only_node.empty() && node != only_node)) continue;
      const std::string id = fmt::str(t, "id");
      if (!seen.insert(type + "/" + id + "/" + node).second) continue;  // a newer run decides
      const double age = now - fmt::num(t, "endtime", now);
      if (status == "OK" || status.rfind("WARNINGS", 0) == 0 || age > 86400) continue;
      const std::string what = type == "vzdump" ? "backup" : type;
      out.push_back({Health::Warn, what + (id.empty() ? "" : " " + id) + "@" + node,
                     "failed " + fmt::ago(static_cast<int64_t>(age)) + ": " + status});
    }
    return out;
  }

  void load_graphs(Http& http, const std::vector<std::string>& nodes) {
    graphs_at_ = std::time(nullptr);
    std::vector<Graph> graphs;
    for (size_t i = 0; i < nodes.size() && i < 4; ++i) {
      json j;
      std::string err;
      if (!get(http, "/api2/json/nodes/" + url_encode(nodes[i]) + "/rrddata?timeframe=day&cf=AVERAGE", j, err)) continue;
      std::vector<double> cpu, mem;
      for (const json& p : j.value("data", json::array())) {
        cpu.push_back(fmt::num(p, "cpu", NAN) * 100);
        mem.push_back(fmt::num(p, "memused", NAN) * 100 / fmt::num(p, "memtotal", NAN));
      }
      graphs.push_back({nodes[i] + " CPU", "%", "24 h", NAN, downsample(cpu)});
      graphs.push_back({nodes[i] + " memory", "%", "24 h", 100, downsample(mem)});
    }
    if (!graphs.empty()) graphs_ = std::move(graphs);
  }

  std::vector<Graph> graphs_;
  int64_t graphs_at_ = 0;
};

}  // namespace

std::unique_ptr<Widget> make_proxmox(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty() || cfg.str("token_id").empty() || cfg.str("token_secret").empty()) {
    error = "proxmox needs \"url\", \"token_id\" and \"token_secret\"";
    return nullptr;
  }
  return std::make_unique<Proxmox>(cfg);
}

}  // namespace labdash::widgets
