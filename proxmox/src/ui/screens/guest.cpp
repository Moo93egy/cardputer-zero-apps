// One VM or container: live status and every action.
#include <algorithm>
#include <cctype>

#include "pve/format.h"
#include "ui/app.h"
#include "ui/form.h"

namespace proxzero::ui {
namespace {

enum class Act {
  Start, Shutdown, Reboot, Stop, Reset, Pause, Resume, Hibernate, Console, Serial, Graphs, Snapshots, Backups, Tasks,
  Config, Migrate, Clone, Template, Destroy
};

struct Action {
  Act act;
  const char* label;
};

class GuestScreen : public Screen {
 public:
  GuestScreen(App& app, const pve::Resource& g)
      : Screen(app),
        header_(root_, app.fonts, std::string(g.kind_short()) + " " + guest_label(g)),
        actions_(root_, app.fonts, 184, 20, 134, 150, 19),
        res_(g) {
    header_.set_hint(g.node);
    status_ = make_label(root_, app.fonts.small, color::kText, "");
    lv_obj_set_pos(status_, 18, 21);
    lv_obj_set_width(status_, 162);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    dot_ = lv_obj_create(root_);
    lv_obj_remove_style_all(dot_);
    lv_obj_set_size(dot_, 8, 8);
    lv_obj_set_pos(dot_, 6, 26);
    lv_obj_set_style_radius(dot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(dot_, LV_OPA_COVER, 0);
    cpu_ = std::make_unique<Meter>(root_, app.fonts, 6, 38, 172, "CPU");
    mem_ = std::make_unique<Meter>(root_, app.fonts, 6, 61, 172, "Memory");
    disk_ = std::make_unique<Meter>(root_, app.fonts, 6, 84, 172, "Disk");
    net_ = make_label(root_, app.fonts.small, color::kText, "");
    lv_obj_set_pos(net_, 6, 106);
    lv_obj_set_width(net_, 174);
    lv_label_set_long_mode(net_, LV_LABEL_LONG_MODE_DOTS);
    io_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(io_, 6, 121);
    lv_obj_set_width(io_, 174);
    lv_label_set_long_mode(io_, LV_LABEL_LONG_MODE_DOTS);
    extra_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(extra_, 6, 136);
    lv_obj_set_width(extra_, 174);
    lv_obj_set_height(extra_, 32);
    lv_label_set_long_mode(extra_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_t* sep = lv_obj_create(root_);
    lv_obj_remove_style_all(sep);
    lv_obj_set_size(sep, 1, 146);
    lv_obj_set_pos(sep, 181, 22);
    lv_obj_set_style_bg_color(sep, lv_color_hex(0x2A323D), 0);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
    st_.status = g.status;
    st_.name = g.name;
    st_.is_template = g.is_template;
    st_.lock = g.lock;
    st_.maxmem = g.maxmem;
    st_.maxdisk = g.maxdisk;
    st_.cpus = static_cast<int>(g.maxcpu);
    show();
  }

  bool vm() const { return res_.type == "qemu"; }
  std::string path() const { return "nodes/" + res_.node + "/" + res_.type + "/" + std::to_string(res_.vmid); }

  void on_show() override { next_ = 0; }

  void tick(uint32_t now) override {
    if (app_.tasks->generation() != gen_) {
      gen_ = app_.tasks->generation();
      next_ = 0;
    }
    if (loading_ || static_cast<int32_t>(now - next_) < 0) return;
    loading_ = true;
    next_ = now + static_cast<uint32_t>(app_.config.refresh_s) * 1000;
    auto c = app_.client;
    const std::string node = res_.node, type = res_.type;
    const int vmid = res_.vmid;
    app_.poll->run(alive_, [c, node, type, vmid] { return c->guest_status(node, type, vmid); },
                   [this, now](pve::Result<pve::GuestStatus> r) {
                     loading_ = false;
                     if (!r.ok()) {
                       if (r.error.kind == pve::ErrorKind::Server && r.error.message.find("does not exist") != std::string::npos) {
                         // Migrated or destroyed: look it up again.
                         if (const pve::Resource* moved = app_.guest(res_.vmid); moved && moved->node != res_.node) {
                           res_ = *moved;
                           header_.set_hint(res_.node);
                           next_ = 0;
                           return;
                         }
                         lv_label_set_text(status_, "Gone (destroyed or moved)");
                         return;
                       }
                       if (!errored_) app_.error(r.error);
                       errored_ = true;
                       return;
                     }
                     errored_ = false;
                     const double dt = prev_at_ ? (now - prev_at_) / 1000.0 : 0;
                     if (dt > 0.5 && prev_.running() && r.value.running()) {
                       rate_in_ = std::max(0.0, (r.value.netin - prev_.netin) / dt);
                       rate_out_ = std::max(0.0, (r.value.netout - prev_.netout) / dt);
                       rate_rd_ = std::max(0.0, (r.value.diskread - prev_.diskread) / dt);
                       rate_wr_ = std::max(0.0, (r.value.diskwrite - prev_.diskwrite) / dt);
                       have_rates_ = true;
                     }
                     prev_ = r.value;
                     prev_at_ = now;
                     st_ = r.value;
                     show();
                   });
  }

  void show() {
    const bool run = st_.running();
    std::string s = st_.paused() ? "paused" : st_.status;
    if (run) s += " \xC2\xB7 up " + fmt::duration(st_.uptime);
    if (st_.is_template) s = "template";
    if (!st_.lock.empty()) s += " \xC2\xB7 lock: " + st_.lock;
    lv_label_set_text(status_, s.c_str());
    lv_obj_set_style_bg_color(dot_, lv_color_hex(status_color(st_.paused() ? "paused" : st_.status, st_.is_template, st_.lock)), 0);
    cpu_->set(run ? st_.cpu : 0, run ? fmt::percent(st_.cpu, 0) + " of " + std::to_string(st_.cpus) + " CPU" : std::to_string(st_.cpus) + " CPU");
    mem_->set(run && st_.maxmem > 0 ? st_.mem / st_.maxmem : 0,
              run ? fmt::bytes(st_.mem) + " / " + fmt::bytes(st_.maxmem) : fmt::bytes(st_.maxmem));
    if (!vm() && st_.maxdisk > 0 && run) disk_->set(st_.disk / st_.maxdisk, fmt::bytes(st_.disk) + " / " + fmt::bytes(st_.maxdisk));
    else disk_->set(0, fmt::bytes(st_.maxdisk));
    if (run && have_rates_) {
      lv_label_set_text(net_, ("Net \xE2\x86\x93 " + fmt::rate(rate_in_) + "  \xE2\x86\x91 " + fmt::rate(rate_out_)).c_str());
      lv_label_set_text(io_, ("Disk R " + fmt::rate(rate_rd_) + "  W " + fmt::rate(rate_wr_)).c_str());
    } else if (run) {
      lv_label_set_text(net_, ("Net in " + fmt::bytes(st_.netin) + "  out " + fmt::bytes(st_.netout)).c_str());
      lv_label_set_text(io_, "");
    } else {
      lv_label_set_text(net_, "");
      lv_label_set_text(io_, "");
    }
    std::string ex;
    if (!st_.ha_state.empty()) ex += "HA: " + st_.ha_state + "  ";
    std::string tags = st_.tags.empty() ? res_.tags : st_.tags;
    std::replace(tags.begin(), tags.end(), ';', ' ');
    if (!tags.empty()) ex += "Tags: " + tags;
    lv_label_set_text(extra_, ex.c_str());
    build_actions();
  }

  void build_actions() {
    std::vector<Action> a;
    const bool run = st_.running();
    if (st_.is_template) {
      a = {{Act::Clone, "Clone"}, {Act::Config, "Hardware / config"}, {Act::Backups, "Backups"}, {Act::Tasks, "Task history"},
           {Act::Destroy, "Destroy"}};
    } else if (run && st_.paused()) {
      a = {{Act::Resume, "Resume"}, {Act::Stop, "Stop"}};
    } else if (run) {
      a = {{Act::Shutdown, "Shutdown"}, {Act::Reboot, "Reboot"}, {Act::Stop, "Stop"}};
      if (vm()) a.push_back({Act::Reset, "Reset"});
      a.push_back({Act::Pause, vm() ? "Pause" : "Suspend"});
      if (vm()) a.push_back({Act::Hibernate, "Hibernate"});
    } else {
      a = {{Act::Start, "Start"}};
    }
    if (!st_.is_template) {
      if (run) {
        a.push_back({Act::Console, vm() ? "Console (screen)" : "Console"});
        if (vm()) a.push_back({Act::Serial, "Serial console"});
      }
      for (Action x : std::initializer_list<Action>{{Act::Graphs, "Graphs"}, {Act::Snapshots, "Snapshots"},
                                                    {Act::Backups, "Backups"}, {Act::Tasks, "Task history"},
                                                    {Act::Config, "Hardware / config"}, {Act::Migrate, "Migrate"},
                                                    {Act::Clone, "Clone"}}) {
        a.push_back(x);
      }
      if (!run) {
        a.push_back({Act::Template, "Convert to template"});
        a.push_back({Act::Destroy, "Destroy"});
      }
    }
    // Keep the selection on the same action when the list changes.
    Act keep = Act::Start;
    bool had = false;
    if (actions_.selected() >= 0 && actions_.selected() < static_cast<int>(acts_.size())) {
      keep = acts_[static_cast<size_t>(actions_.selected())].act;
      had = true;
    }
    acts_ = a;
    std::vector<ListView::Row> rows;
    int sel = 0;
    for (size_t i = 0; i < a.size(); ++i) {
      ListView::Row r;
      r.text = a[i].label;
      if (a[i].act == Act::Stop || a[i].act == Act::Reset || a[i].act == Act::Destroy) r.right_color = color::kBad;
      rows.push_back(r);
      if (had && a[i].act == keep) sel = static_cast<int>(i);
    }
    actions_.set_rows(std::move(rows));
    actions_.select(sel);
  }

  void power(const std::string& action, const std::string& label, const std::string& question, pve::Params extra = {}) {
    auto c = app_.client;
    const std::string node = res_.node, type = res_.type;
    const int vmid = res_.vmid;
    app_.run_task(label + " " + std::to_string(vmid),
                  [c, node, type, vmid, action, extra] { return c->guest_action(node, type, vmid, action, extra); },
                  question);
  }

  void run(Act act) {
    const std::string name = std::string(res_.kind_short()) + " " + guest_label(res_);
    auto c = app_.client;
    const std::string node = res_.node, type = res_.type;
    const int vmid = res_.vmid;
    switch (act) {
      case Act::Start: power("start", "Start", ""); break;
      case Act::Shutdown: power("shutdown", "Shutdown", "Shut down " + name + "?"); break;
      case Act::Reboot: power("reboot", "Reboot", "Reboot " + name + "?"); break;
      case Act::Stop:
        app_.run_task("Stop " + std::to_string(vmid), [c, node, type, vmid] { return c->guest_action(node, type, vmid, "stop"); },
                      "Stop " + name + " now? Like pulling the power plug.", true);
        break;
      case Act::Reset:
        app_.run_task("Reset " + std::to_string(vmid), [c, node, type, vmid] { return c->guest_action(node, type, vmid, "reset"); },
                      "Hard reset " + name + "?", true);
        break;
      case Act::Pause: power("suspend", vm() ? "Pause" : "Suspend", (vm() ? "Pause " : "Suspend ") + name + "?"); break;
      case Act::Resume: power("resume", "Resume", ""); break;
      case Act::Hibernate:
        power("suspend", "Hibernate", "Hibernate " + name + "? Its RAM is saved to disk and it stops.", {{"todisk", "1"}});
        break;
      case Act::Console:
        if (vm()) app_.nav->push(make_vnc_screen(app_, path(), name));
        else app_.nav->push(make_terminal_screen(app_, path(), name));
        break;
      case Act::Serial: app_.nav->push(make_terminal_screen(app_, path(), name + " serial")); break;
      case Act::Graphs: app_.nav->push(make_graph_screen(app_, path(), name, false)); break;
      case Act::Snapshots: app_.nav->push(make_snapshots_screen(app_, res_)); break;
      case Act::Backups: app_.nav->push(make_backups_screen(app_, res_)); break;
      case Act::Tasks: app_.nav->push(make_tasks_screen(app_, res_.node, vmid, "Tasks of " + std::to_string(vmid))); break;
      case Act::Config: app_.nav->push(make_config_screen(app_, res_)); break;
      case Act::Migrate: migrate(); break;
      case Act::Clone: clone(); break;
      case Act::Template:
        app_.run_task("Template " + std::to_string(vmid), [c, node, type, vmid] { return c->set_template(node, type, vmid); },
                      "Convert " + name + " to a template? This cannot be undone.", true);
        break;
      case Act::Destroy: destroy(); break;
    }
  }

  void migrate() {
    std::vector<std::string> targets;
    for (const auto& n : app_.nodes(true)) if (n != res_.node) targets.push_back(n);
    if (targets.empty()) {
      app_.info("No other online node to migrate to");
      return;
    }
    const bool run = st_.running();
    std::vector<Field> f = {note_field(std::string(res_.kind_short()) + " " + guest_label(res_) + " is on " + res_.node),
                            choice_field("target", "Target node", targets, 0),
                            toggle_field("online", vm() ? "Online (live)" : "Restart mode", run,
                                         vm() ? "Keep the VM running while it moves" : "Stop, move and start the container"),
                            button_field("go", "Migrate")};
    auto c = app_.client;
    const std::string node = res_.node, type = res_.type;
    const int vmid = res_.vmid;
    app_.nav->push(std::make_unique<FormScreen>(app_, "Migrate", std::move(f), [this, c, node, type, vmid](FormScreen& fs, const std::string&) {
      const std::string target = fs.choice_text("target");
      const bool online = fs.on("online");
      app_.nav->pop();
      app_.run_task("Migrate " + std::to_string(vmid) + " to " + target,
                    [c, node, type, vmid, target, online] { return c->migrate(node, type, vmid, target, online); });
    }));
  }

  void clone() {
    auto c = app_.client;
    const std::string node = res_.node, type = res_.type, name = res_.name;
    const int vmid = res_.vmid;
    app_.api->run(alive_, [c] { return c->next_free_id(); }, [this, c, node, type, name, vmid](pve::Result<int> id) {
      std::vector<Field> f = {note_field("Clone " + std::to_string(vmid) + " " + name),
                              text_field("newid", "New ID", id.ok() ? std::to_string(id.value) : ""),
                              text_field("name", "Name", name + "-clone"),
                              choice_field("mode", "Mode", {"Full clone", "Linked clone"}, st_.is_template ? 1 : 0,
                                           "Linked clones need a template and share its disks"),
                              button_field("go", "Clone")};
      f[1].digits_only = true;
      app_.nav->push(std::make_unique<FormScreen>(app_, "Clone", std::move(f), [this, c, node, type, vmid](FormScreen& fs, const std::string&) {
        const int newid = std::atoi(fs.value("newid").c_str());
        if (newid < 100) {
          fs.set_status("Enter an ID of 100 or more", true);
          return;
        }
        const std::string nm = fs.value("name");
        const bool full = fs.choice("mode") == 0;
        app_.nav->pop();
        app_.run_task("Clone " + std::to_string(vmid) + " to " + std::to_string(newid),
                      [c, node, type, vmid, newid, nm, full] { return c->clone(node, type, vmid, newid, nm, full); });
      }));
    });
  }

  void destroy() {
    const std::string id = std::to_string(res_.vmid);
    std::vector<Field> f = {note_field("Deletes " + std::string(res_.kind_short()) + " " + guest_label(res_) + " and its disks!"),
                            text_field("confirm", "Type " + id, "", "Type the ID to confirm"),
                            toggle_field("purge", "Purge", true, "Also remove it from backup jobs, HA and replication"),
                            button_field("go", "Destroy")};
    f[1].digits_only = true;
    auto c = app_.client;
    const std::string node = res_.node, type = res_.type;
    const int vmid = res_.vmid;
    app_.nav->push(std::make_unique<FormScreen>(app_, "Destroy " + id, std::move(f), [this, c, node, type, vmid, id](FormScreen& fs, const std::string&) {
      if (fs.value("confirm") != id) {
        fs.set_status("Type " + id + " to confirm", true);
        return;
      }
      const bool purge = fs.on("purge");
      app_.nav->pop();
      app_.nav->pop();  // this guest page goes too
      app_.run_task("Destroy " + id, [c, node, type, vmid, purge] { return c->destroy(node, type, vmid, purge); });
    }));
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter) {
      const int i = actions_.selected();
      if (i >= 0 && i < static_cast<int>(acts_.size())) run(acts_[static_cast<size_t>(i)].act);
      return true;
    }
    if (k.key == Key::Char) {
      // Shortcuts.
      switch (std::tolower(static_cast<unsigned char>(k.ch))) {
        case 's': if (!st_.running() && !st_.is_template) run(Act::Start); return true;
        case 'o': if (st_.running()) run(st_.running() ? Act::Console : Act::Start); return true;
        case 'g': run(Act::Graphs); return true;
        case 'n': run(Act::Snapshots); return true;
        case 'b': run(Act::Backups); return true;
        case 't': run(Act::Tasks); return true;
        case 'r': next_ = 0; return true;
        default: break;
      }
    }
    return actions_.handle_key(k);
  }

 private:
  Header header_;
  ListView actions_;
  pve::Resource res_;
  pve::GuestStatus st_;
  pve::GuestStatus prev_;
  uint32_t prev_at_ = 0;
  double rate_in_ = 0, rate_out_ = 0, rate_rd_ = 0, rate_wr_ = 0;
  bool have_rates_ = false;
  std::vector<Action> acts_;
  lv_obj_t* dot_;
  lv_obj_t* status_;
  lv_obj_t* net_;
  lv_obj_t* io_;
  lv_obj_t* extra_;
  std::unique_ptr<Meter> cpu_, mem_, disk_;
  uint32_t next_ = 0;
  bool loading_ = false;
  bool errored_ = false;
  int gen_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_guest_screen(App& app, const pve::Resource& guest) {
  return std::make_unique<GuestScreen>(app, guest);
}

std::unique_ptr<Screen> make_config_screen(App& app, const pve::Resource& guest) {
  // Loads, then shows a text page.
  class Loader : public Screen {
   public:
    Loader(App& app, const pve::Resource& g) : Screen(app), g_(g) {
      Header h(root_, app.fonts, "Config " + guest_label(g));
      lv_obj_t* l = make_label(root_, app.fonts.normal, color::kDim, "Loading...");
      lv_obj_center(l);
    }
    void on_show() override {
      if (started_) {
        app_.nav->pop();
        return;
      }
      started_ = true;
      auto c = app_.client;
      const pve::Resource g = g_;
      app_.api->run(alive_, [c, g] { return c->guest_config(g.node, g.type, g.vmid); }, [this, g](pve::Result<pve::Pairs> r) {
        if (!r.ok()) {
          app_.error(r.error);
          app_.nav->pop();
          return;
        }
        std::vector<std::string> lines;
        for (const auto& [k, v] : r.value) {
          std::string key = k;
          if (key.size() < 9) key += std::string(9 - key.size(), ' ');
          lines.push_back(key + " " + v);
        }
        app_.nav->replace(make_text_screen(app_, "Config " + guest_label(g), std::move(lines), true));
      });
    }
    bool on_key(const KeyEvent& k) override {
      if (k.key == Key::Esc) app_.nav->pop();
      return true;
    }

   private:
    pve::Resource g_;
    bool started_ = false;
  };
  return std::make_unique<Loader>(app, guest);
}

}  // namespace proxzero::ui
