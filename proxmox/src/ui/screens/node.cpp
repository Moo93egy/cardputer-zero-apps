// A node: status, shell, services, updates, logs, power.
#include <algorithm>
#include <cctype>

#include "pve/format.h"
#include "ui/app.h"
#include "ui/form.h"
#include "ui/list_screen.h"

namespace proxzero::ui {
namespace {

class NodeScreen : public Screen {
 public:
  NodeScreen(App& app, std::string node)
      : Screen(app), header_(root_, app.fonts, "Node " + node), actions_(root_, app.fonts, 184, 20, 134, 150, 19), node_(std::move(node)) {
    header_.set_hint("Enter: open");
    cpu_ = std::make_unique<Meter>(root_, app.fonts, 6, 20, 172, "CPU");
    mem_ = std::make_unique<Meter>(root_, app.fonts, 6, 43, 172, "Memory");
    swap_ = std::make_unique<Meter>(root_, app.fonts, 6, 66, 172, "Swap");
    root_fs_ = std::make_unique<Meter>(root_, app.fonts, 6, 89, 172, "Root disk");
    info_ = make_label(root_, app.fonts.small, color::kDim, "Loading...");
    lv_obj_set_pos(info_, 6, 111);
    lv_obj_set_size(info_, 174, 58);
    lv_label_set_long_mode(info_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_t* sep = lv_obj_create(root_);
    lv_obj_remove_style_all(sep);
    lv_obj_set_size(sep, 1, 146);
    lv_obj_set_pos(sep, 181, 22);
    lv_obj_set_style_bg_color(sep, lv_color_hex(0x2A323D), 0);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
    const char* labels[] = {"Shell", "Graphs", "Task history", "Services", "Updates", "System log", "Storage", "Guests on node",
                            "Reboot", "Shut down"};
    std::vector<ListView::Row> rows;
    for (const char* l : labels) rows.push_back({l, "", false, 0, 0});
    actions_.set_rows(std::move(rows));
  }

  void on_show() override { next_ = 0; }

  void tick(uint32_t now) override {
    if (loading_ || static_cast<int32_t>(now - next_) < 0) return;
    loading_ = true;
    next_ = now + static_cast<uint32_t>(std::max(app_.config.refresh_s, 3)) * 1000;
    auto c = app_.client;
    const std::string node = node_;
    app_.poll->run(alive_, [c, node] { return c->node_status(node); }, [this](pve::Result<pve::NodeStatus> r) {
      loading_ = false;
      if (!r.ok()) {
        lv_label_set_text(info_, ("Not reachable: " + r.error.message).c_str());
        return;
      }
      const auto& s = r.value;
      cpu_->set(s.cpu, fmt::percent(s.cpu, 0) + " of " + std::to_string(s.cpus) + " CPU");
      mem_->set(s.mem_total > 0 ? s.mem_used / s.mem_total : 0, fmt::bytes(s.mem_used) + " / " + fmt::bytes(s.mem_total));
      swap_->set(s.swap_total > 0 ? s.swap_used / s.swap_total : 0, s.swap_total > 0 ? fmt::bytes(s.swap_used) + " / " + fmt::bytes(s.swap_total) : "none");
      root_fs_->set(s.root_total > 0 ? s.root_used / s.root_total : 0, fmt::bytes(s.root_used) + " / " + fmt::bytes(s.root_total));
      char load[64];
      std::snprintf(load, sizeof(load), "Load %.2f %.2f %.2f  IO wait %.0f%%", s.loadavg[0], s.loadavg[1], s.loadavg[2], s.iowait * 100);
      std::string pve = s.pve_version;
      if (pve.rfind("pve-manager/", 0) == 0) pve = pve.substr(12, pve.find('/', 12) - 12);
      const std::string text = std::string(load) + "\nUp " + fmt::duration(s.uptime) + "  PVE " + pve + "\nKernel " + s.kernel +
                               (s.boot_mode.empty() ? "" : "  " + s.boot_mode) + "\n" + s.cpu_model;
      lv_label_set_text(info_, text.c_str());
    });
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key != Key::Enter) return actions_.handle_key(k);
    auto c = app_.client;
    const std::string node = node_;
    switch (actions_.selected()) {
      case 0: app_.nav->push(make_terminal_screen(app_, "nodes/" + node, node + " shell")); break;
      case 1: app_.nav->push(make_graph_screen(app_, "nodes/" + node, "Node " + node, true)); break;
      case 2: app_.nav->push(make_tasks_screen(app_, node, 0, "Tasks on " + node)); break;
      case 3: app_.nav->push(make_services_screen(app_, node)); break;
      case 4: app_.nav->push(make_updates_screen(app_, node)); break;
      case 5: app_.nav->push(make_log_screen(app_, node)); break;
      case 6: {
        std::vector<std::string> names;
        for (const auto& r : app_.resources) if (r.type == "storage" && r.node == node) names.push_back(r.storage);
        std::sort(names.begin(), names.end());
        if (names.empty()) break;
        app_.pick("Storage on " + node, names, [this, names, node](int i) {
          app_.nav->push(make_storage_screen(app_, node, names[static_cast<size_t>(i)]));
        });
        break;
      }
      case 7: {
        std::vector<pve::Resource> gs;
        for (const auto& r : app_.resources) if (r.is_guest() && r.node == node) gs.push_back(r);
        std::sort(gs.begin(), gs.end(), [](const pve::Resource& a, const pve::Resource& b) { return a.vmid < b.vmid; });
        std::vector<std::string> names;
        for (const auto& g : gs) names.push_back(std::string(g.running() ? "\xE2\x97\x8F " : "\xE2\x97\x8B ") + g.kind_short() + " " + guest_label(g));
        if (names.empty()) {
          app_.info("No guests on " + node);
          break;
        }
        app_.pick("Guests on " + node, names, [this, gs](int i) { app_.nav->push(make_guest_screen(app_, gs[static_cast<size_t>(i)])); });
        break;
      }
      case 8:
        app_.run_task("Reboot " + node, [c, node] { return c->node_power(node, "reboot"); },
                      "Reboot node " + node + "? Its guests stop or migrate (HA) first.", true);
        break;
      case 9:
        app_.run_task("Shut down " + node, [c, node] { return c->node_power(node, "shutdown"); },
                      "Shut down node " + node + "? You need physical or IPMI access to turn it on again.", true);
        break;
      default: break;
    }
    return true;
  }

