// A black window over the desktop on the monitor for as long as the app wants the monitor. The video's own window opens in
// front of it, so the desktop never shows when that one closes, opens again, hangs or fails.
#pragma once

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "video/app.h"

namespace APP_NAMESPACE::tv {

class Curtain {
 public:
  ~Curtain() { close(); }
  // Tries the sockets in turn and waits until it is there, 3 s at most for each. False with a reason.
  bool open(const std::vector<std::string>& sockets, std::string& error);
  void close();
  bool is_open() const { return open_; }

 private:
  std::thread thread_;
  std::atomic<bool> open_{false}, quit_{false};
};

}  // namespace APP_NAMESPACE::tv
