#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "ext/host.h"
#include "source/extension.h"
#include "ui/app.h"

namespace {

// "zerostream --check-extensions <folder with .jar files>": can extensions run on this machine, and how
// fast and how big are they? For the tests and for bug reports.
int check_extensions(const std::string& folder) {
  using namespace zerostream;
  if (const std::string why = ext::Host::missing(); !why.empty()) {
    std::printf("cannot run extensions: %s\n", why.c_str());
    return 1;
  }
  std::vector<std::string> jars;
  std::error_code ec;
  const std::string dir = std::filesystem::canonical(folder, ec).string();
  for (const auto& f : std::filesystem::directory_iterator(dir, ec)) if (f.path().extension() == ".jar") jars.push_back(f.path().string());
  auto host = std::make_shared<ext::Host>(dir);
  host->set_jars(jars);
  const auto began = std::chrono::steady_clock::now();
  const auto took = [&began] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); };
  auto r = host->loaded();
  if (!r.ok()) {
    std::printf("did not start: %s\n", r.error.message.c_str());
    return 1;
  }
  std::printf("%.1f s: %zu files, %zu sources, %zu failed\n", took(), jars.size(), jarr(r.value, "providers").size(), jarr(r.value, "failed").size());
  for (const auto& p : jarr(r.value, "providers")) {
    source::Extension s(host, p);
    size_t titles = 0;
    std::string error;
    if (!s.sections().empty()) {
      auto home = s.home(0);
      error = home.error.message;
      for (const auto& row : home.value) titles += row.items.size();
    }
    std::printf("%.1f s: %s, %zu titles %s\n", took(), s.name().c_str(), titles, error.c_str());
  }
  std::ifstream status("/proc/meminfo");
  for (std::string line; std::getline(status, line);) if (line.rfind("MemAvailable", 0) == 0) std::printf("%s\n", line.c_str());
  return jarr(r.value, "failed").empty() ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::string(argv[1]) == "--check-extensions") return check_extensions(argv[2]);
  return zerostream::ui::run();
}
