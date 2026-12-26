#include "core/store.h"

#include <unistd.h>

#include <algorithm>
#include <filesystem>

#include "core/files.h"

namespace fs = std::filesystem;

namespace fieldrack::store {

std::string config_dir() {
  const char* h = getenv("FIELDRACK_HOME");
  return (h && *h ? std::string(h) : home_dir() + "/FieldRack") + "/configs";
}

std::vector<Entry> list() {
  std::vector<Entry> out;
  std::error_code ec;
  for (const auto& f : fs::directory_iterator(config_dir(), ec)) {
    if (f.path().extension() != ".json") continue;
    Entry e;
    e.path = f.path().string();
    std::string text;
    if (!read_file(e.path, text, 4u << 20)) e.error = "The file can't be read";
    else sim::from_json(text, e.profile, e.error);
    if (!e.error.empty()) e.profile.name = f.path().stem().string();
    out.push_back(std::move(e));
  }
  std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.profile.name != b.profile.name ? a.profile.name < b.profile.name : a.path < b.path; });
  return out;
}

std::string save(Entry& e) {
  if (e.path.empty()) {
    std::string base;
    for (const char c : e.profile.name) {
      const bool plain = isalnum(static_cast<unsigned char>(c)) || static_cast<unsigned char>(c) >= 0x80;
      if (plain) base += static_cast<char>(tolower(static_cast<unsigned char>(c)));
      else if (!base.empty() && base.back() != '-') base += '-';
    }
    while (!base.empty() && base.back() == '-') base.pop_back();
    if (base.empty()) base = "config";
    if (base.size() > 60) base.resize(60);
    std::string path = config_dir() + "/" + base + ".json";
    for (int i = 2; access(path.c_str(), F_OK) == 0; ++i) path = config_dir() + "/" + base + "-" + std::to_string(i) + ".json";
    const std::string error = write_file(path, sim::to_json(e.profile), !e.profile.password.empty());
    if (error.empty()) e.path = path;
    return error;
  }
  return write_file(e.path, sim::to_json(e.profile), !e.profile.password.empty());
}

bool remove(const Entry& e) { return !e.path.empty() && unlink(e.path.c_str()) == 0; }

std::string free_name(const std::string& wanted, const std::vector<Entry>& all) {
  std::string n = wanted;
  for (int i = 2; std::any_of(all.begin(), all.end(), [&](const Entry& e) { return e.profile.name == n; }); ++i) n = wanted + " " + std::to_string(i);
  return n;
}

}  // namespace fieldrack::store
