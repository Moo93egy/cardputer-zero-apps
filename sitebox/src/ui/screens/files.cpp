// The shared folder, what went in and out of it, files from and to USB drives, and the settings.
#include <algorithm>
#include <cctype>
#include <filesystem>

#include "ui/app.h"
#include "ui/form.h"

namespace sitebox::ui {
namespace {
using nlohmann::json;

std::string transfer_state(const json& t) {
  const std::string state = t["state"];
  const uint64_t bytes = t["bytes"], size = t["size"];
  if (state == "failed") return "failed";
  if (state == "running" && size) return std::to_string(std::min<uint64_t>(bytes * 100 / size, 100)) + " %";
  return human_bytes(bytes);
}
uint32_t transfer_color(const json& t) { return t["state"] == "failed" ? color::kBad : t["state"] == "running" ? color::kInfo : color::kGood; }

class TransfersScreen : public Screen {
 public:
  explicit TransfersScreen(App& app) : Screen(app), header_(root_, app.fonts, "Transfers"), list_(root_, app.fonts, 4, 21, 312, 147, 19) { list_.set_empty_text("No device has asked for a file yet."); }
  void on_show() override { refresh(); }
  void tick(uint32_t now) override {
    if (now - last_ >= 500) refresh();
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) app_.nav->pop();
    else if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      if (i >= items_.size()) return true;
      const json& t = items_[i];
      const std::string error = t["error"];
      app_.show_text("Transfer", t["name"].get<std::string>() + "\n\n" + t["ip"].get<std::string>() + (t["store"] ? " stored it here" : " read it") + " by " + t["way"].get<std::string>() + ", " + clock_text(t["time"], "%H:%M:%S") +
                                     "\n" + human_bytes(t["bytes"]) + (error.empty() ? t["state"] == "running" ? ", still running" : ", complete" : "\nFailed: " + error) +
                                     (error == "devices may not store files" ? "\n\nAllow it in the settings of Files." : ""));
    } else return list_.handle_key(k);
    return true;
  }

 private:
  void refresh() {
    last_ = app_.now;
    if (loading_) return;
    loading_ = true;
    app_.ask(alive_, {{"do", "transfers"}}, [this](json r) {
      loading_ = false;
      if (!r.value("ok", false)) return;
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      const int64_t chosen = i > 0 && i < items_.size() ? items_[i]["id"].get<int64_t>() : 0;
      items_ = r["transfers"].get<std::vector<json>>();
      std::vector<ListView::Row> rows;
      for (const auto& t : items_) rows.push_back({t["ip"].get<std::string>() + (t["store"] ? " stored " : " read ") + t["name"].get<std::string>(), transfer_state(t), false, transfer_color(t), 0});
      list_.set_rows(std::move(rows), true);
      for (size_t n = 0; n < items_.size(); ++n) if (chosen && items_[n]["id"] == chosen) list_.select(static_cast<int>(n));
    });
  }
  Header header_;
  ListView list_;
  std::vector<json> items_;
  uint32_t last_ = 0;
  bool loading_ = false;
};

// Choosing a file on a USB drive.
class DriveScreen : public Screen {
 public:
  DriveScreen(App& app, Drive drive, std::string to) : Screen(app), drive_(std::move(drive)), to_(std::move(to)), header_(root_, app.fonts, drive_.label), list_(root_, app.fonts, 4, 21, 312, 133, 19) {
    header_.set_hint("Enter: copy to the Zero");
    foot_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(foot_, 6, 155);
    list_.set_empty_text("Nothing here.");
    load();
  }
  ~DriveScreen() override {
    if (progress_) progress_->stop = true;
  }
  void tick(uint32_t) override {
    if (!progress_ || !progress_->size) return;
    lv_label_set_text(foot_, ("Copying " + name_ + ": " + std::to_string(progress_->done * 100 / progress_->size) + " %   Esc: stop").c_str());
  }
  bool on_key(const KeyEvent& k) override {
    if (progress_) {
      if (k.key == Key::Esc) progress_->stop = true;
      return true;
    }
    if (k.key == Key::Esc) {
      if (path_.empty()) app_.nav->pop();
      else path_ = path_.substr(0, path_.rfind('/')), load();
    } else if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      if (i >= items_.size()) return true;
      if (items_[i].folder) path_ += "/" + items_[i].name, load();
      else copy(items_[i].name);
    } else return list_.handle_key(k);
    return true;
  }

 private:
  void load() {
    app_.io->run(alive_, [p = drive_.mount + path_] { return list_folder(p); }, [this](std::vector<DriveFile> f) {
      items_ = std::move(f);
      std::vector<ListView::Row> rows;
      for (const auto& i : items_) rows.push_back({i.name + (i.folder ? "/" : ""), i.folder ? "" : human_bytes(i.size), false, 0, 0});
      list_.set_rows(std::move(rows));
      lv_label_set_text(foot_, path_.c_str());
    });
  }
  void copy(const std::string& name) {
    std::error_code ec;
    const std::string from = drive_.mount + path_ + "/" + name, to = to_ + "/" + name;
    const auto go = [this, from, to, name] {
      progress_ = std::make_shared<Progress>(), name_ = name;
      app_.io->run(alive_, [from, to, p = progress_] { return copy_file(from, to, *p); }, [this, name](const std::string& e) {
        progress_.reset();
        lv_label_set_text(foot_, path_.c_str());
        if (e.empty()) app_.info(name + " is on the Zero");
        else app_.error(e);
      });
    };
    if (std::filesystem::exists(to, ec)) app_.confirm("Replace " + name + "?", "The Zero already has a file with this name.", go);
    else go();
  }
  Drive drive_;
  std::string to_, path_, name_;
  Header header_;
  ListView list_;
  lv_obj_t* foot_;
  std::vector<DriveFile> items_;
  std::shared_ptr<Progress> progress_;
};

