// Tasks, task logs, storage contents, snapshots and backups.
#include <algorithm>
#include <cctype>

#include "pve/format.h"
#include "ui/app.h"
#include "ui/form.h"
#include "ui/list_screen.h"

namespace proxzero::ui {
namespace {

uint32_t task_color(const pve::Task& t) {
  if (t.running()) return color::kInfo;
  if (t.failed()) return color::kBad;
  return t.status == "OK" ? color::kGood : color::kWarn;
}

// "qemu" or "lxc" for a backup volume id.
std::string backup_type(const pve::Volume& v) {
  const std::string& id = v.volid;
  if (id.find("vzdump-lxc-") != std::string::npos || id.find("backup/ct/") != std::string::npos) return "lxc";
  if (id.find("vzdump-qemu-") != std::string::npos || id.find("backup/vm/") != std::string::npos) return "qemu";
  return v.format.find("tar") != std::string::npos ? "lxc" : "qemu";
}

std::string storage_of(const std::string& volid) { return volid.substr(0, volid.find(':')); }

// ---------- Tasks ----------

class TasksScreen : public ListScreen {
 public:
  TasksScreen(App& app, std::string node, int vmid, const std::string& title)
      : ListScreen(app, title, "Enter: log  E: errors only"), node_(std::move(node)), vmid_(vmid) {}
  void load() override {
    auto c = app_.client;
    const std::string node = node_;
    const int vmid = vmid_;
    const bool errors = errors_;
    app_.api->run(alive_, [c, node, vmid, errors] { return c->tasks(node, vmid, 100, errors); },
                  [this](pve::Result<std::vector<pve::Task>> r) {
                    if (!r.ok()) {
                      list_.set_empty_text(r.error.message);
                      return;
                    }
                    tasks_ = r.value;
                    std::vector<ListView::Row> rows;
                    for (const auto& t : tasks_) {
                      ListView::Row row;
                      row.text = pve::task_title(t);
                      row.dot = task_color(t);
                      row.right = fmt::when(static_cast<time_t>(t.start), app_.config.clock_24h);
                      rows.push_back(row);
                    }
                    list_.set_rows(std::move(rows), true);
                    list_.set_empty_text(errors_ ? "No failed tasks" : "No tasks");
                  });
  }
  void open(int i) override { app_.nav->push(make_task_log_screen(app_, tasks_[static_cast<size_t>(i)])); }
  bool key(char c) override {
    if (c != 'e') return false;
    errors_ = !errors_;
    app_.info(errors_ ? "Showing failed tasks" : "Showing all tasks");
    load();
    return true;
  }