 private:
  Header header_;
  ListView actions_;
  std::string node_;
  std::unique_ptr<Meter> cpu_, mem_, swap_, root_fs_;
  lv_obj_t* info_;
  uint32_t next_ = 0;
  bool loading_ = false;
};

class ServicesScreen : public ListScreen {
 public:
  ServicesScreen(App& app, std::string node) : ListScreen(app, "Services on " + node, "Enter: start/stop/restart"), node_(std::move(node)) {}
  void load() override {
    auto c = app_.client;
    const std::string node = node_;
    app_.api->run(alive_, [c, node] { return c->services(node); }, [this](pve::Result<std::vector<pve::Service>> r) {
      if (!r.ok()) {
        list_.set_empty_text(r.error.message);
        return;
      }
      services_ = r.value;
      std::vector<ListView::Row> rows;
      for (const auto& s : services_) {
        ListView::Row row;
        row.text = s.name;
        row.right = s.unit_state == "masked" ? "masked" : s.state;
        row.dot = s.state == "running" ? color::kGood : color::kStopped;
        row.dim = s.state != "running";
        rows.push_back(row);
      }
      list_.set_rows(std::move(rows), true);
      list_.set_empty_text("No services");
    });
  }
  void open(int i) override {
    const pve::Service s = services_[static_cast<size_t>(i)];
    const std::vector<std::string> acts = {"start", "stop", "restart", "reload"};
    app_.pick(s.name + " (" + s.state + ")", {"Start", "Stop", "Restart", "Reload"}, [this, s, acts](int a) {
      auto c = app_.client;
      const std::string node = node_, svc = s.name, act = acts[static_cast<size_t>(a)];
      const bool risky = (svc == "pveproxy" || svc == "pvedaemon" || svc == "pve-cluster" || svc == "corosync" || svc == "sshd") && act == "stop";
      app_.run_task(act + " " + svc, [c, node, svc, act] { return c->service_action(node, svc, act); },
                    risky ? "Stop " + svc + "? You may lose access to the node." : "", risky);
    });
  }

