// Finds a firmware file on the SD card or a USB drive.
#include <algorithm>
#include <filesystem>

#include "platform/platform.h"
#include "ui/form.h"

namespace fs = std::filesystem;

namespace zeroflasher::ui {

using namespace esp;

namespace {

class FilesScreen : public Screen {
 public:
  FilesScreen(App& app, std::function<void(const std::string&)> chosen)
      : Screen(app), header_(root_, app.fonts, "Choose a file"), list_(root_, app.fonts, 0, 20, 320, 132, 19), chosen_(std::move(chosen)) {
    status_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(status_, platform::kScreenW - 10);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(status_, lv_font_get_line_height(app.fonts.small));
    lv_obj_set_pos(status_, 5, platform::kScreenH - 16);
    std::error_code ec;
    if (!app.settings.last_dir.empty() && fs::is_directory(app.settings.last_dir, ec)) open(app.settings.last_dir);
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
      rows.push_back({volumes_[i].removable ? volumes_[i].label : "SD card: ZeroFlasher folder", ">"});
    }
    const std::string home = home_dir();
    std::error_code ec;
    if (fs::is_directory(home + "/Downloads", ec)) add_place(rows, home + "/Downloads", "Downloads");
    add_place(rows, home, "Home folder");
    list_.set_rows(std::move(rows));
    header_.set_title("Choose a file");
    lv_label_set_text(status_, "Copy .bin files to a USB drive, or by SSH to ~/ZeroFlasher");
  }

  void open(const std::string& dir, const std::string& select = "") {
    std::error_code ec;
    std::vector<fs::directory_entry> dirs, files;
    for (const auto& e : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
      const std::string n = e.path().filename().string();
      if (n[0] == '.') continue;
      std::error_code ec2;
      if (e.is_directory(ec2)) dirs.push_back(e);
      else if (e.is_regular_file(ec2) && (lower(e.path().extension().string()) == ".bin" || n == "flasher_args.json")) files.push_back(e);
    }
    if (ec) return app_.error("Can't open this folder: " + ec.message());
    dir_ = dir;
    const auto by_name = [](const auto& a, const auto& b) { return lower(a.path().filename().string()) < lower(b.path().filename().string()); };
    std::sort(dirs.begin(), dirs.end(), by_name);
    std::sort(files.begin(), files.end(), by_name);
    items_.clear();
    std::vector<ListView::Row> rows;
    items_.push_back({"", -1, true});
    rows.push_back({"..", "up"});
    int sel = files.empty() ? (dirs.empty() ? 0 : 1) : static_cast<int>(dirs.size()) + 1;
    for (const auto& d : dirs) {
      if (d.path().string() == select) sel = static_cast<int>(rows.size());
      items_.push_back({d.path().string(), -1, true});
      rows.push_back({d.path().filename().string() + "/", ">"});
    }
    for (const auto& f : files) {
      std::error_code ec2;
      const bool build = f.path().extension() == ".json";
      if (f.path().string() == select) sel = static_cast<int>(rows.size());
      items_.push_back({f.path().string(), -1, false});
      ListView::Row r{build ? "ESP-IDF build (all files)" : f.path().filename().string(), build ? "" : size_text(f.file_size(ec2))};
      r.fg = color::kAccent;
      rows.push_back(std::move(r));
    }
    list_.set_rows(std::move(rows));
    list_.select(sel);
    header_.set_title(fs::path(dir).filename().string());
    lv_label_set_text(status_, files.empty() ? "No .bin files here" : "Enter: use this file   Esc: back");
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
      app_.settings.last_dir = dir_;
      app_.settings.save();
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
  void add_place(std::vector<ListView::Row>& rows, const std::string& path, const std::string& name) {
    items_.push_back({path, -1, true});
    rows.push_back({name, ">"});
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
  lv_obj_t* status_;
  std::function<void(const std::string&)> chosen_;
  std::string dir_;
  std::vector<Item> items_;
  std::vector<Volume> volumes_;
};

}  // namespace

std::unique_ptr<Screen> make_files_screen(App& app, std::function<void(const std::string&)> chosen) {
  return std::make_unique<FilesScreen>(app, std::move(chosen));
}

}  // namespace zeroflasher::ui
