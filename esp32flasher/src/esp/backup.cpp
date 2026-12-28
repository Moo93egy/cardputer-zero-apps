#include "esp/backup.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <tuple>

namespace fs = std::filesystem;

namespace esp32flasher::esp {

namespace {

std::string tail(std::string mac) {
  mac.erase(std::remove(mac.begin(), mac.end(), ':'), mac.end());
  return mac.size() >= 6 ? mac.substr(mac.size() - 6) : "";
}

// Every board that starts has something in the first 64 KB: the bootloader or the partition table.
bool starts_blank(const std::string& path) {
  Bytes d(0x10000);
  std::ifstream f(path, std::ios::binary);
  f.read(reinterpret_cast<char*>(d.data()), static_cast<std::streamsize>(d.size()));
  d.resize(static_cast<size_t>(std::max<std::streamsize>(0, f.gcount())));
  return is_blank(d);
}

}  // namespace

bool Backup::same_board(const std::string& mac) const { return !board.empty() && board == tail(mac); }

std::string backup_name(const Chip& chip, const std::string& mac, const std::string& what, const std::string& stamp) {
  std::string name = chip.name, label;
  for (char& c : name) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  for (char c : what) label += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' ? c : '_';
  const std::string board = tail(mac);
  return name + (board.empty() ? "" : "_" + board) + "_" + label + "_" + stamp + ".bin";
}

bool parse_backup_name(const std::string& name, Backup& out) {
  static const std::regex pattern("(esp[0-9a-z-]+)(_([0-9a-f]{6}))?_backup_([0-9]{4}-[0-9]{2}-[0-9]{2})_([0-9]{2})([0-9]{2})[0-9]{2}.*\\.bin");
  std::smatch m;
  if (!std::regex_match(name, m, pattern)) return false;
  out.name = name;
  out.chip = chip_by_tool_name(m[1]);
  out.board = m[3];
  out.time = m[4].str() + " " + m[5].str() + ":" + m[6].str();
  return true;
}

std::vector<Backup> find_backups(const std::vector<Volume>& places, const Target& t, const std::string& mac) {
  std::vector<Backup> out;
  for (const auto& v : places) {
    if (v.mount.empty()) continue;
    std::vector<std::string> dirs{v.dir() + "/backups", v.dir()};
    if (v.removable) dirs.push_back(v.mount);
    // Where the app put them up to 0.1.3, when it was called ZeroFlasher.
    dirs.push_back((v.removable ? v.mount : fs::path(v.mount).parent_path().string()) + "/ZeroFlasher/backups");
    for (const auto& dir : dirs) {
      std::error_code ec;
      for (const auto& e : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        Backup b;
        std::error_code ec2;
        if (!parse_backup_name(e.path().filename().string(), b) || !e.is_regular_file(ec2)) continue;
        b.path = e.path().string();
        b.place = v.label;
        b.size = e.file_size(ec2);
        b.blank = starts_blank(b.path);
        out.push_back(std::move(b));
      }
    }
  }
  const auto rank = [&](const Backup& b) { return !b.fits(t) ? 2 : b.same_board(mac) ? 0 : 1; };
  std::sort(out.begin(), out.end(), [&](const Backup& a, const Backup& b) {
    const int x = rank(a), y = rank(b);
    return x != y ? x < y : std::tie(b.time, b.name) < std::tie(a.time, a.name);
  });
  return out;
}

std::string load_backup(Plan& plan, const std::string& path, const Target& t) {
  Plan p;
  if (const std::string e = add_file(p, path, t); !e.empty()) return e;
  Part& part = p.parts[0];
  const size_t size = part.data->size();
  if (is_blank(*part.data)) return "This backup is empty. It was made from an erased board.";
  const bool whole_size = size >= (512u << 10) && (size & (size - 1)) == 0;
  if (!whole_size && !(part.image.kind == Kind::Whole && part.image.base == 0))
    return part.name + " isn't a backup of a whole board. Use \"Write\" for it.";
  part.offset = 0;
  part.fixed = true;
  p.restore = true;
  plan = std::move(p);
  return "";
}

}  // namespace esp32flasher::esp
