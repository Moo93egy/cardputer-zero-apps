#include "core/poller.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>

#include "core/format.h"

namespace labdash {

std::vector<OverviewRow> overview_rows(const std::vector<Snapshot>& snaps, int64_t now, size_t per_service) {
  std::vector<OverviewRow> bad, good;
  for (size_t i = 0; i < snaps.size(); ++i) {
    const Snapshot& s = snaps[i];
    if (s.loading) continue;
    if (!s.state.error.empty()) {
      const int64_t age = now - s.since;
      bad.push_back({i, 0, Health::Down, s.state.error + (s.since > 0 && age >= 60 ? " · " + fmt::duration(age) : "")});
      continue;
    }
    std::vector<OverviewRow> own;
    for (size_t l = 0; l < s.state.lines.size(); ++l) {
      const Line& x = s.state.lines[l];
      if (x.health != Health::Warn && x.health != Health::Down) continue;
      own.push_back({i, l, x.health, x.label + (x.value.empty() ? "" : ": " + x.value)});
    }
    std::stable_sort(own.begin(), own.end(), [](const OverviewRow& a, const OverviewRow& b) { return a.health > b.health; });
    if (own.size() > per_service) {
      const OverviewRow first_hidden = own[per_service];
      const size_t more = own.size() - per_service;
      own.resize(per_service);
      own.push_back({i, first_hidden.line, first_hidden.health, "and " + std::to_string(more) + " more"});
    }
    // Some widgets only say it in the caption ("blocking paused").
    if (own.empty() && (s.state.health == Health::Warn || s.state.health == Health::Down)) {
      own.push_back({i, 0, s.state.health, s.state.value + (s.state.caption.empty() ? "" : " · " + s.state.caption)});
    }
    bad.insert(bad.end(), own.begin(), own.end());
    for (const Line& h : s.state.highlights) {
      good.push_back({i, 0, Health::Ok, h.label + (h.value.empty() ? "" : ": " + h.value)});
    }
  }
  std::stable_sort(bad.begin(), bad.end(), [](const OverviewRow& a, const OverviewRow& b) { return a.health > b.health; });
  bad.insert(bad.end(), good.begin(), good.end());
  return bad;
}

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
      if (slot.snap.loading || slot.snap.state.health != st.health) slot.snap.since = std::time(nullptr);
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