 private:
  std::string node_;
  int vmid_;
  bool errors_ = false;
  std::vector<pve::Task> tasks_;
};

class TaskLogScreen : public Screen {
 public:
  TaskLogScreen(App& app, const pve::Task& t)
      : Screen(app), header_(root_, app.fonts, pve::task_title(t)), list_(root_, app.fonts, 2, 36, 316, 134, 14, true), task_(t) {
    header_.set_hint(t.node);
    status_ = make_label(root_, app.fonts.small, color::kText, "");
    lv_obj_set_pos(status_, 6, 20);
    lv_obj_set_width(status_, 308);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    list_.set_empty_text("Loading...");
  }
  void on_show() override { next_ = 0; }
  void tick(uint32_t now) override {
    if (loading_ || done_ || static_cast<int32_t>(now - next_) < 0) return;
    loading_ = true;
    next_ = now + 1500;
    auto c = app_.client;
    const std::string node = task_.node, upid = task_.upid;
    app_.poll->run(alive_, [c, node, upid] { return c->task_log(node, upid, 0, 1000); }, [this](pve::Result<pve::TaskLog> r) {
      loading_ = false;
      if (!r.ok()) {
        list_.set_empty_text(r.error.message);
        return;
      }
      const bool at_end = list_.size() == 0 || list_.selected() >= list_.size() - 1;
      lines_ = r.value.lines;
      std::vector<ListView::Row> rows;
      for (const auto& l : lines_) {
        ListView::Row row;
        row.text = l;
        if (l.rfind("TASK ERROR", 0) == 0 || l.find("ERROR:") != std::string::npos) row.right_color = color::kBad;
        rows.push_back(row);
      }
      list_.set_rows(std::move(rows), true);
      if (at_end) list_.select(list_.size() - 1);
      const bool running = r.value.status == "running";
      done_ = !running;
      std::string s = running ? "Running..." : "Finished: " + r.value.exitstatus;
      s += "   started " + fmt::date_time(static_cast<time_t>(task_.start)) + " by " + task_.user;
      lv_label_set_text(status_, s.c_str());
      const uint32_t col = running ? color::kInfo : (r.value.exitstatus == "OK" ? color::kGood :
                                                    r.value.exitstatus.rfind("WARNINGS", 0) == 0 ? color::kWarn : color::kBad);
      lv_obj_set_style_text_color(status_, lv_color_hex(col), 0);
      header_.set_hint(running ? "S: stop task" : task_.node);
    });
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter && !lines_.empty()) {
      app_.show_text("Log line", {lines_[static_cast<size_t>(list_.selected())]}, false);
      return true;
    }
    if (k.key == Key::Char && std::tolower(static_cast<unsigned char>(k.ch)) == 's' && !done_) {
      auto c = app_.client;
      const std::string node = task_.node, upid = task_.upid;
      app_.confirm("Stop this task?", pve::task_title(task_), [this, c, node, upid] {
        app_.api->run(alive_, [c, node, upid] { return c->stop_task(node, upid); }, [this](pve::Result<std::string> r) {
          if (!r.ok()) app_.error(r.error);
          else app_.info("Task stopped");
          next_ = 0;
        });
      });
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  Header header_;
  ListView list_;
  pve::Task task_;
  lv_obj_t* status_;
  std::vector<std::string> lines_;
  uint32_t next_ = 0;
  bool loading_ = false;
  bool done_ = false;
};

// ---------- restore ----------

void restore_form(App& app, const pve::Volume& v, const std::string& node, int vmid, bool overwrite) {
  auto c = app.client;
  const std::string type = backup_type(v);
  app.api->run(std::make_shared<bool>(true),
               [c, node, type] {
                 struct Out {
                   pve::Result<std::vector<pve::StorageInfo>> st;
                   pve::Result<int> next;
                 } o;
                 o.st = c->storages(node, type == "lxc" ? "rootdir" : "images");
                 o.next = c->next_free_id();
                 return o;
               },
               [&app, c, v, node, vmid, overwrite, type](auto o) {
                 std::vector<std::string> stores = {"(same as in the backup)"};
                 if (o.st.ok()) for (const auto& s : o.st.value) if (s.enabled && s.active) stores.push_back(s.storage);
                 const int id = overwrite ? vmid : (o.next.ok() ? o.next.value : vmid + 1);
                 std::vector<Field> f = {note_field(v.short_name()),
                                         text_field("vmid", overwrite ? "Overwrite ID" : "New ID", std::to_string(id)),
                                         choice_field("storage", "Disks on", stores, 0),
                                         toggle_field("start", "Start after", false),
                                         button_field("go", overwrite ? "Restore (overwrite)" : "Restore")};
                 f[1].digits_only = true;
                 app.nav->push(std::make_unique<FormScreen>(
                     app, overwrite ? "Restore over " + std::to_string(vmid) : "Restore as new", std::move(f),
                     [&app, c, v, node, type, overwrite](FormScreen& fs, const std::string&) {
                       const int target = std::atoi(fs.value("vmid").c_str());
                       if (target < 100) {
                         fs.set_status("Enter an ID of 100 or more", true);
                         return;
                       }
                       const std::string st = fs.choice("storage") == 0 ? "" : fs.choice_text("storage");
                       const bool start = fs.on("start");
                       const std::string volid = v.volid;
                       app.nav->pop();
                       app.run_task("Restore " + std::to_string(target),
                                    [c, node, type, target, volid, st, overwrite, start] {
                                      return c->restore(node, type, target, volid, st, overwrite, start);
                                    },
                                    overwrite ? "Overwrite " + std::to_string(target) + " with this backup? Its current disks are lost." : "",
                                    overwrite);
                     }));
               });
}

void delete_volume(App& app, const pve::Volume& v, const std::string& node) {
  if (v.is_protected) {
    app.info("This backup is protected. Remove the protection in the web UI first.");
    return;
  }
  auto c = app.client;
  const std::string st = storage_of(v.volid), volid = v.volid;
  app.run_task("Delete " + v.short_name(), [c, node, st, volid] { return c->delete_volume(node, st, volid); },
               "Delete " + v.short_name() + "?", true);
}

std::vector<std::string> volume_details(const pve::Volume& v) {
  std::vector<std::string> l = {v.volid, "Size: " + fmt::bytes(v.size), "Created: " + fmt::date_time(static_cast<time_t>(v.ctime)),
                                "Format: " + v.format};
  if (v.vmid) l.push_back("Guest: " + std::to_string(v.vmid));
  if (!v.notes.empty()) l.push_back("Notes: " + v.notes);
  if (v.is_protected) l.push_back("Protected");
  if (!v.verification.empty()) l.push_back("Verified: " + v.verification);
  return l;
}

// ---------- Storage ----------

class StorageScreen : public ListScreen {
 public:
  StorageScreen(App& app, std::string node, std::string storage)
      : ListScreen(app, storage + " @" + node, "Tab: filter  Enter: actions"), node_(std::move(node)), storage_(std::move(storage)) {
    lv_obj_set_pos(list_root(), 2, 44);
    meter_ = std::make_unique<Meter>(root_, app.fonts, 6, 20, 308, "Used");
  }
  lv_obj_t* list_root() { return lv_obj_get_child(root_, 1); }
  void load() override {
    auto c = app_.client;
    const std::string node = node_, st = storage_;
    struct Out {
      pve::Result<std::vector<pve::StorageInfo>> info;
      pve::Result<std::vector<pve::Volume>> vols;
    };
    app_.api->run(alive_, [c, node, st] {
      Out o;
      o.info = c->storages(node);
      o.vols = c->storage_content(node, st);
      return o;
    }, [this](Out o) {
      if (o.info.ok()) {
        for (const auto& s : o.info.value) {
          if (s.storage != storage_) continue;
          meter_->set(s.total > 0 ? s.used / s.total : 0,
                      fmt::bytes(s.used) + " / " + fmt::bytes(s.total) + "  " + s.type);
        }
      }
      if (!o.vols.ok()) {
        list_.set_empty_text(o.vols.error.message);
        return;
      }
      all_ = o.vols.value;
      fill();
    });
  }
  void fill() {
    static const char* kinds[] = {"", "backup", "iso", "vztmpl", "images"};
    vols_.clear();
    for (const auto& v : all_) {
      if (filter_ == 4 ? (v.content != "images" && v.content != "rootdir") : (filter_ && v.content != kinds[filter_])) continue;
      vols_.push_back(v);
    }
    std::vector<ListView::Row> rows;
    for (const auto& v : vols_) {
      ListView::Row row;
      row.text = v.short_name();
      row.right = fmt::bytes(v.size);
      if (v.content == "backup") row.dot = v.is_protected ? color::kInfo : color::kGood;
      rows.push_back(row);
    }
    list_.set_rows(std::move(rows), true);
    static const char* names[] = {"Nothing stored here", "No backups", "No ISO images", "No container templates", "No disks"};
    list_.set_empty_text(names[filter_]);
  }
  bool key(char) override { return false; }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Tab) {
      filter_ = (filter_ + 1) % 5;
      static const char* f[] = {"All", "Backups", "ISO images", "Container templates", "Disks"};
      app_.info(std::string("Showing: ") + f[filter_]);
      fill();
      return true;
    }
    return ListScreen::on_key(k);
  }
  void open(int i) override {
    const pve::Volume v = vols_[static_cast<size_t>(i)];
    std::vector<std::string> opts = {"Details"};
    if (v.content == "backup") opts.push_back("Restore...");
    if (v.content == "backup" || v.content == "iso" || v.content == "vztmpl") opts.push_back("Delete");
    app_.pick(v.short_name(), opts, [this, v, opts](int a) {
      const std::string o = opts[static_cast<size_t>(a)];
      if (o == "Details") app_.show_text("Volume", volume_details(v), false);
      else if (o == "Restore...") restore_form(app_, v, node_, v.vmid, false);
      else if (o == "Delete") delete_volume(app_, v, node_);
    });
  }