 private:
  std::string node_;
  std::vector<pve::Service> services_;
};

class UpdatesScreen : public ListScreen {
 public:
  UpdatesScreen(App& app, std::string node) : ListScreen(app, "Updates on " + node, "U: refresh list  Enter: details"), node_(std::move(node)) {}
  void load() override {
    auto c = app_.client;
    const std::string node = node_;
    app_.api->run(alive_, [c, node] { return c->updates(node); }, [this](pve::Result<std::vector<pve::Update>> r) {
      if (!r.ok()) {
        list_.set_empty_text(r.error.message);
        return;
      }
      updates_ = r.value;
      std::vector<ListView::Row> rows;
      for (const auto& u : updates_) rows.push_back({u.package, u.version, false, 0, 0});
      list_.set_rows(std::move(rows), true);
      list_.set_empty_text("No updates. U: refresh the package list");
      header_.set_title(std::to_string(updates_.size()) + " updates on " + node_);
    });
  }
  void open(int i) override {
    const auto& u = updates_[static_cast<size_t>(i)];
    app_.show_text(u.package, {u.title, "Installed: " + u.old_version, "New: " + u.version, "",
                               "Install updates from the node shell:", "apt update && apt dist-upgrade"}, false);
  }
  bool key(char c) override {
    if (c != 'u') return false;
    auto cl = app_.client;
    const std::string node = node_;
    app_.run_task("Package list refresh", [cl, node] { return cl->refresh_updates(node); });
    return true;
  }

 private:
  std::string node_;
  std::vector<pve::Update> updates_;
};

class LogScreen : public ListScreen {
 public:
  LogScreen(App& app, std::string node)
      : ListScreen(app, node.empty() ? "Cluster log" : "System log " + node, "R: refresh  Enter: full line", 14, true), node_(std::move(node)) {}
  void load() override {
    auto c = app_.client;
    const std::string node = node_;
    app_.api->run(alive_, [c, node] { return node.empty() ? c->cluster_log(100) : c->syslog(node, 200); },
                  [this](pve::Result<std::vector<std::string>> r) {
                    if (!r.ok()) {
                      list_.set_empty_text(r.error.message);
                      return;
                    }
                    lines_ = r.value;
                    std::vector<ListView::Row> rows;
                    for (const auto& l : lines_) rows.push_back({l, "", false, 0, 0});
                    list_.set_rows(std::move(rows));
                    list_.set_empty_text("Empty");
                    // The newest line last for the syslog, first for the cluster log.
                    if (!node_.empty()) list_.select(list_.size() - 1);
                  });
  }
  void open(int i) override { app_.show_text("Log line", {lines_[static_cast<size_t>(i)]}, false); }

 private:
  std::string node_;
  std::vector<std::string> lines_;
};

}  // namespace

std::unique_ptr<Screen> make_node_screen(App& app, const std::string& node) { return std::make_unique<NodeScreen>(app, node); }
std::unique_ptr<Screen> make_services_screen(App& app, const std::string& node) { return std::make_unique<ServicesScreen>(app, node); }
std::unique_ptr<Screen> make_updates_screen(App& app, const std::string& node) { return std::make_unique<UpdatesScreen>(app, node); }
std::unique_ptr<Screen> make_log_screen(App& app, const std::string& node) { return std::make_unique<LogScreen>(app, node); }

}  // namespace proxzero::ui
