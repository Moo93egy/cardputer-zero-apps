#include "media/probe.h"

#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <thread>
#include <vector>

#include "core/log.h"
#include "media/files.h"

namespace zlc::media {
namespace fs = std::filesystem;
namespace {

// Another file at the same place, or a changed one, gets another name.
std::string cache_base(const std::string& path, const std::string& cache_dir) {
  struct stat st {};
  if (stat(path.c_str(), &st) != 0) return {};
  const std::string all = path + "|" + std::to_string(st.st_size) + "|" + std::to_string(st.st_mtime);
  uint64_t h = 14695981039346656037ull;
  for (unsigned char c : all) h = (h ^ c) * 1099511628211ull;
  char name[24];
  std::snprintf(name, sizeof(name), "%016llx", static_cast<unsigned long long>(h));
  return cache_dir + "/" + name;
}

Facts read_facts(const std::string& base) {
  Facts f;
  std::ifstream in(base + ".json");
  if (!in) return f;
  std::stringstream ss;
  ss << in.rdbuf();
  const auto j = nlohmann::json::parse(ss.str(), nullptr, false);
  if (!j.is_object()) return f;
  try {
    f.duration_s = j.value("duration", 0.0);
    f.width = j.value("width", 0);
    f.height = j.value("height", 0);
    f.title = j.value("title", "");
    f.artist = j.value("artist", "");
    f.album = j.value("album", "");
    f.picture = j.value("picture", false);
    f.known = true;
  } catch (const std::exception&) {
    f = {};
  }
  return f;
}

}  // namespace

Facts known_facts(const std::string& path, const std::string& cache_dir) {
  const std::string base = cache_base(path, cache_dir);
  return base.empty() ? Facts{} : read_facts(base);
}

Facts probe(const std::string& path, const std::string& cache_dir, const std::atomic<bool>& stop, std::string* jpeg_file) {
  const std::string base = cache_base(path, cache_dir);
  if (base.empty()) return {};
  Facts f = read_facts(base);
  if (!f.known) {
    std::error_code ec;
    fs::create_directories(cache_dir, ec);
    char program[PATH_MAX];
    const ssize_t n = readlink("/proc/self/exe", program, sizeof program - 8);
    if (n <= 0) return {};
    std::strcpy(program + n, "-player");
    const pid_t pid = fork();
    if (pid < 0) return {};
    if (pid == 0) {
      const int null = open("/dev/null", O_RDWR);
      dup2(null, 0);
      dup2(null, 1);
      dup2(null, 2);
      execl(program, program, "--probe", path.c_str(), base.c_str(), static_cast<char*>(nullptr));
      _exit(127);
    }
    int status = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(25);
    while (waitpid(pid, &status, WNOHANG) == 0) {
      if (stop || std::chrono::steady_clock::now() > until) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
        if (stop) return {};
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    f = read_facts(base);
    if (!f.known) {
      // Remember that nothing comes of it, so it is not tried at every start.
      std::ofstream(base + ".json") << "{}";
      log::warn("no picture or facts from %s", base_name(path).c_str());
      f.known = true;
    }
  }
  if (jpeg_file) *jpeg_file = f.picture ? base + ".jpg" : "";
  return f;
}

void trim_cache(const std::string& cache_dir, size_t keep) {
  std::error_code ec;
  std::vector<std::pair<fs::file_time_type, fs::path>> all;
  for (fs::directory_iterator it(cache_dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e2;
    all.emplace_back(it->last_write_time(e2), it->path());
  }
  if (all.size() <= keep * 2) return;
  std::sort(all.begin(), all.end());
  for (size_t i = 0; i < all.size() - keep; ++i) fs::remove(all[i].second, ec);
}

}  // namespace zlc::media
