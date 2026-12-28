#pragma once

#include <cstdint>
#include <string>

namespace esp32flasher {

struct Settings {
  uint32_t speed = 460800;          // flashing, USB serial chips only
  uint32_t monitor_baud = 115200;
  bool monitor_after = true;        // open the serial monitor after flashing
  std::string last_dir;

  void load(const std::string& path);
  void save() const;

 private:
  std::string path_;
};

}  // namespace esp32flasher
