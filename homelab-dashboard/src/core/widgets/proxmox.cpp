// Proxmox VE. Uses an API token: "token_id" (user@realm!name) and "token_secret".
#include <algorithm>

#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

class Proxmox : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    HttpRequest r = req("GET", "/api2/json/cluster/resources");
    r.headers.push_back({"Authorization", "PVEAPIToken=" + cfg_.str("token_id") + "=" + cfg_.str("token_secret")});
    json j;
    std::string err;
    if (!parse_json(http.request(r), j, err)) return error_state(err);

    const std::string only_node = cfg_.str("node");
    std::vector<Line> nodes, guests, storage;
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
        if (online) ++nodes_up;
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
    s.health = h;
    s.metric = maxcpu > 0 ? cpu * 100 / maxcpu : NAN;
    s.value = "CPU " + fmt::percent(s.metric, 0);
    s.caption = std::to_string(running) + "/" + std::to_string(guests_n) + " guests · RAM " +
                fmt::percent(maxmem > 0 ? mem * 100 / maxmem : 0, 0);
    if (nodes_up < nodes_n) s.caption = std::to_string(nodes_n - nodes_up) + " node(s) offline";
    s.lines = nodes;
    s.lines.insert(s.lines.end(), guests.begin(), guests.end());
    s.lines.insert(s.lines.end(), storage.begin(), storage.end());
    return s;
  }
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