 private:
  std::string node_, storage_;
  std::unique_ptr<Meter> meter_;
  std::vector<pve::Volume> all_, vols_;
  int filter_ = 0;
};

// ---------- Snapshots ----------

class SnapshotsScreen : public ListScreen {
 public:
  SnapshotsScreen(App& app, const pve::Resource& g)
      : ListScreen(app, "Snapshots " + guest_label(g), "N: new  Enter: actions"), g_(g) {}
  void load() override {
    auto c = app_.client;
    const pve::Resource g = g_;
    app_.api->run(alive_, [c, g] { return c->snapshots(g.node, g.type, g.vmid); }, [this](pve::Result<std::vector<pve::Snapshot>> r) {
      if (!r.ok()) {
        list_.set_empty_text(r.error.message);
        return;
      }
      snaps_ = r.value;
      std::vector<ListView::Row> rows;
      for (const auto& s : snaps_) {
        ListView::Row row;
        if (s.current()) {
          row.text = "NOW (current state)";
          row.dot = color::kAccent;
        } else {
          row.text = s.name;
          row.right = std::string(s.vmstate ? "RAM  " : "") + fmt::when(static_cast<time_t>(s.time), app_.config.clock_24h);
          row.dot = color::kInfo;
        }
        rows.push_back(row);
      }
      list_.set_rows(std::move(rows), true);
      list_.set_empty_text("No snapshots. N: take one");
    });
  }
  bool key(char c) override {
    if (c != 'n') return false;
    take();
    return true;
  }
  void take() {
    const bool vm = g_.type == "qemu";
    char def[32];
    const time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::strftime(def, sizeof(def), "snap_%Y%m%d_%H%M", &tm);
    std::vector<Field> f = {text_field("name", "Name", def, "Letters, digits, - and _ ; starts with a letter"),
                            text_field("desc", "Description", ""),
                            toggle_field("ram", "Include RAM", false, "Save the running memory too (VM)"),
                            button_field("go", "Take snapshot")};
    f[2].visible = [vm] { return vm; };
    auto c = app_.client;
    const pve::Resource g = g_;
    app_.nav->push(std::make_unique<FormScreen>(app_, "New snapshot", std::move(f), [this, c, g](FormScreen& fs, const std::string&) {
      const std::string name = fs.value("name");
      bool ok = !name.empty() && std::isalpha(static_cast<unsigned char>(name[0])) && name.size() <= 40;
      for (char ch : name) ok = ok && (std::isalnum(static_cast<unsigned char>(ch)) || ch == '-' || ch == '_');
      if (!ok) {
        fs.set_status("Use letters, digits, - and _ (start with a letter)", true);
        return;
      }
      const std::string desc = fs.value("desc");
      const bool ram = fs.on("ram") && g.running();
      app_.nav->pop();
      app_.run_task("Snapshot " + name, [c, g, name, desc, ram] { return c->snapshot_create(g.node, g.type, g.vmid, name, desc, ram); });
    }));
  }
  void open(int i) override {
    const pve::Snapshot s = snaps_[static_cast<size_t>(i)];
    if (s.current()) {
      take();
      return;
    }
    auto c = app_.client;
    const pve::Resource g = g_;
    app_.pick(s.name, {"Roll back to this", "Delete", "Details"}, [this, c, g, s](int a) {
      if (a == 0) {
        app_.run_task("Rollback to " + s.name, [c, g, s] { return c->snapshot_rollback(g.node, g.type, g.vmid, s.name); },
                      "Roll back " + guest_label(g) + " to " + s.name + "? Changes since then are lost.", true);
      } else if (a == 1) {
        app_.run_task("Delete snapshot " + s.name, [c, g, s] { return c->snapshot_delete(g.node, g.type, g.vmid, s.name); },
                      "Delete snapshot " + s.name + "?", true);
      } else {
        app_.show_text(s.name, {"Taken " + fmt::date_time(static_cast<time_t>(s.time)), s.vmstate ? "With RAM" : "Disks only",
                                s.parent.empty() ? "No parent" : "Parent: " + s.parent, s.description}, false);
      }
    });
  }