std::unique_ptr<Screen> make_file_settings(App& app) {
  const json& c = app.config;
  const bool tftp = c.value("tftp", true), ftp = c.value("ftp", true);
  const std::string store = c.value("store", "no");
  auto form = std::make_unique<FormScreen>(app, "Files", std::vector<Field>{
      choice_field("offer", "Devices use", {"TFTP and FTP", "only TFTP", "only FTP"}, tftp && ftp ? 0 : tftp ? 1 : 2),
      choice_field("store", "They may store", {"nothing", "new files", "and replace files"}, store == "no" ? 0 : store == "new" ? 1 : 2, "For backups. Everybody on the cable may then do it"),
      text_field("user", "Name for FTP", c.value("user", ""), "Empty: any name and password will do"), password_field("password", "Password", "Goes over the cable unprotected, as FTP does"),
      button_field("save", "Save"), note_field("TFTP knows no passwords: everybody on the cable"), note_field("can read every file in the folder.")},
      [&app](FormScreen& fs, const std::string&) {
    const int offer = fs.choice("offer"), may = fs.choice("store");
    json n = {{"tftp", offer != 2}, {"ftp", offer != 1}, {"store", may == 0 ? "no" : may == 1 ? "new" : "replace"}, {"user", fs.value("user")}, {"password", fs.value("password")}};
    fs.set_busy(true, "Saving...");
    app.change(fs.alive(), [n](json& to) { to.update(n); }, [&app, &fs](const std::string& e) {
      fs.set_busy(false);
      if (!e.empty()) return fs.set_status(e, true);
      app.info("Saved");
      app.nav->pop();
    });
  });
  FormScreen* raw = form.get();
  raw->field("password")->value = c.value("password", "");
  for (const char* id : {"user", "password"}) raw->field(id)->visible = [raw] { return raw->choice("offer") != 1; };
  raw->redraw();
  return form;
}

