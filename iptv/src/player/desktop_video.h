#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct mpv_handle;

namespace smartzeros::player {

// mpv's picture in our own window on the desktop (tv/window.h), drawn on a thread of its own. mpv must run with
// vo=libmpv. mpv's own window always draws at the full size of the screen; this one draws at most 1280x720 and
// lets the display hardware enlarge it.
class DesktopVideo {
 public:
  ~DesktopVideo() { close(); }
  // Tries the sockets in turn; waits until the window is there. False with a reason if none works.
  bool open(mpv_handle* mpv, const std::vector<std::string>& sockets, std::string& error);
  // Before the player itself is destroyed.
  void close();
  // The desktop closed the window or went away.
  bool lost() const { return lost_; }
  // mpv ran out of graphics memory, which leaves pictures black: go on with a smaller window picture.
  void save_memory() { short_of_memory_ = true; }
  int pictures() const { return pictures_; }

 private:
  enum class Start { Waiting, Ready, Failed };
  void run(mpv_handle* mpv, std::vector<std::string> sockets);
  void draw(mpv_handle* mpv, const std::vector<std::string>& sockets);
  void answer(Start s, const std::string& error);

  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable changed_;
  Start start_ = Start::Waiting;
  std::string error_;
  bool wake_ = false;
  bool quit_ = false;
  std::atomic<bool> lost_{false};
  std::atomic<bool> short_of_memory_{false};
  std::atomic<int> pictures_{0};
};

}  // namespace smartzeros::player
