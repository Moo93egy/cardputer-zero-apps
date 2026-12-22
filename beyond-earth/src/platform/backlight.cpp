#include "platform/backlight.h"

#include <unistd.h>

#include <filesystem>
#include <fstream>

namespace beyond {

Backlight::Backlight() {
  namespace fs = std::filesystem;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator("/sys/class/backlight", ec)) {
    const std::string dir = e.path().string();
    int max = 0, now = 0;
    std::ifstream(dir + "/max_brightness") >> max;
    std::ifstream(dir + "/brightness") >> now;
    if (max <= 0 || access((dir + "/brightness").c_str(), W_OK) != 0) continue;
    path_ = dir + "/brightness";
    max_ = max;
    start_ = now > 0 ? now : max;
    break;
  }
}

Backlight::~Backlight() {
  if (last_ >= 0) write(start_);
}

void Backlight::set(int percent) { write(percent * max_ / 100 > 0 ? percent * max_ / 100 : 1); }
void Backlight::off() { write(0); }

void Backlight::write(int value) {
  if (path_.empty() || value == last_) return;
  std::ofstream(path_) << value;
  last_ = value;
}

}  // namespace beyond
