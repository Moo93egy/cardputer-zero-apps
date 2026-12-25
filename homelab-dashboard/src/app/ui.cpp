#include "app/ui.h"

#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

#include "app/platform.h"
#include "app/theme.h"
#include "core/format.h"

namespace labdash::app {
namespace {

constexpr int kHeaderH = 18;
constexpr int kGap = 2;
constexpr int kGridCols = 2;
constexpr int kGridRows = 3;
constexpr int kListRowH = 21;
constexpr int kDetailRowH = 16;
constexpr int kOverCellH = 30;
constexpr int kOverRowH = 14;
constexpr int kOverRows = 5;

const lv_font_t* load_font(const std::string& path, uint32_t size, const lv_font_t* fallback) {
  lv_font_t* f = lv_freetype_font_create(path.c_str(), LV_FREETYPE_FONT_RENDER_MODE_BITMAP, size,
                                         LV_FREETYPE_FONT_STYLE_NORMAL);
  if (!f) {
    std::fprintf(stderr, "font %s not loaded, using the built-in font\n", path.c_str());
    return fallback;
  }
  f->fallback = fallback;  // LV_SYMBOL icons come from Montserrat
  return f;
}

std::string clock_text() {
  const std::time_t now = std::time(nullptr);
  std::tm t{};
  localtime_r(&now, &t);
  char buf[8];
  std::snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
  return buf;
}

// The first IPv4 address that is not loopback, for the SSH hint on the setup screen.
std::string local_ip() {
  ifaddrs* list = nullptr;
  if (getifaddrs(&list) != 0) return "";
  std::string ip;
  for (ifaddrs* a = list; a; a = a->ifa_next) {
    if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || (a->ifa_flags & IFF_LOOPBACK)) continue;
    char buf[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(a->ifa_addr)->sin_addr, buf, sizeof(buf));
    ip = buf;
    break;
  }
  freeifaddrs(list);
  return ip;
}

}  // namespace

Fonts load_fonts(const std::string& assets_dir) {
  Fonts f;
  const std::string reg = assets_dir + "/fonts/DejaVuSansCondensed.ttf";
  const std::string bold = assets_dir + "/fonts/DejaVuSansCondensed-Bold.ttf";
  f.small = load_font(reg, 12, &lv_font_montserrat_12);
  f.normal = load_font(reg, 13, &lv_font_montserrat_14);
  f.bold = load_font(bold, 13, &lv_font_montserrat_14);
  f.big = load_font(bold, 18, &lv_font_montserrat_16);
  return f;
}

Ui::Ui(const Fonts& fonts, const AppConfig& cfg, Poller* poller, bool demo)
    : fonts_(fonts), cfg_(cfg), poller_(poller), demo_(demo) {
  list_layout_ = cfg.layout == "list";
  dark_ = cfg.dark;
  view_ = home_ = cfg.overview ? View::Overview : View::Dashboard;
}

Ui::Ui(const Fonts& fonts, SetupInfo setup) : fonts_(fonts), setup_(std::move(setup)) { view_ = View::Setup; }

void Ui::show(View v, size_t selected) {
  view_ = v;
  if (poller_ && poller_->size()) selected_ = std::min(selected, poller_->size() - 1);
  detail_row_ = 0;
  graph_row_ = 0;
  over_sel_ = 0;
  dirty_ = true;
  tick();
}

size_t Ui::per_page() const {
  if (list_layout_) return static_cast<size_t>((kScreenH - kHeaderH) / kListRowH);
  return kGridCols * kGridRows;
}

size_t Ui::pages() const {
  const size_t n = poller_ ? poller_->size() : 0;
  return std::max<size_t>(1, (n + per_page() - 1) / per_page());
}

lv_color_t Ui::health_color(Health h) const {
  const Palette p = palette(dark_);
  switch (h) {
    case Health::Ok: return p.ok;
    case Health::Warn: return p.warn;
    case Health::Down: return p.down;
    default: return p.unknown;
  }
}

lv_obj_t* Ui::label(lv_obj_t* parent, const std::string& text, const lv_font_t* font, lv_color_t color) {
  lv_obj_t* l = lv_label_create(parent);
  lv_label_set_text(l, text.c_str());
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  return l;
}

void Ui::open_services(bool add) {
  const int others = static_cast<int>(cfg_.widgets.size()) - cfg_.services;
  wizard_ = std::make_unique<Wizard>(fonts_, dark_, demo_ ? 0 : std::max(0, others), add);
  dirty_ = true;
}

void Ui::show_services(Wizard::View v, const std::string& type) {
  if (!wizard_) open_services(false);
  wizard_->demo_view(v, type);
  dirty_ = true;
  tick();
}

