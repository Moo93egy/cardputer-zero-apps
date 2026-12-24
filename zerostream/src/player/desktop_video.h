#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct mpv_handle;
struct mpv_render_context;

namespace zerostream::player {

// Our own full-screen window on the desktop that runs on the monitor (tv/window.h), on a thread of its own. It is black
// until a player is attached, and again afterwards, so the desktop stays covered between two videos. mpv must run with
// vo=libmpv. mpv's own window always draws at the full size of the screen; this one draws at most 1280x720 and
// lets the display hardware enlarge it.
class DesktopVideo {
 public:
  ~DesktopVideo() { close(); }
  // Opens the window on the first socket that works, in the background. Does nothing while it is open or opening.
  void open(const std::vector<std::string>& sockets);
  // Waits until the window is there. False with a reason if it is not.
  bool wait(std::string& error);
  bool is_open();
  // It could not open, or the desktop closed it or went away. close() it before the next try.
  bool lost();
  void close();

  // mpv draws into the open window from now on. False with a reason if it cannot.
  bool attach(mpv_handle* mpv, std::string& error);
  // Back to black. Always before the player itself is destroyed. Nothing happens without a player.
  void detach();
  // mpv ran out of graphics memory, which leaves pictures black: go on with a smaller window picture.
  void save_memory() { short_of_memory_ = true; }
  // Shown since attach().
  int pictures() const { return pictures_; }

 private:
  enum class State { Closed, Opening, Open, Lost };
  void run(std::vector<std::string> sockets);
  void draw(const std::vector<std::string>& sockets, std::string& error);
  mpv_render_context* follow(mpv_render_context* render);

  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable changed_;
  // Under mutex_:
  State state_ = State::Closed;
  std::string error_;
  mpv_handle* wanted_ = nullptr;    // who should draw
  mpv_handle* attached_ = nullptr;  // who draws
  bool wake_ = false;
  bool quit_ = false;

  std::atomic<bool> short_of_memory_{false};
  std::atomic<int> pictures_{0};
};

}  // namespace zerostream::player
