#include "core/worker.h"

#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace zlc {

Worker::Worker(std::string name, bool background)
    : name_(std::move(name)), thread_([this, background] {
        if (background) {
          const auto self = static_cast<id_t>(syscall(SYS_gettid));
          setpriority(PRIO_PROCESS, self, 15);
          syscall(SYS_ioprio_set, 1 /* one thread */, 0, 2 << 13 | 7 /* after the others */);
        }
        loop();
      }) {}

Worker::~Worker() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
    tasks_.clear();  // queued jobs are dropped; only the running one is finished
  }
  wake_.notify_all();
  if (thread_.joinable()) thread_.join();
}

void Worker::post(std::function<void()> task) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) return;
    tasks_.push_back(std::move(task));
  }
  wake_.notify_one();
}

void Worker::post_job(std::function<void()> work) {
  post([this, work = std::move(work)] {
    try {
      work();
    } catch (const std::exception& e) {
      log::error("%s: job failed: %s", name_.c_str(), e.what());
    } catch (...) {
      log::error("%s: job failed (unknown exception)", name_.c_str());
    }
  });
}

void Worker::complete(std::function<void()> task) {
  std::lock_guard<std::mutex> lock(mutex_);
  done_.push_back(std::move(task));
}

void Worker::loop() {
  for (;;) {
    std::function<void()> task;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [this] { return stopping_ || !tasks_.empty(); });
      if (stopping_) return;
      task = std::move(tasks_.front());
      tasks_.pop_front();
    }
    task();  // run() and post_job() wrap the user code in try/catch
  }
}

void Worker::pump() {
  std::deque<std::function<void()>> ready;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    ready.swap(done_);
  }
  for (auto& task : ready) {
    try {
      task();
    } catch (const std::exception& e) {
      log::error("%s: result handler failed: %s", name_.c_str(), e.what());
    } catch (...) {
      log::error("%s: result handler failed (unknown exception)", name_.c_str());
    }
  }
}

}  // namespace zlc