void Ui::tick() {
  if (wizard_ && wizard_->tick()) dirty_ = true;
  if (poller_) {
    const uint64_t v = poller_->version();
    if (v != seen_version_) {
      seen_version_ = v;
      snaps_.resize(poller_->size());
      for (size_t i = 0; i < poller_->size(); ++i) snaps_[i] = poller_->snapshot(i);
      rows_ = overview_rows(snaps_, std::time(nullptr));
      dirty_ = true;
    }
  }
  const int64_t sec = std::time(nullptr);
  if (sec != last_second_) {  // clock, "updated 12s ago", message timeouts
    last_second_ = sec;
    dirty_ = true;
  }
  if (confirm_key_ && tick_ms() > confirm_until_) {
    confirm_key_ = 0;
    dirty_ = true;
  }
  if (dirty_) {
    dirty_ = false;
    render();
  }
}

void Ui::render() {
  const Palette p = palette(dark_);
  lv_obj_t* scr = lv_screen_active();
  if (wizard_) {
    wizard_->render(scr);
    return;
  }
  lv_obj_clean(scr);
  lv_obj_set_style_bg_color(scr, p.bg, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  switch (view_) {
    case View::Setup: render_setup(scr); break;
    case View::Help: render_help(scr); break;
    case View::Detail: render_detail(scr); break;
    case View::Graphs: render_graphs(scr); break;
    case View::Overview:
      render_header(scr);
      render_overview(scr);
      break;
    case View::Dashboard:
      render_header(scr);
      if (list_layout_) render_list(scr);
      else render_grid(scr);
      break;
  }
}

void Ui::render_header(lv_obj_t* parent) {
  const Palette p = palette(dark_);
  lv_obj_t* bar = box(parent, 0, 0, kScreenW, kHeaderH, p.header);
  lv_obj_t* t = label(bar, demo_ ? cfg_.title + " (demo)" : cfg_.title, fonts_.bold, p.text);
  lv_obj_align(t, LV_ALIGN_LEFT_MID, 5, 0);

  int counts[4] = {0, 0, 0, 0};
  for (const Snapshot& s : snaps_) counts[static_cast<int>(s.loading ? Health::Unknown : s.state.health)]++;
  // Right side: clock and page; middle: health counts.
  lv_obj_t* clk = label(bar, clock_text(), fonts_.bold, p.text);
  lv_obj_align(clk, LV_ALIGN_RIGHT_MID, -5, 0);
  if (view_ == View::Dashboard && pages() > 1) {
    lv_obj_t* pg = label(bar, std::to_string(page() + 1) + "/" + std::to_string(pages()), fonts_.small, p.dim);
    lv_obj_align_to(pg, clk, LV_ALIGN_OUT_LEFT_MID, -8, 0);
  }
  int x = 150;
  const Health order[] = {Health::Ok, Health::Warn, Health::Down};
  for (Health h : order) {
    const int n = counts[static_cast<int>(h)];
    if (n == 0 && h != Health::Ok) continue;
    lv_obj_t* dot = box(bar, x, 6, 7, 7, health_color(h), LV_RADIUS_CIRCLE);
    (void)dot;
    lv_obj_t* c = label(bar, std::to_string(n), fonts_.bold, p.text);
    lv_obj_set_pos(c, x + 10, 1);
    x += 10 + static_cast<int>(std::to_string(n).size()) * 8 + 8;
  }
}

void Ui::plot(lv_obj_t* parent, int x, int y, int w, int h, const std::vector<double>& points, double lo, double hi,
              lv_color_t color) {
  if (points.size() < 2 || std::isnan(lo) || std::isnan(hi)) return;
  const double span = hi - lo > 1e-9 ? hi - lo : 1;
  for (size_t i = 0; i < points.size();) {
    if (std::isnan(points[i])) {
      ++i;
      continue;
    }
    size_t end = i;
    while (end < points.size() && !std::isnan(points[end])) ++end;
    const size_t n = std::max<size_t>(2, end - i);  // a single point becomes a dot
    auto* pts = static_cast<lv_point_precise_t*>(lv_malloc(sizeof(lv_point_precise_t) * n));
    for (size_t j = 0; j < n; ++j) {
      const size_t k = std::min(i + j, end - 1);
      const double v = std::clamp((points[k] - lo) / span, 0.0, 1.0);
      pts[j].x = static_cast<lv_value_precise_t>(k * static_cast<size_t>(w - 1) / (points.size() - 1));
      pts[j].y = static_cast<lv_value_precise_t>(h - 1 - v * (h - 1));
    }
    if (end - i == 1) pts[1].x += 1;
    lv_obj_t* line = lv_line_create(parent);
    lv_line_set_points(line, pts, static_cast<uint32_t>(n));
    lv_obj_set_pos(line, x, y);
    lv_obj_set_style_line_width(line, 1, 0);
    lv_obj_set_style_line_color(line, color, 0);
    // The points must live as long as the line.
    lv_obj_add_event_cb(line, [](lv_event_t* e) { lv_free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, pts);
    i = end;
  }
}

size_t Ui::overview_cells() const { return std::min<size_t>(snaps_.size(), overview_cols() * 2); }

// The whole lab on one screen: a cell per service on top, what needs a look below.
void Ui::render_overview(lv_obj_t* parent) {
  const Palette p = palette(dark_);
  const size_t cells = overview_cells(), cols = overview_cols();
  if (over_sel_ >= cells + rows_.size()) over_sel_ = cells + rows_.size() ? cells + rows_.size() - 1 : 0;
  const int cw = (kScreenW - kGap * (static_cast<int>(cols) + 1)) / static_cast<int>(cols);
  const bool more = snaps_.size() > cells;  // the last cell leads to the tiles
  for (size_t i = 0; i < cells; ++i) {
    const int x = kGap + static_cast<int>(i % cols) * (cw + kGap);
    const int y = kHeaderH + kGap + static_cast<int>(i / cols) * (kOverCellH + kGap);
    const bool sel = i == over_sel_;
    lv_obj_t* cell = box(parent, x, y, cw, kOverCellH, sel ? p.tile_sel : p.tile, 3);
    if (sel) {
      lv_obj_set_style_border_color(cell, p.border_sel, 0);
      lv_obj_set_style_border_width(cell, 1, 0);
    }
    if (more && i + 1 == cells) {
      Health h = Health::Unknown;
      for (size_t k = i; k < snaps_.size(); ++k)
        if (!snaps_[k].loading) h = worst(h, snaps_[k].state.health);
      box(cell, 0, 0, 3, kOverCellH, health_color(h), 0);
      lv_obj_t* l = label(cell, "+" + std::to_string(snaps_.size() - i) + " more", fonts_.bold, p.text);
      lv_obj_align(l, LV_ALIGN_LEFT_MID, 8, 0);
      continue;
    }
    const Snapshot& s = snaps_[i];
    const Health h = s.loading ? Health::Unknown : s.state.health;
    box(cell, 0, 0, 3, kOverCellH, health_color(h), 0);
    lv_obj_t* name = label(cell, s.name, fonts_.small, p.dim);
    one_line(name, cw - 11);
    lv_obj_set_pos(name, 7, 1);
    lv_obj_t* value = label(cell, s.loading ? "..." : s.state.value, fonts_.bold, h == Health::Down ? p.down : p.text);
    one_line(value, cw - 11);
    lv_obj_set_pos(value, 7, 14);
  }

  int down = 0, warn = 0, loading = 0;
  for (const Snapshot& s : snaps_) {
    if (s.loading) ++loading;
    else if (s.state.health == Health::Down) ++down;
    else if (s.state.health == Health::Warn) ++warn;
  }
  const int top = kHeaderH + kGap + 2 * (kOverCellH + kGap);
  std::string title;
  if (down) title = std::to_string(down) + " down";
  if (warn) title += (down ? ", " : "") + std::to_string(warn) + (warn == 1 ? " needs a look" : " need a look");
  if (title.empty()) title = loading ? "Connecting..." : "All good";
  lv_obj_t* t = label(parent, title, fonts_.bold, down ? p.down : warn ? p.warn : loading ? p.dim : p.ok);
  lv_obj_set_pos(t, 6, top - 1);

  const size_t row = over_sel_ >= cells ? over_sel_ - cells : 0;
  const size_t first = row >= kOverRows ? row - kOverRows + 1 : 0;
  if (rows_.size() > kOverRows) {
    const std::string range = std::to_string(first + 1) + "-" + std::to_string(std::min(rows_.size(), first + kOverRows)) + " of " + std::to_string(rows_.size());
    lv_obj_t* r = label(parent, range, fonts_.small, p.dim);
    lv_obj_align(r, LV_ALIGN_TOP_RIGHT, -6, top);
  }
  for (size_t k = 0; k < kOverRows && first + k < rows_.size(); ++k) {
    const OverviewRow& r = rows_[first + k];
    const int y = top + 15 + static_cast<int>(k) * kOverRowH;
    if (over_sel_ >= cells && first + k == row) box(parent, 2, y, kScreenW - 4, kOverRowH, p.tile_sel, 3);
    box(parent, 7, y + 4, 6, 6, health_color(r.health), LV_RADIUS_CIRCLE);
    lv_obj_t* n = label(parent, snaps_[r.widget].name, fonts_.small, p.dim);
    one_line(n, 72);
    lv_obj_set_pos(n, 18, y);
    lv_obj_t* v = label(parent, r.text, fonts_.small, p.text);
    one_line(v, kScreenW - 94 - 6);
    lv_obj_set_pos(v, 94, y);
  }
}

std::vector<Graph> Ui::graphs_of(size_t i) const {
  const Snapshot& s = snaps_.at(i);
  if (!s.state.graphs.empty() || s.history.size() < 3) return s.state.graphs;
  Graph g;
  g.label = s.state.metric_label.empty() ? s.name : s.state.metric_label;
  const int step = i < cfg_.widgets.size() ? cfg_.widgets[i].interval_s : 30;
  g.span = fmt::duration(static_cast<int64_t>(s.history.size() - 1) * step);
  g.points.assign(s.history.begin(), s.history.end());
  return {g};
}

void Ui::render_graphs(lv_obj_t* parent) {
  const Palette p = palette(dark_);
  if (selected_ >= snaps_.size()) return;
  render_service_bar(parent, snaps_[selected_]);
  const std::vector<Graph> graphs = graphs_of(selected_);
  constexpr int kTop = 22, kFoot = 16, kPlotH = 46;
  const int each = (kScreenH - kTop - kFoot) / 2;
  if (graph_row_ + 2 > graphs.size()) graph_row_ = graphs.size() > 2 ? graphs.size() - 2 : 0;
  if (graphs.empty()) {
    lv_obj_t* l = label(parent, "No history yet", fonts_.normal, p.dim);
    lv_obj_center(l);
  }
  for (size_t k = 0; k < 2 && graph_row_ + k < graphs.size(); ++k) {
    const Graph& g = graphs[graph_row_ + k];
    const int y = kTop + static_cast<int>(k) * each;
    double lo = NAN, hi = NAN, last = NAN;
    for (double v : g.points) {
      if (std::isnan(v)) continue;
      lo = std::isnan(lo) ? v : std::min(lo, v);
      hi = std::isnan(hi) ? v : std::max(hi, v);
      last = v;
    }
    auto text = [&](double v) {
      if (std::isnan(v)) return std::string("-");
      const std::string n = std::fabs(v) >= 1000 ? fmt::count(v) : fmt::text(json(std::round(v * 10) / 10));
      return n + (g.unit.empty() || g.unit == "%" ? g.unit : " " + g.unit);
    };
    lv_obj_t* right = label(parent, "low " + text(lo) + "  high " + text(hi), fonts_.small, p.dim);
    lv_obj_align(right, LV_ALIGN_TOP_RIGHT, -6, y);
    lv_obj_t* name = label(parent, g.label + "  " + text(last), fonts_.bold, p.text);
    one_line(name, 176);
    lv_obj_set_pos(name, 6, y - 1);
    lv_obj_t* area = box(parent, 6, y + 15, kScreenW - 12, kPlotH, p.tile, 2);
    // A fixed scale for percentages of a whole; otherwise from zero, or around the values when
    // they stay far from zero (a room at 21 degrees).
    double from = 0, to = std::isnan(g.top) ? hi : g.top;
    if (std::isnan(g.top)) {
      if (lo < 0 || (hi > 0 && lo > hi * 0.6)) {
        const double pad = std::max((hi - lo) * 0.15, std::fabs(hi) * 0.01);
        from = lo - pad;
        to = hi + pad;
      } else {
        to = hi * 1.05;
      }
    }
    plot(area, 2, 2, kScreenW - 16, kPlotH - 4, g.points, from, to, p.border_sel);
  }
  lv_obj_t* foot = box(parent, 0, kScreenH - kFoot, kScreenW, kFoot, p.header);
  std::string text = "G or Esc back";
  if (!graphs.empty()) text = "Last " + graphs[graph_row_].span + "  ·  " + text;
  if (graphs.size() > 2) {
    text += "  ·  \xE2\x86\x91\xE2\x86\x93 " + std::to_string(graph_row_ + 1) + "-" + std::to_string(graph_row_ + 2) + " of " + std::to_string(graphs.size());
  }
  lv_obj_t* f = label(foot, text, fonts_.small, p.dim);
  lv_obj_align(f, LV_ALIGN_LEFT_MID, 5, 0);
}

void Ui::render_grid(lv_obj_t* parent) {
  const Palette p = palette(dark_);
  const int tile_w = (kScreenW - kGap * (kGridCols + 1)) / kGridCols;
  const int tile_h = (kScreenH - kHeaderH - kGap * (kGridRows + 1)) / kGridRows;
  const size_t first = page() * per_page();
  for (size_t k = 0; k < per_page() && first + k < snaps_.size(); ++k) {
    const size_t i = first + k;
    const Snapshot& s = snaps_[i];
    const int col = static_cast<int>(k % kGridCols), row = static_cast<int>(k / kGridCols);
    const int x = kGap + col * (tile_w + kGap);
    const int y = kHeaderH + kGap + row * (tile_h + kGap);
    const bool sel = i == selected_;
    lv_obj_t* tile = box(parent, x, y, tile_w, tile_h, sel ? p.tile_sel : p.tile, 4);
    if (sel) {
      lv_obj_set_style_border_color(tile, p.border_sel, 0);
      lv_obj_set_style_border_width(tile, 1, 0);
    }
    const Health h = s.loading ? Health::Unknown : s.state.health;
    box(tile, 0, 0, 3, tile_h, health_color(h), 0);

    lv_obj_t* name = label(tile, s.name, fonts_.small, p.dim);
    one_line(name, tile_w - 30);
    lv_obj_set_pos(name, 8, 2);
    if (s.busy) {
      lv_obj_t* b = label(tile, LV_SYMBOL_REFRESH, &lv_font_montserrat_12, p.dim);
      lv_obj_align(b, LV_ALIGN_TOP_RIGHT, -4, 2);
    }

    // The service's own history when it has one, else the values since LabDash started.
    std::vector<double> recent = s.state.graphs.empty()
        ? std::vector<double>(s.history.end() - static_cast<long>(std::min<size_t>(s.history.size(), 20)), s.history.end())
        : downsample(s.state.graphs[0].points, 40);
    const bool spark = recent.size() >= 3 && !s.loading && s.state.error.empty();
    lv_obj_t* value = label(tile, s.loading ? "..." : s.state.value, fonts_.big, h == Health::Down ? p.down : p.text);
    one_line(value, tile_w - 12 - (spark ? 44 : 0));
    lv_obj_set_pos(value, 8, 14);

    lv_obj_t* cap = label(tile, s.loading ? "connecting" : s.state.caption, fonts_.small, p.dim);
    one_line(cap, tile_w - 12);
    lv_obj_set_pos(cap, 8, tile_h - 16);

    if (spark) {
      // A small line of the last values, scaled to its own min and max.
      double lo = NAN, hi = NAN;
      for (double v : recent) {
        if (std::isnan(v)) continue;
        lo = std::isnan(lo) ? v : std::min(lo, v);
        hi = std::isnan(hi) ? v : std::max(hi, v);
      }
      plot(tile, tile_w - 45, 18, 40, 14, recent, lo, hi, health_color(h == Health::Unknown ? Health::Ok : h));
    }
  }
  if (snaps_.empty()) {
    lv_obj_t* l = label(parent, "No widgets in the config.", fonts_.normal, p.dim);
    lv_obj_center(l);
  }
}

void Ui::render_list(lv_obj_t* parent) {
  const Palette p = palette(dark_);
  const size_t first = page() * per_page();
  for (size_t k = 0; k < per_page() && first + k < snaps_.size(); ++k) {
    const size_t i = first + k;
    const Snapshot& s = snaps_[i];
    const int y = kHeaderH + 1 + static_cast<int>(k) * kListRowH;
    const bool sel = i == selected_;
    lv_obj_t* row = box(parent, 2, y, kScreenW - 4, kListRowH - 1, sel ? p.tile_sel : p.tile, 3);
    if (sel) {
      lv_obj_set_style_border_color(row, p.border_sel, 0);
      lv_obj_set_style_border_width(row, 1, 0);
    }
    const Health h = s.loading ? Health::Unknown : s.state.health;
    box(row, 0, 0, 3, kListRowH - 1, health_color(h), 0);
    lv_obj_t* name = label(row, s.name, fonts_.bold, p.text);
    one_line(name, 88);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_t* value = label(row, s.loading ? "..." : s.state.value, fonts_.bold, h == Health::Down ? p.down : p.text);
    one_line(value, 100);
    lv_obj_align(value, LV_ALIGN_LEFT_MID, 100, 0);
    lv_obj_t* cap = label(row, s.loading ? "connecting" : s.state.caption, fonts_.small, p.dim);
    one_line(cap, kScreenW - 4 - 206);
    lv_obj_align(cap, LV_ALIGN_LEFT_MID, 204, 0);
  }
}

void Ui::render_service_bar(lv_obj_t* parent, const Snapshot& s) {
  const Palette p = palette(dark_);
  const Health h = s.loading ? Health::Unknown : s.state.health;
  lv_obj_t* bar = box(parent, 0, 0, kScreenW, 20, p.header);
  box(bar, 0, 0, 4, 20, health_color(h));
  lv_obj_t* name = label(bar, s.name, fonts_.bold, p.text);
  one_line(name, 150);
  lv_obj_align(name, LV_ALIGN_LEFT_MID, 9, 0);
  lv_obj_t* val = label(bar, s.loading ? "..." : s.state.value, fonts_.bold, h == Health::Down ? p.down : p.text);
  one_line(val, 150);
  lv_obj_set_style_text_align(val, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(val, LV_ALIGN_RIGHT_MID, -5, 0);
}

void Ui::render_detail(lv_obj_t* parent) {
  const Palette p = palette(dark_);
  if (selected_ >= snaps_.size()) return;
  const Snapshot& s = snaps_[selected_];
  render_service_bar(parent, s);

  const std::string sub = s.loading ? "Connecting..." : !s.state.error.empty() ? s.state.error : s.state.caption;
  lv_obj_t* cap = label(parent, sub, fonts_.small, s.state.error.empty() ? p.dim : p.down);
  one_line(cap, kScreenW - 10);
  lv_obj_set_pos(cap, 5, 21);

  const int top = 37, footer_h = 16;
  const int rows = (kScreenH - top - footer_h) / kDetailRowH;
  const auto& lines = s.state.lines;
  if (detail_row_ >= lines.size()) detail_row_ = lines.empty() ? 0 : lines.size() - 1;
  size_t first = 0;
  if (detail_row_ >= static_cast<size_t>(rows)) first = detail_row_ - rows + 1;
  bool selected_cut = false;  // the selected value does not fit: the footer shows it in full
  for (int r = 0; r < rows && first + r < lines.size(); ++r) {
    const size_t i = first + r;
    const Line& l = lines[i];
    const int y = top + r * kDetailRowH;
    if (i == detail_row_) box(parent, 2, y, kScreenW - 4, kDetailRowH, p.tile_sel, 3);
    box(parent, 7, y + 5, 6, 6, health_color(l.health), LV_RADIUS_CIRCLE);
    // Label left, value right; the label gets what the value leaves.
    lv_obj_t* v = label(parent, l.value, fonts_.small, p.text);
    lv_point_t size;
    lv_text_get_size(&size, l.value.c_str(), fonts_.small, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const int32_t vw = std::min<int32_t>(size.x + 2, 190);
    if (i == detail_row_ && size.x + 2 > vw) selected_cut = true;
    one_line(v, vw);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(v, kScreenW - 6 - vw, y + 1);
    lv_obj_t* k = label(parent, l.label, fonts_.small, l.health == Health::Unknown ? p.dim : p.text);
    one_line(k, std::max<int32_t>(40, kScreenW - 6 - vw - 8 - 18));
    lv_obj_set_pos(k, 18, y + 1);
  }
  if (lines.size() > static_cast<size_t>(rows)) {
    // Scroll position on the right edge.
    const int track = rows * kDetailRowH;
    const int thumb = std::max(8, track * rows / static_cast<int>(lines.size()));
    const int pos = static_cast<int>((track - thumb) * first / (lines.size() - rows));
    box(parent, kScreenW - 2, top + pos, 2, thumb, p.dim);
  }

  // Footer: an action message, a confirmation, the actions, or the age of the data.
  lv_obj_t* foot = box(parent, 0, kScreenH - footer_h, kScreenW, footer_h, p.header);
  std::string text;
  lv_color_t color = p.dim;
  const int64_t now = std::time(nullptr);
  if (confirm_key_) {
    for (const Action& a : s.actions)
      if (a.key == confirm_key_) text = std::string("Press ") + a.key + " again: " + a.label;
    color = p.warn;
  } else if (!s.message.empty() && now - s.message_at < 6) {
    text = s.message;
    color = p.text;
  } else if (selected_cut) {
    text = lines[detail_row_].value;
    color = p.text;
  } else if (!s.actions.empty()) {
    for (const Action& a : s.actions) text += std::string("[") + a.key + "] " + a.label + "  ";
    text += "[g] graphs";
    color = p.text;
  } else {
    text = s.updated_at ? "Updated " + fmt::ago(now - s.updated_at) : "Waiting for data";
    text += "  ·  G graphs  ·  R refresh  ·  Esc back";
  }
  lv_obj_t* f = label(foot, text, fonts_.small, color);
  one_line(f, kScreenW - 10);
  lv_obj_align(f, LV_ALIGN_LEFT_MID, 5, 0);
}

void Ui::render_help(lv_obj_t* parent) {
  const Palette p = palette(dark_);
  lv_obj_t* bar = box(parent, 0, 0, kScreenW, kHeaderH, p.header);
  lv_obj_t* t = label(bar, "LabDash keys", fonts_.bold, p.text);
  lv_obj_align(t, LV_ALIGN_LEFT_MID, 5, 0);
  lv_obj_t* v = label(bar, "v" LABDASH_VERSION, fonts_.small, p.dim);
  lv_obj_align(v, LV_ALIGN_RIGHT_MID, -5, 0);
  const char* rows[][2] = {
      {"Arrows (fn+F X Z C)", "move"},
      {"Enter", "open the widget"},
      {"Tab, 0", "next page, lab overview"},
      {"G, R", "graphs of a service, refresh"},
      {"L", "grid / list layout"},
      {"T", "dark / light theme"},
      {"S", "services: add, edit, delete"},
      {"P O E A", "actions shown in a widget"},
      {"Esc", "back / quit"},
  };
  int y = kHeaderH + 1;
  for (auto& r : rows) {
    lv_obj_t* k = label(parent, r[0], fonts_.bold, p.text);
    lv_obj_set_pos(k, 8, y);
    lv_obj_t* d = label(parent, r[1], fonts_.small, p.dim);
    lv_obj_set_pos(d, 150, y + 1);
    y += 15;
  }
  lv_obj_t* c = label(parent, "Config: " + (cfg_.path.empty() ? std::string("demo") : cfg_.path), fonts_.small, p.dim);
  one_line(c, kScreenW - 16);
  lv_obj_set_pos(c, 8, kScreenH - 16);
}

void Ui::render_setup(lv_obj_t* parent) {
  const Palette p = palette(dark_);
  lv_obj_t* bar = box(parent, 0, 0, kScreenW, kHeaderH, p.header);
  lv_obj_t* t = label(bar, "LabDash  " LV_SYMBOL_HOME "  homelab dashboard", fonts_.bold, p.text);
  lv_obj_align(t, LV_ALIGN_LEFT_MID, 5, 0);

  if (setup_.problem != "not found") {
    lv_obj_t* b = label(parent, "The config has a problem:\n" + setup_.problem, fonts_.small, p.warn);
    lv_label_set_long_mode(b, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(b, kScreenW - 12);
    lv_obj_set_pos(b, 6, kHeaderH + 3);
  } else {
    lv_obj_t* h = label(parent, "Let's add your first service", fonts_.big, p.text);
    lv_obj_set_pos(h, 10, kHeaderH + 8);
    lv_obj_t* b = label(parent,
                        "Sign in to Proxmox, Home Assistant, TrueNAS, Jellyfin, Wazuh or Hermes right here. "
                        "LabDash makes its own token and fetches the rest.",
                        fonts_.small, p.dim);
    lv_label_set_long_mode(b, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(b, kScreenW - 20);
    lv_obj_set_pos(b, 10, kHeaderH + 34);
  }
  const std::string ip = local_ip();
  std::string hint = "Other services (Pi-hole, Docker, *arr...): " +
                     std::string(ip.empty() ? "~/.config/labdash/config.json" : "config.json over ssh " + ip);
  lv_obj_t* s = label(parent, hint, fonts_.small, p.dim);
  lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_width(s, kScreenW - 20);
  lv_obj_set_pos(s, 10, kHeaderH + 92);

  lv_obj_t* foot = box(parent, 0, kScreenH - 20, kScreenW, 20, p.header);
  lv_obj_t* f = label(foot, "Enter  add a service     D  demo     Esc  quit", fonts_.bold, p.text);
  lv_obj_align(f, LV_ALIGN_LEFT_MID, 6, 0);
}

bool Ui::handle(const KeyEvent& raw) {
  dirty_ = true;
  if (wizard_) {
    wizard_->handle(raw);
    if (wizard_->closed()) {
      if (wizard_->changed()) wants_reload_ = true;
      wizard_.reset();
    }
    return true;
  }
  if (view_ == View::Setup) {
    if (raw.key == Key::Esc) return false;
    if (raw.key == Key::Char && (raw.ch == 'd' || raw.ch == 'D')) wants_demo_ = true;
    if (raw.key == Key::Enter || (raw.key == Key::Char && (raw.ch == 'a' || raw.ch == 'A'))) open_services(true);
    return true;
  }
  if (view_ == View::Help) {
    view_ = home_;  // any key closes the help
    return true;
  }
  // Global keys.
  if (raw.key == Key::Char) {
    switch (raw.ch) {
      case 't': case 'T':
        dark_ = !dark_;
        return true;
      case '?': case 'h': case 'H':
        if (view_ == View::Dashboard || view_ == View::Overview) {
          home_ = view_;
          view_ = View::Help;
          return true;
        }
        break;
      default: break;
    }
  }
  switch (view_) {
    case View::Detail: return handle_detail(raw);
    case View::Graphs: return handle_graphs(raw);
    case View::Overview: return handle_overview(raw);
    default: return handle_dashboard(raw);
  }
}

void Ui::open_detail(size_t widget, size_t line) {
  home_ = view_;
  selected_ = widget;
  detail_row_ = line;
  graph_row_ = 0;
  confirm_key_ = 0;
  view_ = View::Detail;
}

bool Ui::handle_overview(const KeyEvent& raw) {
  const KeyEvent k = navigation_key(raw);
  if (k.key == Key::Esc) return false;
  const size_t cells = overview_cells(), cols = overview_cols(), n = cells + rows_.size();
  const bool in_rows = over_sel_ >= cells;
  switch (k.key) {
    case Key::Right:
      if (!in_rows && over_sel_ + 1 < cells) ++over_sel_;
      break;
    case Key::Left:
      if (in_rows) over_sel_ = 0;
      else if (over_sel_ > 0) --over_sel_;
      break;
    case Key::Down:
      if (in_rows) {
        if (over_sel_ + 1 < n) ++over_sel_;
      } else if (over_sel_ + cols < cells) {
        over_sel_ += cols;
      } else if (cells < n) {
        over_sel_ = cells;
      }
      break;
    case Key::Up:
      if (over_sel_ > cells) --over_sel_;
      else if (in_rows) over_sel_ = cells > cols ? cols : 0;
      else if (over_sel_ >= cols) over_sel_ -= cols;
      break;
    case Key::Home: over_sel_ = 0; break;
    case Key::End: over_sel_ = n ? n - 1 : 0; break;
    case Key::PageDown: over_sel_ = std::min(n ? n - 1 : 0, std::max(cells, over_sel_ + kOverRows)); break;
    case Key::PageUp: over_sel_ = over_sel_ > cells + kOverRows ? over_sel_ - kOverRows : 0; break;
    case Key::Tab:
      view_ = View::Dashboard;
      selected_ = 0;
      break;
    case Key::Enter:
      if (in_rows && over_sel_ < n) {
        open_detail(rows_[over_sel_ - cells].widget, rows_[over_sel_ - cells].line);
      } else if (!in_rows && over_sel_ < cells) {
        if (snaps_.size() > cells && over_sel_ + 1 == cells) {
          view_ = View::Dashboard;
          selected_ = over_sel_;
        } else {
          open_detail(over_sel_, 0);
        }
      }
      break;
    case Key::Char:
      if (k.ch == 'r' || k.ch == 'R') poller_->refresh_all();
      if (k.ch == 's' || k.ch == 'S') open_services(false);
      if (k.ch >= '1' && k.ch <= '9' && static_cast<size_t>(k.ch - '1') < pages()) {
        view_ = View::Dashboard;
        selected_ = static_cast<size_t>(k.ch - '1') * per_page();
      }
      break;
    default: break;
  }
  return true;
}

bool Ui::handle_graphs(const KeyEvent& raw) {
  const KeyEvent k = navigation_key(raw);
  switch (k.key) {
    case Key::Esc: case Key::Backspace: view_ = View::Detail; break;
    case Key::Up:
      if (graph_row_ > 0) --graph_row_;
      break;
    case Key::Down: ++graph_row_; break;  // render_graphs keeps it in range
    case Key::Left:
      if (selected_ > 0) --selected_, detail_row_ = graph_row_ = 0;
      break;
    case Key::Right:
      if (selected_ + 1 < snaps_.size()) ++selected_, detail_row_ = graph_row_ = 0;
      break;
    case Key::Char:
      if (k.ch == 'g' || k.ch == 'G') view_ = View::Detail;
      if (k.ch == 'r' || k.ch == 'R') poller_->refresh(selected_);
      break;
    default: break;
  }
  return true;
}

bool Ui::handle_dashboard(const KeyEvent& raw) {
  const KeyEvent k = navigation_key(raw);
  const size_t n = snaps_.size();
  if (k.key == Key::Esc) {
    if (!cfg_.overview) return false;
    view_ = View::Overview;
    return true;
  }
  if (n == 0) return true;
  const size_t cols = list_layout_ ? 1 : kGridCols;
  switch (k.key) {
    case Key::Right:
      if (cols > 1 && selected_ + 1 < n) ++selected_;
      else if (cols == 1 && page() + 1 < pages()) selected_ = std::min(n - 1, (page() + 1) * per_page());
      break;
    case Key::Left:
      if (cols > 1 && selected_ > 0) --selected_;
      else if (cols == 1 && page() > 0) selected_ = (page() - 1) * per_page();
      break;
    case Key::Down:
      if (selected_ + cols < n) selected_ += cols;
      else if (selected_ + 1 < n && selected_ / cols != (n - 1) / cols) selected_ = n - 1;
      break;
    case Key::Up:
      if (selected_ >= cols) selected_ -= cols;
      break;
    case Key::Tab:
      if (page() + 1 >= pages()) {
        view_ = View::Overview;
        break;
      }
      [[fallthrough]];
    case Key::PageDown:
      selected_ = page() + 1 < pages() ? (page() + 1) * per_page() : 0;
      break;
    case Key::PageUp:
      selected_ = page() > 0 ? (page() - 1) * per_page() : (pages() - 1) * per_page();
      break;
    case Key::Home: selected_ = 0; break;
    case Key::End: selected_ = n - 1; break;
    case Key::Enter:
      open_detail(selected_, 0);
      break;
    case Key::Char:
      if (k.ch == 'r' || k.ch == 'R') poller_->refresh_all();
      if (k.ch == 'l' || k.ch == 'L') list_layout_ = !list_layout_;
      if (k.ch == 's' || k.ch == 'S') open_services(false);
      if (k.ch == '0') view_ = View::Overview;
      if (k.ch >= '1' && k.ch <= '9') {
        const size_t pg = static_cast<size_t>(k.ch - '1');
        if (pg < pages()) selected_ = pg * per_page();
      }
      break;
    default: break;
  }
  if (selected_ >= n) selected_ = n - 1;
  return true;
}

bool Ui::handle_detail(const KeyEvent& raw) {
  const KeyEvent k = navigation_key(raw);
  const Snapshot& s = snaps_.at(selected_);
  switch (k.key) {
    case Key::Esc: case Key::Backspace:
      view_ = home_;
      confirm_key_ = 0;
      return true;
    case Key::Up:
      if (detail_row_ > 0) --detail_row_;
      return true;
    case Key::Down:
      if (detail_row_ + 1 < s.state.lines.size()) ++detail_row_;
      return true;
    case Key::PageDown: detail_row_ += 7; return true;
    case Key::PageUp: detail_row_ = detail_row_ > 7 ? detail_row_ - 7 : 0; return true;
    case Key::Left:  // previous / next widget without leaving the detail screen
      if (selected_ > 0) --selected_, detail_row_ = 0, confirm_key_ = 0;
      return true;
    case Key::Right:
      if (selected_ + 1 < snaps_.size()) ++selected_, detail_row_ = 0, confirm_key_ = 0;
      return true;
    case Key::Char: {
      const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch)));
      if (c == 'g') {
        graph_row_ = 0;
        confirm_key_ = 0;
        view_ = View::Graphs;
        return true;
      }
      if (c == 'r') {
        poller_->refresh(selected_);
        return true;
      }
      for (const Action& a : s.actions) {
        if (a.key != c) continue;
        if (a.confirm && confirm_key_ != c) {
          confirm_key_ = c;
          confirm_until_ = tick_ms() + 4000;
          return true;
        }
        confirm_key_ = 0;
        poller_->run_action(selected_, c);
        return true;
      }
      return true;
    }
    default: return true;
  }
}

}  // namespace labdash::app
