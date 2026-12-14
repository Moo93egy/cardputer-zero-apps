// Resource graphs of a node or a guest (/rrddata), like the "Summary" charts of the web UI.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "pve/format.h"
#include "ui/app.h"

namespace proxzero::ui {
namespace {

struct Metric {
  const char* name;
  const char* a_name;
  const char* b_name;  // nullptr: one line
  bool node_only;
};

const Metric kMetrics[] = {
    {"CPU", "CPU", nullptr, false},
    {"Memory", "Used", "Total", false},
    {"Network", "In", "Out", false},
    {"Disk IO", "Read", "Write", false},
    {"Load", "Load", "IO wait %", true},
};
const char* kFrames[] = {"hour", "day", "week", "month", "year"};

class GraphScreen : public Screen {
 public:
  GraphScreen(App& app, std::string path, const std::string& title, bool is_node)
      : Screen(app), header_(root_, app.fonts, title), path_(std::move(path)), is_node_(is_node) {
    header_.set_hint("\xE2\x86\x90\xE2\x86\x92 metric  \xE2\x86\x91\xE2\x86\x93 time");
    tabs_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(tabs_, 4, 19);
    chart_ = lv_chart_create(root_);
    lv_obj_set_pos(chart_, 36, 36);
    lv_obj_set_size(chart_, 280, 112);
    lv_obj_set_style_bg_color(chart_, lv_color_hex(color::kPanel), 0);
    lv_obj_set_style_bg_opa(chart_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(chart_, lv_color_hex(0x2A323D), 0);
    lv_obj_set_style_border_width(chart_, 1, 0);
    lv_obj_set_style_radius(chart_, 2, 0);
    lv_obj_set_style_pad_all(chart_, 2, 0);
    lv_obj_set_style_line_color(chart_, lv_color_hex(0x2A323D), LV_PART_MAIN);
    lv_obj_set_style_line_width(chart_, 2, LV_PART_ITEMS);
    lv_obj_set_style_size(chart_, 0, 0, LV_PART_INDICATOR);  // no point dots
    lv_chart_set_type(chart_, LV_CHART_TYPE_LINE);
    lv_chart_set_div_line_count(chart_, 4, 0);
    lv_chart_set_update_mode(chart_, LV_CHART_UPDATE_MODE_SHIFT);
    a_ = lv_chart_add_series(chart_, lv_color_hex(color::kAccent), LV_CHART_AXIS_PRIMARY_Y);
    b_ = lv_chart_add_series(chart_, lv_color_hex(color::kInfo), LV_CHART_AXIS_PRIMARY_Y);
    top_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(top_, 2, 36);
    lv_obj_set_width(top_, 34);
    mid_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(mid_, 2, 84);
    lv_obj_set_width(mid_, 34);
    bottom_ = make_label(root_, app.fonts.small, color::kDim, "0");
    lv_obj_set_pos(bottom_, 2, 134);
    legend_ = make_label(root_, app.fonts.small, color::kText, "Loading...");
    lv_obj_set_pos(legend_, 4, 152);
    lv_obj_set_width(legend_, 312);
    lv_label_set_long_mode(legend_, LV_LABEL_LONG_MODE_CLIP);
    lv_label_set_recolor(legend_, true);
    draw_tabs();
  }

  void on_show() override { load(); }

  void tick(uint32_t now) override {
    // Refresh every minute (the hour view gains a point a minute).
    if (!loading_ && static_cast<int32_t>(now - next_) >= 0 && next_ != 0) load();
  }

  bool on_key(const KeyEvent& k) override {
    const int count = is_node_ ? 5 : 4;
    switch (k.key) {
      case Key::Esc: app_.nav->pop(); return true;
      case Key::Left: metric_ = (metric_ + count - 1) % count; draw_tabs(); draw(); return true;
      case Key::Right: metric_ = (metric_ + 1) % count; draw_tabs(); draw(); return true;
      case Key::Up: if (frame_ > 0) { --frame_; draw_tabs(); load(); } return true;
      case Key::Down: if (frame_ < 4) { ++frame_; draw_tabs(); load(); } return true;
      case Key::Tab: max_ = !max_; draw_tabs(); load(); return true;
      case Key::Char:
        if (k.ch >= '1' && k.ch <= '0' + count) { metric_ = k.ch - '1'; draw_tabs(); draw(); return true; }
        if (k.ch == 'r' || k.ch == 'R') { load(); return true; }
        if (k.ch == 'm' || k.ch == 'M') { max_ = !max_; draw_tabs(); load(); return true; }
        return false;
      default: return false;
    }
  }

 private:
  void draw_tabs() {
    const int count = is_node_ ? 5 : 4;
    std::string t;
    for (int i = 0; i < count; ++i) {
      if (i) t += "  ";
      t += i == metric_ ? std::string("#F5A623 ") + kMetrics[i].name + "#" : kMetrics[i].name;
    }
    t += std::string("   #8B95A3 ") + kFrames[frame_] + (max_ ? " max" : " avg") + "#";
    lv_label_set_recolor(tabs_, true);
    lv_label_set_text(tabs_, t.c_str());
  }

  void load() {
    if (loading_) return;
    loading_ = true;
    next_ = app_.now + 60000;
    auto c = app_.client;
    const std::string path = path_, frame = kFrames[frame_];
    const bool mx = max_;
    app_.poll->run(alive_, [c, path, frame, mx] { return c->rrd(path, frame, mx); },
                   [this](pve::Result<std::vector<pve::RrdPoint>> r) {
                     loading_ = false;
                     if (!r.ok()) {
                       points_.clear();
                       lv_label_set_text(legend_, ("Could not load: " + r.error.message).c_str());
                       return;
                     }
                     points_ = std::move(r.value);
                     draw();
                   });
  }

  // Values of the chosen metric; b empty for one line.
  void values(std::vector<double>& a, std::vector<double>& b, double& scale_max) const {
    a.clear();
    b.clear();
    scale_max = 0;
    for (const auto& p : points_) {
      switch (metric_) {
        case 0: a.push_back(p.cpu * 100); break;
        case 1: a.push_back(p.mem); b.push_back(p.maxmem); break;
        case 2: a.push_back(p.netin); b.push_back(p.netout); break;
        case 3: a.push_back(p.diskread); b.push_back(p.diskwrite); break;
        default: a.push_back(p.loadavg); b.push_back(p.iowait * 100); break;
      }
    }
    if (metric_ == 0) scale_max = 100;
  }

  std::string fmt_value(double v) const {
    if (std::isnan(v)) return "-";
    char buf[32];
    switch (metric_) {
      case 0: std::snprintf(buf, sizeof(buf), "%.1f%%", v); return buf;
      case 1: return fmt::bytes(v);
      case 2:
      case 3: return fmt::rate(v);
      default: std::snprintf(buf, sizeof(buf), "%.2f", v); return buf;
    }
  }

  std::string fmt_axis(double v) const {
    char buf[16];
    if (metric_ == 0) { std::snprintf(buf, sizeof(buf), "%.0f%%", v); return buf; }
    if (metric_ == 4) { std::snprintf(buf, sizeof(buf), "%.1f", v); return buf; }
    const char* units = "KMGT";
    double x = v;
    int u = -1;
    while (x >= 1000 && u < 3) { x /= (metric_ == 1 ? 1024 : 1000); ++u; }
    if (u < 0) std::snprintf(buf, sizeof(buf), "%.0f", x);
    else std::snprintf(buf, sizeof(buf), "%.0f%c", x, units[u]);
    return buf;
  }

  void draw() {
    std::vector<double> a, b;
    double scale = 0;
    values(a, b, scale);
    const Metric& m = kMetrics[metric_];
    const int n = static_cast<int>(a.size());
    lv_chart_set_point_count(chart_, static_cast<uint32_t>(std::max(n, 2)));
    double hi = 0;
    auto stats = [&](const std::vector<double>& v, double& last, double& avg, double& peak) {
      last = NAN, avg = 0, peak = 0;
      int c = 0;
      for (double x : v) {
        if (std::isnan(x)) continue;
        last = x, avg += x, peak = std::max(peak, x), ++c;
      }
      avg = c ? avg / c : NAN;
      if (!c) peak = NAN;
    };
    for (double x : a) if (!std::isnan(x)) hi = std::max(hi, x);
    // Memory: the total line is the scale; other pairs share one scale.
    for (double x : b) if (!std::isnan(x)) hi = std::max(hi, x);
    if (scale <= 0) scale = hi > 0 ? hi * 1.1 : 1;
    // lv_chart takes int32: map 0..scale onto 0..1000.
    lv_chart_set_axis_range(chart_, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
    auto put = [&](lv_chart_series_t* s, const std::vector<double>& v) {
      lv_chart_set_all_values(chart_, s, LV_CHART_POINT_NONE);
      for (int i = 0; i < n; ++i) {
        const double x = i < static_cast<int>(v.size()) ? v[static_cast<size_t>(i)] : NAN;
        lv_chart_set_series_value_by_id(chart_, s, static_cast<uint32_t>(i),
                                        std::isnan(x) ? LV_CHART_POINT_NONE : static_cast<int32_t>(std::lround(x / scale * 1000)));
      }
    };
    put(a_, a);
    if (m.b_name) put(b_, b);
    else lv_chart_set_all_values(chart_, b_, LV_CHART_POINT_NONE);
    lv_chart_hide_series(chart_, b_, m.b_name == nullptr);
    lv_chart_refresh(chart_);
    lv_label_set_text(top_, fmt_axis(scale).c_str());
    lv_label_set_text(mid_, fmt_axis(scale / 2).c_str());

    double la, aa, pa;
    stats(a, la, aa, pa);
    std::string text = std::string("#F5A623 ") + m.a_name + "# " + fmt_value(la) + " (avg " + fmt_value(aa) + ", peak " + fmt_value(pa) + ")";
    if (m.b_name) {
      double lb, ab, pb;
      stats(b, lb, ab, pb);
      text += std::string("  #4C9AFF ") + m.b_name + "# " + fmt_value(lb);
    }
    if (n == 0) text = "No data for this time frame";
    lv_label_set_text(legend_, text.c_str());
  }

  Header header_;
  std::string path_;
  bool is_node_;
  lv_obj_t* tabs_;
  lv_obj_t* chart_;
  lv_chart_series_t* a_;
  lv_chart_series_t* b_;
  lv_obj_t* top_;
  lv_obj_t* mid_;
  lv_obj_t* bottom_;
  lv_obj_t* legend_;
  std::vector<pve::RrdPoint> points_;
  int metric_ = 0;
  int frame_ = 0;
  bool max_ = false;
  bool loading_ = false;
  uint32_t next_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_graph_screen(App& app, const std::string& path, const std::string& title, bool is_node) {
  return std::make_unique<GraphScreen>(app, path, title, is_node);
}

}  // namespace proxzero::ui
