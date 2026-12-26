// Alarms and events from an OPC AE server. Enter shows one with all it says, A acknowledges an alarm.
#include <algorithm>
#include <cctype>

#include "platform/platform.h"
#include "ui/app.h"

namespace fieldrack::ui {

using namespace sim;

namespace {

uint32_t severity_color(int s) { return s >= 667 ? color::kBad : s >= 334 ? color::kWarn : color::kInfo; }

class EventsScreen : public Screen {
 public:
  EventsScreen(App& app, store::Entry e)
      : Screen(app), e_(std::move(e)), header_(root_, app.fonts, e_.profile.name), list_(root_, app.fonts, 0, kTop, 320, 114, 32),
        lines_(root_, app.fonts, 0, kTop, 320, 114, 14, true), keys_(root_, app.fonts) {
    lv_obj_t* strip = make_box(root_, 0, kHeaderH, platform::kScreenW, 17, color::kCard, 0);
    dot_ = make_box(strip, 8, 5, 7, 7, color::kStopped, 4);
    status_ = make_label(strip, app.fonts.small, color::kText, "");
    lv_obj_set_size(status_, platform::kScreenW - 26, lv_font_get_line_height(app.fonts.small));
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(status_, LV_ALIGN_LEFT_MID, 21, 0);
    lines_.set_visible(false);
  }

  void on_show() override { update(true); }

  void tick(uint32_t now) override {
    if (now - last_ < 200) return;
    last_ = now;
    update(false);
  }

  bool on_key(const KeyEvent& k) override {
    const bool on = live();
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Tab && on) {
      page_ = (page_ + 1) % 3;
      lines_.select(0);
      return update(true), true;
    }
    if (page_ != 0) {
      if (k.key == Key::Enter && lines_.size()) return app_.show_text("Line", {lines_.rows()[static_cast<size_t>(lines_.selected())].text}, false), true;
      return lines_.handle_key(k);
    }
    const auto i = static_cast<size_t>(list_.selected());
    if (k.key == Key::Enter) {
      if (i < events_.size()) app_.show_text(events_[i].alarm ? "Alarm" : "Event", events_[i].details, false);
      return true;
    }
    if (k.key == Key::Char && std::tolower(static_cast<unsigned char>(k.ch)) == 'a') return acknowledge(i), true;
    const bool used = list_.handle_key(k);
    keys();
    return used;
  }

 private:
  static constexpr int kTop = 38;

  bool live() const { return app_.runs(e_); }

  void update(bool force) {
    const bool on = live();
    if (!on) page_ = 0;
    const Status s = on ? app_.engine->status() : Status{Status::Level::Idle, "Stopped", {}};
    lv_obj_set_style_bg_color(dot_, lv_color_hex(level_color(s.level)), 0);
    if (s.text != lv_label_get_text(status_)) lv_label_set_text(status_, s.text.c_str());
    if (on != tabs_live_ || page_ != tabs_page_ || force) {
      header_.set_tabs(on ? std::vector<std::string>{"Events", "Log", "Details"} : std::vector<std::string>{}, page_);
      tabs_live_ = on, tabs_page_ = page_;
    }
    list_.set_visible(page_ == 0);
    lines_.set_visible(page_ != 0);
    if (page_ == 0) show_events(on, force);
    else show_lines(s, force);
    keys();
  }

  void show_events(bool on, bool force) {
    const uint64_t n = on ? app_.engine->event_count() : 0;
    if (n == seen_ && !force) return;
    seen_ = n;
    list_.set_empty_text(on ? "No events yet" : "Start it to see the events");
    // The newest is on top. Whoever looks at an older one keeps it.
    const int at = list_.selected();
    const Event now = at > 0 && static_cast<size_t>(at) < events_.size() ? events_[static_cast<size_t>(at)] : Event{};
    events_ = on ? app_.engine->events() : std::vector<Event>{};
    std::reverse(events_.begin(), events_.end());
    std::vector<ListView::Row> rows;
    for (const auto& e : events_) {
      ListView::Row r;
      r.text = e.message.empty() ? e.condition : e.message;
      r.sub = e.time + "  " + e.source + (e.alarm ? "  " + e.state : "");
      r.right = std::to_string(e.severity);
      r.right_color = severity_color(e.severity);
      r.icon = !e.alarm ? LV_SYMBOL_BULLET : e.can_ack ? LV_SYMBOL_WARNING : e.active ? LV_SYMBOL_BELL : LV_SYMBOL_OK;
      r.icon_color = !e.alarm ? color::kDim : e.active ? severity_color(e.severity) : color::kGood;
      rows.push_back(std::move(r));
    }
    list_.set_rows(std::move(rows));
    if (at > 0)
      for (size_t i = 0; i < events_.size(); ++i)
        if (events_[i].source == now.source && events_[i].condition == now.condition && (now.alarm || events_[i].details == now.details)) {
          list_.select(static_cast<int>(i));
          break;
        }
  }

  void show_lines(const Status& s, bool force) {
    std::vector<ListView::Row> rows;
    if (page_ == 2) {
      for (const auto& l : s.details) rows.push_back({l, ""});
      return lines_.set_rows(std::move(rows), true);
    }
    const uint64_t n = app_.engine->log.count();
    if (n == log_seen_ && !force) return;
    log_seen_ = n;
    const bool at_end = lines_.selected() + 1 >= lines_.size();
    for (const auto& l : app_.engine->log.lines()) rows.push_back({l, ""});
    lines_.set_rows(std::move(rows), true);
    if (at_end || force) lines_.select(lines_.size() - 1);
  }

  void keys() {
    const auto i = static_cast<size_t>(list_.selected());
    const int kind = page_ != 0 ? 1 : i >= events_.size() ? 2 : events_[i].can_ack ? 3 : 4;
    if (kind == shown_keys_) return;
    shown_keys_ = kind;
    if (kind == 1) keys_.set({{"Tab", "next page"}, {"Enter", "full line"}, {"Esc", "back"}});
    if (kind == 2) keys_.set({{"Esc", "back"}});
    if (kind == 3) keys_.set({{"Enter", "all of it"}, {"A", "acknowledge"}, {"Tab", "log"}, {"Esc", "back"}});
    if (kind == 4) keys_.set({{"Enter", "all of it"}, {"Tab", "log"}, {"Esc", "back"}});
  }

  void acknowledge(size_t i) {
    if (i >= events_.size() || !live()) return;
    const Event e = events_[i];
    if (!e.can_ack) return app_.info(e.alarm ? "Somebody has acknowledged it already" : "Only alarms can be acknowledged");
    app_.confirm("Acknowledge this alarm?", e.source + ": " + e.message + ". The real system then shows it as seen, by " + (e_.profile.user.empty() ? "FieldRack" : e_.profile.user) + ".", [this, e] {
      if (!live()) return;
      if (const std::string bad = app_.engine->acknowledge(e, ""); !bad.empty()) app_.error(bad);
    }, true);
  }

  store::Entry e_;
  Header header_;
  ListView list_, lines_;
  KeyBar keys_;
  lv_obj_t *dot_, *status_;
  std::vector<Event> events_;
  int page_ = 0, tabs_page_ = -1, shown_keys_ = 0;
  bool tabs_live_ = false;
  uint32_t last_ = 0;
  uint64_t seen_ = 0, log_seen_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_events_screen(App& app, const store::Entry& e) { return std::make_unique<EventsScreen>(app, e); }

}  // namespace fieldrack::ui
