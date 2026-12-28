#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/widget.h"

namespace labdash {

// What the UI reads for one widget.
struct Snapshot {
  std::string name;
  std::string type;
  WidgetState state;
  std::vector<Action> actions;
  std::deque<double> history;   // the last metric values, oldest first
  int64_t updated_at = 0;       // unix seconds of the last finished poll, 0 = never
  int64_t since = 0;            // when the health last changed (unix seconds)
  bool loading = true;          // no poll finished yet
  bool busy = false;            // a poll or an action is running now
  std::string message;          // result of the last action
  int64_t message_at = 0;
};

// One line of the lab overview: something that needs a look, or (health Ok) a bit of good news.
struct OverviewRow {
  size_t widget = 0;   // index in the list of snapshots
  size_t line = 0;     // its line on the detail screen
  Health health = Health::Unknown;
  std::string text;
};
// Everything that is down, then what needs a look, then the highlights. A service with many
// problems shows the first ones and how many more there are.
std::vector<OverviewRow> overview_rows(const std::vector<Snapshot>& snaps, int64_t now, size_t per_service = 3);

using HttpFactory = std::function<std::unique_ptr<Http>()>;

// Runs every widget on its own thread so a slow host never blocks the others.
class Poller {
 public:
  Poller(std::vector<std::unique_ptr<Widget>> widgets, HttpFactory http);
  ~Poller();

  void start();
  void stop();

  size_t size() const { return slots_.size(); }
  // Copies the current state. Cheap enough to call every frame for the visible widgets.
  Snapshot snapshot(size_t i) const;
  // Increases each time any snapshot changes.
  uint64_t version() const { return shared_->version.load(); }

  void refresh(size_t i);
  void refresh_all();
  void run_action(size_t i, char key);

  static constexpr size_t kHistory = 120;

 private:
  struct Slot {
    std::unique_ptr<Widget> widget;
    mutable std::mutex mu;
    std::condition_variable cv;
    Snapshot snap;
    bool wake = false;
    char pending_action = 0;
    std::thread thread;
  };

  // Shared with the threads, which can outlive the Poller by one request when the app quits.
  struct Shared {
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> version{1};
  };

  static void loop(Slot& slot, std::shared_ptr<Shared> shared, std::unique_ptr<Http> http);
  void bump() { shared_->version.fetch_add(1); }

  std::vector<std::unique_ptr<Slot>> slots_;
  HttpFactory http_factory_;
  std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
};

}  // namespace labdash
