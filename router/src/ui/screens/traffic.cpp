// The last minutes as a graph, and what happened.
#include <algorithm>
#include <cmath>

#include "ui/common.h"

namespace zerorouter::ui {
namespace {
constexpr int kLongest = 300, kShortest = 60;  // seconds

class TrafficScreen : public Screen {
 public:
  explicit TrafficScreen(App& app) : Screen(app), header_(root_, app.fonts, "Traffic") {
    const auto number = [&](int x, uint32_t c, const char* name) {
      lv_obj_t* mark = lv_obj_create(root_);
      lv_obj_remove_style_all(mark);
      lv_obj_set_pos(mark, x, 29), lv_obj_set_size(mark, 10, 3);
      lv_obj_set_style_bg_opa(mark, LV_OPA_COVER, 0);
      lv_obj_set_style_bg_color(mark, lv_color_hex(c), 0);
      lv_obj_set_pos(make_label(root_, app.fonts.small, color::kDim, name), x + 14, 23);
      lv_obj_t* v = make_label(root_, app.fonts.title, color::kText, "");
      lv_obj_set_pos(v, x, 36);
      return v;
    };
    down_ = number(8, color::kDown, "Download"), up_ = number(118, color::kUp, "Upload");
    lv_obj_set_pos(make_label(root_, app.fonts.small, color::kDim, "Answer time"), 228, 23);
    ping_ = make_label(root_, app.fonts.title, color::kText, "");
    lv_obj_set_pos(ping_, 228, 36);
    chart_ = lv_chart_create(root_);
    lv_obj_remove_style_all(chart_);
    lv_obj_set_pos(chart_, 8, 64);
    lv_obj_set_size(chart_, 262, 84);
    lv_chart_set_type(chart_, LV_CHART_TYPE_LINE);
    lv_chart_set_div_line_count(chart_, 3, 0);
    lv_obj_set_style_line_color(chart_, lv_color_hex(color::kCard), LV_PART_MAIN);
    lv_obj_set_style_line_width(chart_, 1, LV_PART_MAIN);
    lv_obj_set_style_line_width(chart_, 2, LV_PART_ITEMS);
    lv_obj_set_style_size(chart_, 0, 0, LV_PART_INDICATOR);
    a_ = lv_chart_add_series(chart_, lv_color_hex(color::kDown), LV_CHART_AXIS_PRIMARY_Y);
    b_ = lv_chart_add_series(chart_, lv_color_hex(color::kUp), LV_CHART_AXIS_PRIMARY_Y);
    for (size_t i = 0; i < 3; ++i) {
      scale_[i] = make_label(root_, app.fonts.small, color::kDim, "");
      lv_obj_set_pos(scale_[i], 275, 58 + static_cast<int>(i) * 41);
    }
    foot_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(foot_, 8, 153);
  }
  void on_show() override { load(); }
  void tick(uint32_t now) override {
    if (now - last_ >= 1000) load();
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc || k.key == Key::Enter) return app_.nav->pop(), true;
    const size_t n = app_.config["networks"].size() + 1;
    if (k.key == Key::Right || k.key == Key::Tab) return which_ = (which_ + 1) % n, load(), true;
    if (k.key == Key::Left) return which_ = (which_ + n - 1) % n, load(), true;
    return false;
  }

