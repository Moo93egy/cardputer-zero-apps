// The datacenter view: Summary, Guests, Nodes, Storage, Tasks tabs.
#include <algorithm>
#include <cctype>
#include <map>

#include "pve/format.h"
#include "ui/app.h"
#include "ui/form.h"

namespace proxzero::ui {
namespace {

enum Tab { kSummary, kGuests, kNodes, kStorage, kTasks, kTabCount };
const char* kTabNames[kTabCount] = {"Summary", "Guests", "Nodes", "Storage", "Tasks"};
const char* kFilters[] = {"All", "VMs", "CTs", "Running", "Stopped"};

class HomeScreen : public Screen {
 public:
  explicit HomeScreen(App& app)
      : Screen(app),
        header_(root_, app.fonts, app.client ? app.client->server().display_name() : "Proxmox"),
        list_(root_, app.fonts, 2, 37, 316, 133, 19) {
    // Tab bar
    int x = 3;
    for (int i = 0; i < kTabCount; ++i) {
      lv_obj_t* t = lv_obj_create(root_);
      lv_obj_remove_style_all(t);
      lv_obj_set_pos(t, x, 19);
      lv_obj_set_size(t, i == kSummary ? 64 : (i == kStorage ? 62 : 58), 16);
      lv_obj_set_style_radius(t, 3, 0);
      lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
      lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_t* l = make_label(t, app.fonts.small, color::kText, kTabNames[i]);
      lv_obj_center(l);
      tabs_.push_back({t, l});
      x += lv_obj_get_style_width(t, LV_PART_MAIN) + 2;
    }

    // Summary page
    summary_ = lv_obj_create(root_);
    lv_obj_remove_style_all(summary_);
    lv_obj_set_pos(summary_, 0, 37);
    lv_obj_set_size(summary_, 320, 133);
    lv_obj_remove_flag(summary_, LV_OBJ_FLAG_SCROLLABLE);
    line1_ = make_label(summary_, app.fonts.bold, color::kText, "Loading...");
    lv_obj_set_pos(line1_, 8, 2);
    lv_obj_set_width(line1_, 304);
    lv_label_set_long_mode(line1_, LV_LABEL_LONG_MODE_DOTS);
    cpu_ = std::make_unique<Meter>(summary_, app.fonts, 8, 22, 304, "CPU");
    mem_ = std::make_unique<Meter>(summary_, app.fonts, 8, 46, 304, "Memory");
    disk_ = std::make_unique<Meter>(summary_, app.fonts, 8, 70, 304, "Storage");
    line2_ = make_label(summary_, app.fonts.small, color::kText, "");
    lv_obj_set_pos(line2_, 8, 95);
    line3_ = make_label(summary_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(line3_, 8, 112);
    lv_obj_set_width(line3_, 304);
    lv_label_set_long_mode(line3_, LV_LABEL_LONG_MODE_DOTS);
    show_tab(kSummary);
  }

  void on_show() override {
    // Coming back from a guest or node page: refresh at once.
    next_refresh_ = 0;
    fill();
  }

  void tick(uint32_t now) override {
    if (app_.tasks->generation() != seen_gen_) {
      seen_gen_ = app_.tasks->generation();
      next_refresh_ = 0;
    }
    if (static_cast<int32_t>(now - next_refresh_) >= 0 && !loading_) refresh(now);
    // Clock
    if (now - clock_at_ > 1000) {
      clock_at_ = now;
      const time_t t = std::time(nullptr);
      std::tm tm{};
      localtime_r(&t, &tm);
      char buf[16];
      std::strftime(buf, sizeof(buf), app_.config.clock_24h ? "%H:%M" : "%I:%M%p", &tm);
      std::string hint = std::string("\xE2\x97\x80\xE2\x96\xB6 tabs  ") + buf;  // ◀▶
      if (app_.tasks->running() > 0) hint = std::to_string(app_.tasks->running()) + " task(s)  " + hint;
      header_.set_hint(hint);
    }
  }

  void refresh(uint32_t now) {
    loading_ = true;
    next_refresh_ = now + static_cast<uint32_t>(app_.config.refresh_s) * 1000;
    auto c = app_.client;
    if (!c) return;
    const bool want_tasks = tab_ == kTasks || tab_ == kSummary;
    const bool want_cluster = tab_ == kSummary && (cluster_at_ == 0 || now - cluster_at_ > 15000);
    struct Out {
      pve::Result<std::vector<pve::Resource>> res;
      pve::Result<std::vector<pve::Task>> tasks;
      pve::Result<pve::ClusterInfo> cluster;
      bool want_tasks, want_cluster;
    };
    app_.poll->run(
        alive_,
        [c, want_tasks, want_cluster] {
          Out o;
          o.want_tasks = want_tasks;
          o.want_cluster = want_cluster;
          o.res = c->resources();
          if (o.res.ok() && want_tasks) o.tasks = c->tasks("", 0, 200);
          if (o.res.ok() && want_cluster) o.cluster = c->cluster_status();
          return o;
        },
        [this, now](Out o) {
          loading_ = false;
          if (!o.res.ok()) {
            if (o.res.error.kind == pve::ErrorKind::Auth) {
              app_.toast->show("Signed out: " + o.res.error.message, Toast::Kind::Error, 4000);
              if (app_.client) app_.client->forget_session();
              app_.remember_session();
              app_.disconnect();
              return;
            }
            if (!errored_) app_.error(o.res.error);
            errored_ = true;
            return;
          }
          errored_ = false;
          app_.resources = std::move(o.res.value);
          app_.resources_at = now;
          if (o.want_tasks && o.tasks.ok()) tasks_ = std::move(o.tasks.value);
          if (o.want_cluster && o.cluster.ok()) {
            cluster_ = o.cluster.value;
            cluster_at_ = now;
          }
          fill();
        });
  }

  void show_tab(int t) {
    tab_ = t;
    for (int i = 0; i < kTabCount; ++i) {
      const bool on = i == t;
      lv_obj_set_style_bg_color(tabs_[static_cast<size_t>(i)].box, lv_color_hex(on ? color::kAccent2 : color::kPanel), 0);
      lv_obj_set_style_text_color(tabs_[static_cast<size_t>(i)].label, lv_color_hex(on ? 0xFFFFFF : color::kDim), 0);
    }
    if (t == kSummary) {
      lv_obj_remove_flag(summary_, LV_OBJ_FLAG_HIDDEN);
      list_.set_visible(false);
    } else {
      lv_obj_add_flag(summary_, LV_OBJ_FLAG_HIDDEN);
      list_.set_visible(true);
    }
    fill(true);
  }

  void fill(bool reset = false) {
    const auto& res = app_.resources;
    if (tab_ == kSummary) {
      fill_summary();
      return;
    }
    std::vector<ListView::Row> rows;
    keys_.clear();
    if (tab_ == kGuests) {
      std::vector<const pve::Resource*> g;
      for (const auto& r : res) {
        if (!r.is_guest()) continue;
        if (r.is_template && !app_.config.show_templates) continue;
        if (filter_ == 1 && r.type != "qemu") continue;
        if (filter_ == 2 && r.type != "lxc") continue;
        if (filter_ == 3 && !r.running()) continue;
        if (filter_ == 4 && r.running()) continue;
        g.push_back(&r);
      }
      std::sort(g.begin(), g.end(), [](const pve::Resource* a, const pve::Resource* b) { return a->vmid < b->vmid; });
      for (const auto* r : g) {
        ListView::Row row;
        row.text = guest_label(*r);
        row.dot = status_color(r->status, r->is_template, r->lock);
        if (r->is_template) row.right = std::string(r->kind_short()) + " template";
        else if (r->running())
          row.right = std::string(r->kind_short()) + "  " + fmt::percent(r->cpu, 0) + "  " + fmt::bytes(r->mem);
        else row.right = std::string(r->kind_short()) + "  " + r->status;
        if (!r->lock.empty()) row.right = r->lock + "  " + row.right;
        row.dim = !r->running();
        rows.push_back(row);
        keys_.push_back(r->id);
      }
      list_.set_empty_text(res.empty() ? "Loading..." : "No guests here");
    } else if (tab_ == kNodes) {
      for (const auto& r : res) {
        if (r.type != "node") continue;
        ListView::Row row;
        row.text = r.node;
        row.dot = status_color(r.status);
        if (r.status == "online") {
          row.right = "CPU " + fmt::percent(r.cpu, 0) + "  RAM " + fmt::percent(r.maxmem > 0 ? r.mem / r.maxmem : 0, 0) +
                      "  up " + fmt::duration(r.uptime);
        } else {
          row.right = r.status;
          row.dim = true;
        }
        rows.push_back(row);
        keys_.push_back(r.node);
      }
      std::vector<size_t> order(rows.size());
      list_.set_empty_text(res.empty() ? "Loading..." : "No nodes");
    } else if (tab_ == kStorage) {
      std::vector<const pve::Resource*> st;
      std::map<std::string, bool> shared_seen;
      for (const auto& r : res) {
        if (r.type != "storage") continue;
        // A shared storage shows once.
        if (r.shared) {
          if (shared_seen[r.storage]) continue;
          shared_seen[r.storage] = true;
        }
        st.push_back(&r);
      }
      std::sort(st.begin(), st.end(), [](const pve::Resource* a, const pve::Resource* b) {
        return a->storage != b->storage ? a->storage < b->storage : a->node < b->node;
      });
      for (const auto* r : st) {
        ListView::Row row;
        row.text = r->storage + (r->shared ? " (shared)" : " @" + r->node);
        row.dot = status_color(r->status);
        row.right = r->maxdisk > 0 ? fmt::percent(r->disk / r->maxdisk, 0) + " of " + fmt::bytes(r->maxdisk) : r->status;
        row.dim = r->status != "available";
        rows.push_back(row);
        keys_.push_back(r->node + "\n" + r->storage);
      }
      list_.set_empty_text(res.empty() ? "Loading..." : "No storage");
    } else if (tab_ == kTasks) {
      for (const auto& t : tasks_) {
        ListView::Row row;
        row.text = pve::task_title(t);
        row.dot = t.running() ? color::kInfo : t.failed() ? color::kBad : (t.status == "OK" ? color::kGood : color::kWarn);
        row.right = t.node + "  " + fmt::when(static_cast<time_t>(t.start), app_.config.clock_24h);
        rows.push_back(row);
        keys_.push_back(t.upid);
      }
      list_.set_empty_text(tasks_.empty() && res.empty() ? "Loading..." : "No recent tasks");
    }
    list_.set_rows(std::move(rows), !reset);
  }

  void fill_summary() {
    const auto& res = app_.resources;
    if (res.empty()) return;
    int nodes = 0, online = 0, vms = 0, vms_run = 0, cts = 0, cts_run = 0;
    double cpu = 0, maxcpu = 0, mem = 0, maxmem = 0, disk = 0, maxdisk = 0;
    std::map<std::string, bool> shared_seen;
    for (const auto& r : res) {
      if (r.type == "node") {
        ++nodes;
        if (r.status == "online") {
          ++online;
          cpu += r.cpu * r.maxcpu;
          maxcpu += r.maxcpu;
          mem += r.mem;
          maxmem += r.maxmem;
        }
      } else if (r.type == "qemu" && !r.is_template) {
        ++vms;
        vms_run += r.running();
      } else if (r.type == "lxc" && !r.is_template) {
        ++cts;
        cts_run += r.running();
      } else if (r.type == "storage" && r.status == "available") {
        if (r.shared) {
          if (shared_seen[r.storage]) continue;
          shared_seen[r.storage] = true;
        }
        disk += r.disk;
        maxdisk += r.maxdisk;
      }
    }
    std::string name = cluster_.name;
    if (name.empty()) name = nodes == 1 ? "Node" : "Datacenter";
    std::string l1 = name + "   " + std::to_string(online) + "/" + std::to_string(nodes) + " nodes online";
    if (cluster_.is_cluster) l1 += cluster_.quorate ? "   quorate" : "   NO QUORUM";
    lv_label_set_text(line1_, l1.c_str());
    lv_obj_set_style_text_color(line1_, lv_color_hex(online < nodes || (cluster_.is_cluster && !cluster_.quorate) ? color::kWarn : color::kText), 0);
    cpu_->set(maxcpu > 0 ? cpu / maxcpu : 0, fmt::percent(maxcpu > 0 ? cpu / maxcpu : 0, 0) + " of " + std::to_string(static_cast<int>(maxcpu)) + " CPUs");
    mem_->set(maxmem > 0 ? mem / maxmem : 0, fmt::bytes(mem) + " / " + fmt::bytes(maxmem));
    disk_->set(maxdisk > 0 ? disk / maxdisk : 0, fmt::bytes(disk) + " / " + fmt::bytes(maxdisk));
    const std::string l2 = "VMs " + std::to_string(vms_run) + "/" + std::to_string(vms) + " running     Containers " +
                           std::to_string(cts_run) + "/" + std::to_string(cts) + " running";
    lv_label_set_text(line2_, l2.c_str());
    int running = 0, failed = 0;
    const long long day_ago = static_cast<long long>(std::time(nullptr)) - 86400;
    for (const auto& t : tasks_) {
      if (t.running()) ++running;
      else if (t.failed() && t.start > day_ago) ++failed;
    }
    std::string l3 = "Tasks: " + std::to_string(running) + " running, " + std::to_string(failed) + " failed in 24 h";
    l3 += "    L: cluster log";
    lv_label_set_text(line3_, l3.c_str());
    lv_obj_set_style_text_color(line3_, lv_color_hex(failed ? color::kWarn : color::kDim), 0);
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.confirm("Sign out of " + (app_.client ? app_.client->server().display_name() : std::string("server")) + "?",
                   "Back to the server list.", [this] { app_.disconnect(); });
      return true;
    }
    if (k.key == Key::Left || k.key == Key::Right) {
      show_tab((tab_ + (k.key == Key::Right ? 1 : kTabCount - 1)) % kTabCount);
      next_refresh_ = 0;
      return true;
    }
    if (k.key == Key::Tab && tab_ == kGuests) {
      filter_ = (filter_ + 1) % 5;
      app_.info(std::string("Showing: ") + kFilters[filter_]);
      fill(true);
      return true;
    }
    if (k.key == Key::Char) {
      const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch)));
      if (c >= '1' && c <= '5') {
        show_tab(c - '1');
        next_refresh_ = 0;
        return true;
      }
      if (c == 'r') {
        next_refresh_ = 0;
        app_.info("Refreshing");
        return true;
      }
      if (c == 'l') {
        app_.nav->push(make_log_screen(app_, ""));
        return true;
      }
      if (c == 's') {
        app_.nav->push(make_settings_screen(app_));
        return true;
      }
      if (c == 'g') {
        show_tab(kGuests);
        return true;
      }
    }
    if (k.key == Key::Enter && tab_ != kSummary) {
      const int sel = list_.selected();
      if (sel < 0 || sel >= static_cast<int>(keys_.size())) return true;
      const std::string key = keys_[static_cast<size_t>(sel)];
      if (tab_ == kGuests) {
        for (const auto& r : app_.resources) {
          if (r.id == key) {
            app_.nav->push(make_guest_screen(app_, r));
            break;
          }
        }
      } else if (tab_ == kNodes) {
        app_.nav->push(make_node_screen(app_, key));
      } else if (tab_ == kStorage) {
        const auto nl = key.find('\n');
        app_.nav->push(make_storage_screen(app_, key.substr(0, nl), key.substr(nl + 1)));
      } else if (tab_ == kTasks) {
        for (const auto& t : tasks_) {
          if (t.upid == key) {
            app_.nav->push(make_task_log_screen(app_, t));
            break;
          }
        }
      }
      return true;
    }
    if (k.key == Key::Enter && tab_ == kSummary) {
      show_tab(kGuests);
      return true;
    }
    if (tab_ != kSummary) return list_.handle_key(k);
    return false;
  }

 private:
  struct TabObj {
    lv_obj_t* box;
    lv_obj_t* label;
  };
  Header header_;
  ListView list_;
  std::vector<TabObj> tabs_;
  lv_obj_t* summary_;
  lv_obj_t* line1_;
  lv_obj_t* line2_;
  lv_obj_t* line3_;
  std::unique_ptr<Meter> cpu_, mem_, disk_;
  int tab_ = kSummary;
  int filter_ = 0;
  std::vector<std::string> keys_;
  std::vector<pve::Task> tasks_;
  pve::ClusterInfo cluster_;
  uint32_t cluster_at_ = 0;
  uint32_t next_refresh_ = 0;
  uint32_t clock_at_ = 0;
  bool loading_ = false;
  bool errored_ = false;
  int seen_gen_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_home_screen(App& app) { return std::make_unique<HomeScreen>(app); }

}  // namespace proxzero::ui
