#include "core/storage.h"

#include <fcntl.h>
#include <pwd.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "core/log.h"

namespace beyond {
namespace {

namespace fs = std::filesystem;

std::string default_dir() {
  if (const char* e = std::getenv("BEYOND_HOME"); e && *e) return e;
  if (const char* e = std::getenv("XDG_DATA_HOME"); e && *e) return std::string(e) + "/beyond-earth";
  const char* home = std::getenv("HOME");
  if (!home || !*home) {
    const passwd* pw = getpwuid(getuid());
    home = pw ? pw->pw_dir : "/tmp";
  }
  return std::string(home) + "/.local/share/beyond-earth";
}

// The new content is on the disk before the name changes, so a power cut leaves the old or the new file.
bool write_file(const std::string& path, const void* data, size_t size) {
  const std::string tmp = path + ".tmp";
  const int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) return false;
  const bool ok = write(fd, data, size) == static_cast<ssize_t>(size) && fsync(fd) == 0;
  close(fd);
  if (!ok || std::rename(tmp.c_str(), path.c_str()) != 0) {
    unlink(tmp.c_str());
    return false;
  }
  return true;
}

bool load_file(const std::string& path, be_game_t& game) {
  std::ifstream f(path, std::ios::binary);
  const std::vector<char> buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (!be_load(&game, reinterpret_cast<const uint8_t*>(buf.data()), buf.size())) return false;
  if (buf.size() != sizeof(be_game_t)) {  // from an older version of the game: keep it, so going back stays possible
    std::error_code ec;
    fs::copy_file(path, fs::path(path).parent_path() / "world-old.sav", fs::copy_options::overwrite_existing, ec);
  }
  return true;
}

unsigned long long pack_run(const bev_run_t& r) {
  return static_cast<unsigned long long>(r.score) << 24 | static_cast<unsigned long long>(r.year) << 8 | static_cast<unsigned>(r.era & 0xf) << 4 | (r.won & 0xfu);
}
bev_run_t unpack_run(unsigned long long v) {
  return {static_cast<uint32_t>(v >> 24), static_cast<uint16_t>(v >> 8 & 0xffff), static_cast<uint8_t>(v >> 4 & 3), static_cast<uint8_t>(v & 3)};
}

}  // namespace

Storage::Storage() : Storage(default_dir()) {}

Storage::Storage(std::string dir) : dir_(std::move(dir)) {
  std::error_code ec;
  fs::create_directories(dir_, ec);
}

bool Storage::save(const be_game_t& game) const {
  std::vector<uint8_t> buf(sizeof(be_game_t));
  const size_t n = be_save(&game, buf.data(), buf.size());
  const std::string path = dir_ + "/world.sav", bak = dir_ + "/world.bak";
  // Keep the last good world: link it to .bak first, so world.sav never goes missing.
  unlink(bak.c_str());
  if (link(path.c_str(), bak.c_str()) != 0 && fs::exists(path)) {
    std::error_code ec;
    fs::copy_file(path, bak, fs::copy_options::overwrite_existing, ec);
  }
  const bool ok = n && write_file(path, buf.data(), n);
  if (!ok) log::error("could not save the world in %s", dir_.c_str());
  return ok;
}

bool Storage::load(be_game_t& game, bool* damaged) const {
  const std::string path = dir_ + "/world.sav", bak = dir_ + "/world.bak";
  *damaged = false;
  std::error_code ec;
  if (fs::exists(path, ec)) {
    if (load_file(path, game)) return true;
    *damaged = true;
    fs::rename(path, dir_ + "/world.bad", ec);
    log::warn("world.sav is damaged or from another version; kept as world.bad");
  }
  return load_file(bak, game);
}

void Storage::save_settings(const bev_nav_t& nav) const {
  char b[400];
  int n = std::snprintf(b, sizeof(b), "speed %d\nbright %d\nvolume %d\nautosleep %d\nhelp %u\n", nav.speed, nav.bright,
                              nav.volume, nav.autosleep, nav.help_seen);
  for (const bev_run_t& r : nav.runs)  // one number: score, year, era and how it ended
    if (r.score) n += std::snprintf(b + n, sizeof(b) - static_cast<size_t>(n), "run %llu\n", pack_run(r));
  if (!write_file(dir_ + "/settings", b, static_cast<size_t>(n))) log::error("could not save the settings");
}

void Storage::load_settings(bev_nav_t& nav) const {
  std::ifstream f(dir_ + "/settings");
  std::string key;
  long long v;
  int runs = 0;
  while (f >> key >> v) {
    if (key == "speed" && v >= 0 && v <= 3) nav.speed = static_cast<int>(v);
    else if (key == "bright" && v >= 20 && v <= 100) nav.bright = static_cast<int>(v);
    else if (key == "volume" && v >= 0 && v <= 100) nav.volume = static_cast<int>(v);
    else if (key == "autosleep" && v >= 0 && v <= 2) nav.autosleep = static_cast<int>(v);
    else if (key == "help") nav.help_seen = static_cast<uint32_t>(v);
    else if (key == "run" && v > 0 && runs < BEV_NRUNS) nav.runs[runs++] = unpack_run(static_cast<unsigned long long>(v));
  }
}

}  // namespace beyond