 private:
  void load() {
    last_ = app_.now;
    if (loading_) return;
    loading_ = true;
    app_.ask(alive_, {{"do", "history"}}, [this](json h) {
      app_.refresh(alive_, [this, h = std::move(h)](bool ok) {
        loading_ = false;
        if (ok && h.value("ok", false)) fill(h["series"]);
      });
    });
  }
  void fill(const json& all) {
    const auto& nets = app_.config["networks"];
    if (which_ > nets.size()) which_ = 0;
    const std::string id = which_ ? std::to_string(nets[which_ - 1]["id"].get<int>()) : "outside", name = which_ ? nets[which_ - 1]["name"].get<std::string>() : "Internet";
    header_.set_title(name);
    header_.set_hint(nets.empty() ? "" : "Left/Right: next");
    const json none = {{"in", json::array()}, {"out", json::array()}}, s = all.contains(id) ? all[id] : none;
    // Seen from a machine, "out of the Zero" is its download.
    const auto down = s[which_ ? "out" : "in"].get<std::vector<double>>(), up = s[which_ ? "in" : "out"].get<std::vector<double>>();
    double top = 0;
    const int seconds = std::clamp(static_cast<int>(down.size()), kShortest, kLongest), points = seconds / 2;
    lv_chart_set_point_count(chart_, static_cast<uint32_t>(points));
    const auto pairs = [&](const std::vector<double>& v) {
      std::vector<double> p(static_cast<size_t>(points), -1);
      for (int i = 0; i < points; ++i) {
        const int at = static_cast<int>(v.size()) - 2 * (points - i);
        if (at < 0) continue;
        p[static_cast<size_t>(i)] = (v[static_cast<size_t>(at)] + v[static_cast<size_t>(at + 1)]) / 2;
        top = std::max(top, p[static_cast<size_t>(i)]);
      }
      return p;
    };
    const auto d = pairs(down), u = pairs(up);
    double limit = 1e5 / 8;  // a round number above the highest point
    for (const double f : {1.0, 2.0, 5.0}) for (int e = 5; e < 11; ++e) if (const double x = f * std::pow(10.0, e) / 8; x >= top && (limit < top || x < limit)) limit = x;
    lv_chart_set_axis_range(chart_, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
    for (uint32_t i = 0; i < static_cast<uint32_t>(points); ++i) {
      const auto y = [&](double v) { return v < 0 ? LV_CHART_POINT_NONE : static_cast<int32_t>(v / limit * 1000); };
      lv_chart_set_series_value_by_id(chart_, a_, i, y(d[i]));
      lv_chart_set_series_value_by_id(chart_, b_, i, y(u[i]));
    }
    lv_chart_refresh(chart_);
    for (int i = 0; i < 3; ++i) lv_label_set_text(scale_[static_cast<size_t>(i)], i == 2 ? "0" : short_speed(limit * (2 - i) / 2).c_str());
    lv_label_set_text(down_, speed_text(down.empty() ? 0 : down.back()).c_str());
    lv_label_set_text(up_, speed_text(up.empty() ? 0 : up.back()).c_str());
    const json& o = app_.status["outside"]["online"];
    const std::string state = o["state"];
    lv_label_set_text(ping_, state == "yes" ? (std::to_string(o["ms"].get<int>()) + " ms").c_str() : state == "none" ? "none" : "-");
    lv_obj_set_style_text_color(ping_, lv_color_hex(state == "none" ? color::kBad : color::kText), 0);
    lv_label_set_text(foot_, app_.status["on"].get<bool>() ? (seconds < 120 ? "The last " + std::to_string(seconds) + " seconds" : "The last " + std::to_string(seconds / 60) + " minutes").c_str() : "The router is off");
  }

  Header header_;
  lv_obj_t *down_, *up_, *ping_, *chart_, *foot_;
  lv_obj_t* scale_[3];
  lv_chart_series_t *a_, *b_;
  size_t which_ = 0;
  uint32_t last_ = 0;
  bool loading_ = false;
};

class EventsScreen : public LiveList {
 public:
  explicit EventsScreen(App& app) : LiveList(app, "Events", "The newest first") {
    list_.set_empty_text("Nothing happened yet.");
    foot("Enter: the whole line");
  }

 protected:
  void refresh() override {
    app_.ask(alive_, {{"do", "events"}}, [this](json r) {
      loaded();
      if (!r.value("ok", false)) return;
      std::vector<ListView::Row> rows;
      texts_.clear();
      for (const auto& e : r["events"]) {
        const std::string kind = e["kind"], text = e["text"];
        ListView::Row row{text, clock_text(e["at"], "%H:%M"), false, 0, 0};
        row.icon = kind == "internet" ? Icon::Globe : kind == "port" ? Icon::Cable : kind == "power" ? Icon::Off : Icon::Machines;
        row.icon_color = kind == "internet" ? color::kInfo : kind == "new" ? color::kAccent : color::kDim;
        rows.push_back(row), texts_.push_back(clock_text(e["at"], "%d.%m. %H:%M:%S") + "\n" + text);
      }
      list_.set_rows(std::move(rows), true);
    });
  }
  void open(size_t i) override {
    if (i < texts_.size()) app_.show_text("Event", texts_[i]);
  }

 private:
  std::vector<std::string> texts_;
};
}  // namespace

std::unique_ptr<Screen> make_traffic_screen(App& app) { return std::make_unique<TrafficScreen>(app); }
std::unique_ptr<Screen> make_events_screen(App& app) { return std::make_unique<EventsScreen>(app); }

}  // namespace zerorouter::ui
