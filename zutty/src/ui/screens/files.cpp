// Finds a file on the SD card or a USB drive.
#include <algorithm>
#include <filesystem>

#include "platform/platform.h"
#include "ui/form.h"

namespace fs = std::filesystem;

namespace zutty::ui {

namespace {

class FilesScreen : public Screen {
 public:
  FilesScreen(App& app, const std::string& what, std::function<bool(const std::string&)> wanted, std::function<void(const std::string&)> chosen)
      : Screen(app), header_(root_, app.fonts, "Choose a file"), list_(root_, app.fonts, 0, 23, 320, 128, 21), keys_(root_, app.fonts), what_(what), wanted_(std::move(wanted)), chosen_(std::move(chosen)) {
    std::error_code ec;
    if (!app.last_dir.empty() && fs::is_directory(app.last_dir, ec)) open(app.last_dir);
    else places();
  }

  // The start list: where files can be.
  void places() {
    dir_.clear();
    items_.clear();
    std::vector<ListView::Row> rows;
    volumes_ = list_volumes(home_dir());
    for (size_t i = 0; i < volumes_.size(); ++i) {
      items_.push_back({"", static_cast<int>(i), true});
      rows.push_back(place(volumes_[i].removable ? volumes_[i].label : "SD card: Zutty folder", volumes_[i].removable ? LV_SYMBOL_DRIVE : LV_SYMBOL_SD_CARD));
    }
    const std::string home = home_dir();
    std::error_code ec;
    if (fs::is_directory(home + "/Downloads", ec)) add_place(rows, home + "/Downloads", "Downloads", LV_SYMBOL_DOWNLOAD);
    add_place(rows, home, "Home folder", LV_SYMBOL_HOME);
    list_.set_rows(std::move(rows));
    header_.set_title(what_);
    keys_.set_text("Copy it to a USB drive, or by SSH to ~/Zutty");
  }

  void open(const std::string& dir, const std::string& select = "") {
    std::error_code ec;
    std::vector<fs::directory_entry> dirs, files;
    for (const auto& e : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
      const std::string n = e.path().filename().string();
      if (n[0] == '.') continue;
      std::error_code ec2;
      if (e.is_directory(ec2)) dirs.push_back(e);
      else if (e.is_regular_file(ec2) && wanted_(n)) files.push_back(e);
    }
    if (ec) return app_.error("Can't open this folder: " + ec.message());
    dir_ = dir;
    const auto by_name = [](const auto& a, const auto& b) { return lower(a.path().filename().string()) < lower(b.path().filename().string()); };
    std::sort(dirs.begin(), dirs.end(), by_name);
    std::sort(files.begin(), files.end(), by_name);
    items_.clear();
    std::vector<ListView::Row> rows;
    items_.push_back({"", -1, true});
    ListView::Row above = place("Folder above", LV_SYMBOL_UP);
    above.right.clear();
    above.dim = true;
    rows.push_back(above);
    int sel = files.empty() ? (dirs.empty() ? 0 : 1) : static_cast<int>(dirs.size()) + 1;
    for (const auto& d : dirs) {
      if (d.path().string() == select) sel = static_cast<int>(rows.size());
      items_.push_back({d.path().string(), -1, true});
      rows.push_back(place(d.path().filename().string(), LV_SYMBOL_DIRECTORY));
    }
    for (const auto& f : files) {
      if (f.path().string() == select) sel = static_cast<int>(rows.size());
      items_.push_back({f.path().string(), -1, false});
      ListView::Row r{f.path().filename().string(), ""};
      r.icon = LV_SYMBOL_FILE;
      r.icon_color = color::kAccent;
      rows.push_back(std::move(r));
    }
    list_.set_rows(std::move(rows));
    list_.select(sel);
    header_.set_title(what_ + " in " + fs::path(dir).filename().string());
    if (files.empty() && dirs.empty()) keys_.set_text("No fitting files here. Backspace goes to the folder above.");
    else keys_.set({{"Enter", "open"}, {"Bksp", "folder above"}, {"Esc", "back"}});
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Backspace && !dir_.empty()) return up(), true;
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key != Key::Enter) return list_.handle_key(k);
    const auto i = static_cast<size_t>(list_.selected());
    if (i >= items_.size()) return true;
    const Item it = items_[i];
    if (dir_.empty() && it.volume >= 0) {
      Volume v = volumes_[static_cast<size_t>(it.volume)];
      if (v.mount.empty()) {
        if (const std::string e = mount_volume(v); !e.empty()) return app_.error(e), true;
        for (const auto& o : list_volumes(home_dir()))
          if (o.device == v.device) v = o;
      }
      if (!v.mount.empty()) open(v.mount);
    } else if (it.path.empty()) {
      up();
    } else if (it.folder) {
      open(it.path);
    } else {
      app_.last_dir = dir_;
      chosen_(it.path);
    }
    return true;
  }

 private:
  struct Item {
    std::string path;
    int volume;
    bool folder;
  };
  static std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
  }
  static ListView::Row place(const std::string& name, const char* icon) {
    ListView::Row r{name, LV_SYMBOL_RIGHT};
    r.icon = icon;
    r.icon_color = color::kInfo;
    return r;
  }
  void add_place(std::vector<ListView::Row>& rows, const std::string& path, const std::string& name, const char* icon) {
    items_.push_back({path, -1, true});
    rows.push_back(place(name, icon));
  }
  void up() {
    // Above a drive or the home folder is the list of places.
    const std::string from = dir_;
    if (from == home_dir() || from == "/") return places();
    for (const auto& v : list_volumes(home_dir()))
      if (v.mount == from) return places();
    open(fs::path(from).parent_path().string(), from);
  }

  Header header_;
  ListView list_;
  KeyBar keys_;
  std::string what_;
  std::function<bool(const std::string&)> wanted_;
  std::function<void(const std::string&)> chosen_;
  std::string dir_;
  std::vector<Item> items_;
  std::vector<Volume> volumes_;
};

}  // namespace

std::unique_ptr<Screen> make_files_screen(App& app, const std::string& what, std::function<bool(const std::string&)> wanted,
                                          std::function<void(const std::string&)> chosen) {
  return std::make_unique<FilesScreen>(app, what, std::move(wanted), std::move(chosen));
}

}  // namespace zutty::ui
