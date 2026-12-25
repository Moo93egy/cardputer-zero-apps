#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>

#include "core/log.h"

namespace zlc {

// Runs blocking work (network) on one background thread and hands the result back to the UI
// thread inside pump(). LVGL is touched on the UI thread only.
//
// Hardening over a plain worker:
//  - every job and every completion runs inside try/catch, so an exception is logged, never fatal;
//  - a screen passes an Alive token; results for a screen that is gone are dropped;
//  - the destructor never waits on a job forever (network calls have their own timeouts).
class Worker {
 public:
  using Alive = std::shared_ptr<bool>;
  static Alive make_alive() { return std::make_shared<bool>(true); }

  // `background`: gives way to everything else on the processor and the drives.
  explicit Worker(std::string name, bool background = false);
  ~Worker();
  Worker(const Worker&) = delete;
  Worker& operator=(const Worker&) = delete;

  // `work` runs on the worker thread and returns a value. `done` runs on the UI thread with it.
  // If `work` throws, `done` is not called and the error is logged.
  template <typename Work, typename Done>
  void run(Alive alive, Work work, Done done) {
    using R = std::invoke_result_t<Work>;
    ++pending_;
    post([this, alive = std::move(alive), work = std::move(work), done = std::move(done)]() mutable {
      std::shared_ptr<R> result;
      try {
        result = std::make_shared<R>(work());
      } catch (const std::exception& e) {
        log::error("%s: job failed: %s", name_.c_str(), e.what());
      } catch (...) {
        log::error("%s: job failed (unknown exception)", name_.c_str());
      }
      complete([this, alive = std::move(alive), done = std::move(done), result]() mutable {
        --pending_;
        if (result && alive && *alive) done(std::move(*result));
      });
    });
  }

  // Fire and forget: runs `work` on the worker, nothing comes back.
  void post_job(std::function<void()> work);

  // Call often on the UI thread.
  void pump();

  bool busy() const { return pending_ > 0; }

 private:
  void post(std::function<void()> task);
  void complete(std::function<void()> task);
  void loop();

  std::string name_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<std::function<void()>> tasks_;
  std::deque<std::function<void()>> done_;
  bool stopping_ = false;
  std::atomic<int> pending_{0};
  std::thread thread_;
};

}  // namespace zlc