 private:
  pve::Resource g_;
  std::vector<pve::Snapshot> snaps_;
};

// ---------- Backups ----------

class BackupsScreen : public ListScreen {
 public:
  BackupsScreen(App& app, const pve::Resource& g)
      : ListScreen(app, "Backups " + guest_label(g), "B: back up now  Enter: actions"), g_(g) {}
  void load() override {
    auto c = app_.client;
    const pve::Resource g = g_;
    struct Out {
      pve::Error error;
      std::vector<pve::StorageInfo> stores;
      std::vector<pve::Volume> vols;
    };
    app_.api->run(alive_, [c, g] {
      Out o;
      auto st = c->storages(g.node, "backup");
      if (!st.ok()) {
        o.error = st.error;
        return o;
      }
      for (const auto& s : st.value) {
        if (!s.enabled || !s.active) continue;
        o.stores.push_back(s);
        auto v = c->storage_content(g.node, s.storage, "backup", g.vmid);
        if (v.ok()) o.vols.insert(o.vols.end(), v.value.begin(), v.value.end());
      }
      std::sort(o.vols.begin(), o.vols.end(), [](const pve::Volume& a, const pve::Volume& b) { return a.ctime > b.ctime; });
      return o;
    }, [this](Out o) {
      if (o.error.kind != pve::ErrorKind::None) {
        list_.set_empty_text(o.error.message);
        return;
      }
      stores_ = o.stores;
      vols_ = o.vols;
      std::vector<ListView::Row> rows;
      for (const auto& v : vols_) {
        ListView::Row row;
        row.text = fmt::date_time(static_cast<time_t>(v.ctime)) + "  " + storage_of(v.volid);
        row.right = fmt::bytes(v.size) + (v.is_protected ? "  P" : "");
        row.dot = v.verification == "failed" ? color::kBad : (v.is_protected ? color::kInfo : color::kGood);
        rows.push_back(row);
      }
      list_.set_rows(std::move(rows), true);
      list_.set_empty_text(stores_.empty() ? "No backup storage on " + g_.node : "No backups yet. B: back up now");
    });
  }
  bool key(char c) override {
    if (c != 'b') return false;
    backup_now();
    return true;
  }
  void backup_now() {
    if (stores_.empty()) {
      app_.info("No storage for backups on " + g_.node);
      return;
    }
    std::vector<std::string> names;
    for (const auto& s : stores_) names.push_back(s.storage + "  (" + fmt::bytes(s.avail) + " free)");
    std::vector<Field> f = {choice_field("storage", "Storage", names, 0),
                            choice_field("mode", "Mode", {"Snapshot", "Suspend", "Stop"}, 0, "Snapshot: no downtime"),
                            choice_field("compress", "Compression", {"ZSTD", "LZO", "GZIP", "None"}, 0),
                            text_field("notes", "Notes", "{{guestname}}"),
                            toggle_field("protect", "Protected", false, "Keep it from being pruned or deleted"),
                            button_field("go", "Back up now")};
    auto c = app_.client;
    const pve::Resource g = g_;
    const std::vector<pve::StorageInfo> stores = stores_;
    app_.nav->push(std::make_unique<FormScreen>(app_, "Back up " + guest_label(g), std::move(f),
                                                [this, c, g, stores](FormScreen& fs, const std::string&) {
      static const char* modes[] = {"snapshot", "suspend", "stop"};
      static const char* comp[] = {"zstd", "lzo", "gzip", "0"};
      const std::string st = stores[static_cast<size_t>(fs.choice("storage"))].storage;
      const std::string mode = modes[fs.choice("mode")], cz = comp[fs.choice("compress")], notes = fs.value("notes");
      const bool protect = fs.on("protect");
      app_.nav->pop();
      app_.run_task("Backup " + std::to_string(g.vmid), [c, g, st, mode, cz, notes, protect] {
        return c->backup(g.node, g.vmid, st, mode, cz, notes, protect);
      });
    }));
  }
  void open(int i) override {
    const pve::Volume v = vols_[static_cast<size_t>(i)];
    app_.pick(fmt::date_time(static_cast<time_t>(v.ctime)), {"Restore over this guest", "Restore as a new guest", "Details", "Delete"},
              [this, v](int a) {
                if (a == 0) restore_form(app_, v, g_.node, g_.vmid, true);
                else if (a == 1) restore_form(app_, v, g_.node, g_.vmid, false);
                else if (a == 2) app_.show_text("Backup", volume_details(v), false);
                else delete_volume(app_, v, g_.node);
              });
  }

 private:
  pve::Resource g_;
  std::vector<pve::StorageInfo> stores_;
  std::vector<pve::Volume> vols_;
};

}  // namespace

std::unique_ptr<Screen> make_tasks_screen(App& app, const std::string& node, int vmid, const std::string& title) {
  return std::make_unique<TasksScreen>(app, node, vmid, title);
}
std::unique_ptr<Screen> make_task_log_screen(App& app, const pve::Task& task) { return std::make_unique<TaskLogScreen>(app, task); }
std::unique_ptr<Screen> make_storage_screen(App& app, const std::string& node, const std::string& storage) {
  return std::make_unique<StorageScreen>(app, node, storage);
}
std::unique_ptr<Screen> make_snapshots_screen(App& app, const pve::Resource& guest) {
  return std::make_unique<SnapshotsScreen>(app, guest);
}
std::unique_ptr<Screen> make_backups_screen(App& app, const pve::Resource& guest) {
  return std::make_unique<BackupsScreen>(app, guest);
}

}  // namespace proxzero::ui