class FilesScreen : public Screen {
 public:
  explicit FilesScreen(App& app) : Screen(app), header_(root_, app.fonts, "Files"), list_(root_, app.fonts, 4, 21, 312, 133, 19) {
    header_.set_hint("A: add from USB  T: transfers  S: settings");
    foot_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(foot_, 6, 155);
    lv_obj_set_size(foot_, 308, 14);
    lv_label_set_long_mode(foot_, LV_LABEL_LONG_MODE_DOTS);
    list_.set_empty_text("The folder is empty. Press A to copy from a USB drive.");
  }
  void on_show() override { refresh(); }
  void tick(uint32_t now) override {
    if (now - last_ >= 1000) refresh();
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      if (path_.empty()) app_.nav->pop();
      else path_ = path_.find('/') == std::string::npos ? "" : path_.substr(0, path_.rfind('/')), refresh(true);
      return true;
    }
    if (k.key == Key::Enter) {
      const auto i = static_cast<size_t>(std::max(list_.selected(), 0));
      if (i >= items_.size()) return true;
      const std::string name = items_[i]["name"], path = path_.empty() ? name : path_ + "/" + name;
      if (items_[i]["folder"]) path_ = path, refresh(true);
      else menu(name, path);
      return true;
    }
    if (k.key == Key::Char) {
      switch (std::tolower(static_cast<unsigned char>(k.ch))) {
        case 'a': pick_drive(app_, alive_, "Copy from which drive?", [this](Drive d) { app_.nav->push(std::make_unique<DriveScreen>(app_, std::move(d), folder())); }); return true;
        case 't': app_.nav->push(std::make_unique<TransfersScreen>(app_)); return true;
        case 's': app_.nav->push(make_file_settings(app_)); return true;
        default: break;
      }
    }
    return list_.handle_key(k);
  }

 private:
  std::string folder() const { return app_.status.value("files_dir", "") + (path_.empty() ? "" : "/" + path_); }

  void menu(const std::string& name, const std::string& path) {
    app_.nav->push(make_picker_screen(app_, name, {"How a device gets it", "Copy to a USB drive", "Delete"}, [this, name, path](int i) {
      const std::string own = app_.status["port"].value("address", ""), ip = own.empty() ? "<address of the Zero>" : own.substr(0, own.find('/'));
      if (i == 0) app_.show_text(name, "In the device's settings, or in its command line:\n\nServer: " + ip + "\nFile: " + path + "\n\nAs an address:\n tftp://" + ip + "/" + path + "\n ftp://" + ip + "/" + path +
                                           "\n\nFrom a PC, files can be put into this folder over SSH:\n " + app_.status.value("files_dir", ""));
      else if (i == 1) copy_to_drive(app_, alive_, {app_.status.value("files_dir", "") + "/" + path});
      else app_.confirm("Delete " + name + "?", "It is deleted from the Zero's card.", [this, path] {
        app_.ask(alive_, {{"do", "delete"}, {"path", path}}, [this](json r) {
          if (r.value("ok", false)) app_.info("Deleted");
          else app_.error(r.value("error", ""));
          refresh(true);
        });
      }, true);
    }, 0));
  }

  void refresh(bool moved = false) {
    last_ = app_.now;
    if (loading_ && !moved) return;
    loading_ = true;
    app_.work->run(alive_, [l = app_.link, p = path_] {
      return json{{"path", p}, {"status", l->call({{"do", "status"}})}, {"files", l->call({{"do", "files"}, {"path", p}})}, {"transfers", l->call({{"do", "transfers"}})}};
    }, [this, moved](json r) {
      loading_ = false;
      if (r["path"] != path_) return;
      if (!r["status"].value("ok", false)) return app_.error(r["status"].value("error", "The service does not answer"));
      app_.status = r["status"];
      header_.set_title(path_.empty() ? "Files" : path_);
      items_ = r["files"].value("files", std::vector<json>{});
      std::vector<ListView::Row> rows;
      for (const auto& f : items_) rows.push_back({f["name"].get<std::string>() + (f["folder"] ? "/" : ""), f["folder"] ? "" : human_bytes(f["size"]), false, 0, 0});
      list_.set_rows(std::move(rows), !moved);
      const json& s = app_.status["files"];
      const json all = r["transfers"].value("transfers", json::array());
      std::string text;
      uint32_t c = color::kDim;
      if (!s.value("on", false)) text = "Off. Switch it on with Space on the first screen.";
      else if (s["state"] != "on") text = s.value("text", ""), c = s["state"] == "problem" ? color::kBad : color::kWarn;
      else if (all.empty()) text = s.value("text", "");
      else {
        const json& t = all[0];
        text = t["ip"].get<std::string>() + (t["store"] ? " stores " : " reads ") + t["name"].get<std::string>() + ", " + transfer_state(t), c = transfer_color(t);
      }
      lv_label_set_text(foot_, text.c_str());
      lv_obj_set_style_text_color(foot_, lv_color_hex(c), 0);
    });
  }

  Header header_;
  ListView list_;
  lv_obj_t* foot_;
  std::string path_;
  std::vector<json> items_;
  uint32_t last_ = 0;
  bool loading_ = false;
};
}  // namespace

void pick_drive(App& app, const Worker::Alive& alive, const std::string& title, std::function<void(Drive)> done) {
  app.io->run(alive, [] { return list_drives(); }, [&app, alive, title, done = std::move(done)](std::vector<Drive> drives) {
    if (drives.empty()) return app.error("Plug in a USB drive first");
    const auto open = [&app, alive, done, drives](int i) {
      app.io->run(alive, [d = drives[static_cast<size_t>(i)]]() mutable {
        const std::string e = mount_drive(d);
        return std::make_pair(e, d);
      }, [&app, done](std::pair<std::string, Drive> r) {
        if (r.first.empty()) done(std::move(r.second));
        else app.error(r.first);
      });
    };
    if (drives.size() == 1) return open(0);
    std::vector<std::string> names;
    for (const auto& d : drives) names.push_back(d.label + "  " + d.device);
    app.nav->push(make_picker_screen(app, title, names, open, 0));
  });
}

void copy_to_drive(App& app, const Worker::Alive& alive, std::vector<std::string> files) {
  pick_drive(app, alive, "Copy to which drive?", [&app, alive, files = std::move(files)](Drive d) {
    app.info("Copying to " + d.label + "...");
    app.io->run(alive, [d, files] {
      const std::string dir = d.mount + "/SiteBox";
      std::error_code ec;
      std::filesystem::create_directories(dir, ec);
      Progress p;
      for (const auto& f : files) if (const std::string e = copy_file(f, dir + "/" + std::filesystem::path(f).filename().string(), p); !e.empty()) return e;
      return eject_drive(d);
    }, [&app, d](const std::string& e) {
      if (e.empty()) app.info("Saved in SiteBox on " + d.label + ". You can pull it out");
      else app.error(e);
    });
  });
}

std::unique_ptr<Screen> make_files_screen(App& app) { return std::make_unique<FilesScreen>(app); }

}  // namespace sitebox::ui
