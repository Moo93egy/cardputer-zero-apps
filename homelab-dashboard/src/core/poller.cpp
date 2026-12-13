#include "core/poller.h"

#include <chrono>
#include <cmath>
#include <ctime>

namespace labdash {

Poller::Poller(std::vector<std::unique_ptr<Widget>> widgets, HttpFactory http) : http_factory_(std::move(http)) {
  for (auto& w : widgets) {
    auto slot = std::make_unique<Slot>();
    slot->snap.name = w->config().name;
    slot->snap.type = w->config().type;
    slot->widget = std::move(w);
    slots_.push_back(std::move(slot));
  }
}

Poller::~Poller() {
  stop();
  // The threads are detached and may still be inside a request, so their slots stay allocated.
  // This only happens when the app quits.
  for (auto& s : slots_) (void)s.release();
}

void Poller::start() {
  for (auto& s : slots_) {
    Slot* slot = s.get();
    // Each thread keeps its own HTTP client: libcurl handles are not shared and cookies stay per widget.
    slot->thread = std::thread(&Poller::loop, std::ref(*slot), shared_, http_factory_());
  }
}

void Poller::stop() {
  if (shared_->stop.exchange(true)) return;
  for (auto& s : slots_) {
    {
      std::lock_guard<std::mutex> lock(s->mu);
      s->wake = true;
    }
    s->cv.notify_all();
  }
  // A thread can sit in a request for up to its timeout. Detach instead of making the user wait.
  for (auto& s : slots_) {
    if (s->thread.joinable()) s->thread.detach();
  }
}

Snapshot Poller::snapshot(size_t i) const {
  const Slot& s = *slots_.at(i);
  std::lock_guard<std::mutex> lock(s.mu);
  return s.snap;
}

void Poller::refresh(size_t i) {
  Slot& s = *slots_.at(i);
  {
    std::lock_guard<std::mutex> lock(s.mu);
    s.wake = true;
  }
  s.cv.notify_all();
}

void Poller::refresh_all() {
  for (size_t i = 0; i < slots_.size(); ++i) refresh(i);
}

void Poller::run_action(size_t i, char key) {
  Slot& s = *slots_.at(i);
  {
    std::lock_guard<std::mutex> lock(s.mu);
    s.pending_action = key;
    s.wake = true;
    s.snap.message = "Working...";
    s.snap.message_at = std::time(nullptr);
  }
  bump();
  s.cv.notify_all();
}

void Poller::loop(Slot& slot, std::shared_ptr<Shared> shared, std::unique_ptr<Http> http) {
  auto bump = [&] { shared->version.fetch_add(1); };
  const int interval = slot.widget->config().interval_s;
  while (!shared->stop.load()) {
    char action = 0;
    {
      std::lock_guard<std::mutex> lock(slot.mu);
      action = slot.pending_action;
      slot.pending_action = 0;
      slot.snap.busy = true;
    }
    bump();

    std::string message;
    if (action) {
      try {
        message = slot.widget->run_action(*http, action);
      } catch (const std::exception& e) {
        message = std::string("Error: ") + e.what();
      }
    }

    WidgetState st;
    std::vector<Action> acts;
    try {
      st = slot.widget->fetch(*http);
      acts = slot.widget->actions(st);
    } catch (const std::exception& e) {
      st = error_state(std::string("Error: ") + e.what());
    }
    if (shared->stop.load()) return;

    {
      std::lock_guard<std::mutex> lock(slot.mu);
      if (!std::isnan(st.metric)) {
        slot.snap.history.push_back(st.metric);
        while (slot.snap.history.size() > kHistory) slot.snap.history.pop_front();
      }
      slot.snap.state = std::move(st);
      slot.snap.actions = std::move(acts);
      slot.snap.updated_at = std::time(nullptr);
      slot.snap.loading = false;
      slot.snap.busy = false;
      if (action) {
        slot.snap.message = message;
        slot.snap.message_at = std::time(nullptr);
      }
    }
    bump();

    std::unique_lock<std::mutex> lock(slot.mu);
    slot.cv.wait_for(lock, std::chrono::seconds(interval), [&] { return slot.wake || shared->stop.load(); });
    slot.wake = false;
  }
}

}  // namespace labdash
