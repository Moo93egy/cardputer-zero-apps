#pragma once

#include <sys/types.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "media/json.h"
#include "media/models.h"

namespace zerostream::ext {

// The program that runs CloudStream extensions (runtime/), a Java process beside the app. It takes
// a lot of memory, so it only lives while it is needed: the first request starts it, and the app
// stops it when a video starts and when nothing asked for it for a while.
//
// Extensions are other people's programs. The process runs in a sandbox (bubblewrap) that hides
// the home folder and can write nothing. Without a working sandbox it does not start.
//
// Requests block (call them on a Worker). Safe to use from several threads.
class Host {
 public:
  // `data` is the folder with the extensions; `jars` are loaded at every start.
  explicit Host(std::string data) : data_(std::move(data)) {}
  virtual ~Host();
  Host(const Host&) = delete;
  Host& operator=(const Host&) = delete;

  // Which jars to load. Stops the process when they changed.
  virtual void set_jars(std::vector<std::string> jars);

  // Sends one request and waits for its answer. An answer with "ok": false becomes an error.
  virtual media::Result<json> request(json message, int timeout_ms = 95000);
  // What the jars hold: the answer to "load" of the running (or now started) process.
  virtual media::Result<json> loaded();

  void stop();
  // Kills it without waiting for a request that is under way (that one then fails). For quitting.
  void interrupt();
  // Stops it when the last request is this long ago. Never waits.
  void stop_if_idle(int seconds);
  bool running() const { return pid_ > 0; }

  // Can extensions run at all on this Zero? Empty: yes; otherwise what is missing.
  static std::string missing();
  static bool sandboxed();

 private:
  media::Result<bool> start_locked();
  media::Result<json> exchange_locked(json message, int timeout_ms);
  bool read_line_locked(std::string& line, int timeout_ms);
  void stop_locked();

  std::mutex mutex_;
  std::string data_;
  std::vector<std::string> jars_;
  json loaded_;
  std::atomic<pid_t> pid_{-1};
  int in_ = -1, out_ = -1;
  std::string buffer_;
  int next_id_ = 0;
  time_t used_ = 0;
};

}  // namespace zerostream::ext
