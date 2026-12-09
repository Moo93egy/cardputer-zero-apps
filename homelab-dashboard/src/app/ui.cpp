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
#include "core/format.h"

namespace labdash::app {
namespace {

constexpr int kHeaderH = 18;
constexpr int kGap = 2;
constexpr int kGridCols = 2;
constexpr int kGridRows = 3;
constexpr int kListRowH = 21;
constexpr int kDetailRowH = 16;

struct Palette {
  lv_color_t bg, tile, tile_sel, border_sel, text, dim, ok, warn, down, unknown, header;
};

Palette palette(bool dark) {
  if (dark) {
    return {lv_color_hex(0x0d1117), lv_color_hex(0x161b22), lv_color_hex(0x1f2937), lv_color_hex(0x58a6ff),
            lv_color_hex(0xe6edf3), lv_color_hex(0x8b949e), lv_color_hex(0x3fb950), lv_color_hex(0xd29922),
            lv_color_hex(0xf85149), lv_color_hex(0x6e7681), lv_color_hex(0x010409)};
  }
  return {lv_color_hex(0xf6f8fa), lv_color_hex(0xffffff), lv_color_hex(0xddf4ff), lv_color_hex(0x0969da),
          lv_color_hex(0x1f2328), lv_color_hex(0x656d76), lv_color_hex(0x1a7f37), lv_color_hex(0x9a6700),
          lv_color_hex(0xcf222e), lv_color_hex(0x8c959f), lv_color_hex(0xeaeef2)};
}

// LVGL only cuts with "..." when the height is fixed, so give the label exactly one line.
void one_line(lv_obj_t* l, int32_t width) {
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(l, width);
  lv_obj_set_height(l, lv_font_get_line_height(lv_obj_get_style_text_font(l, LV_PART_MAIN)));
}

lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h, lv_color_t bg, int radius = 0) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, bg, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, radius, 0);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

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
  view_ = View::Dashboard;
}

Ui::Ui(const Fonts& fonts, SetupInfo setup) : fonts_(fonts), setup_(std::move(setup)) { view_ = View::Setup; }

void Ui::show(View v, size_t selected) {
  view_ = v;
  if (poller_ && poller_->size()) selected_ = std::min(selected, poller_->size() - 1);
  detail_row_ = 0;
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

void Ui::tick() {
  if (poller_) {
    const uint64_t v = poller_->version();
    if (v != seen_version_) {
      seen_version_ = v;
      snaps_.resize(poller_->size());
      for (size_t i = 0; i < poller_->size(); ++i) snaps_[i] = poller_->snapshot(i);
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
  lv_obj_clean(scr);
  lv_obj_set_style_bg_color(scr, p.bg, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  switch (view_) {
    case View::Setup: render_setup(scr); break;
    case View::Help: render_help(scr); break;
    case View::Detail: render_detail(scr); break;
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
  if (pages() > 1) {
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

    const bool spark = s.history.size() >= 3 && !s.loading && s.state.error.empty();
    lv_obj_t* value = label(tile, s.loading ? "..." : s.state.value, fonts_.big, h == Health::Down ? p.down : p.text);
    one_line(value, tile_w - 12 - (spark ? 44 : 0));
    lv_obj_set_pos(value, 8, 14);

    lv_obj_t* cap = label(tile, s.loading ? "connecting" : s.state.caption, fonts_.small, p.dim);
    one_line(cap, tile_w - 12);
    lv_obj_set_pos(cap, 8, tile_h - 16);

    if (spark) {
      // A small line of the last values, scaled to its own min and max.
      const int sw = 40, sh = 14, sx = tile_w - sw - 5, sy = 18;
      auto [mn_it, mx_it] = std::minmax_element(s.history.begin(), s.history.end());
      const double mn = *mn_it, mx = *mx_it, span = mx - mn > 1e-9 ? mx - mn : 1;
      const size_t n = std::min<size_t>(s.history.size(), 20);
      auto* pts = static_cast<lv_point_precise_t*>(lv_malloc(sizeof(lv_point_precise_t) * n));
      for (size_t j = 0; j < n; ++j) {
        const double v = s.history[s.history.size() - n + j];
        pts[j].x = static_cast<lv_value_precise_t>(j * (sw - 1) / (n - 1));
        pts[j].y = static_cast<lv_value_precise_t>(sh - 1 - (v - mn) / span * (sh - 1));
      }
      lv_obj_t* line = lv_line_create(tile);
      lv_line_set_points(line, pts, static_cast<uint32_t>(n));
      lv_obj_set_pos(line, sx, sy);
      lv_obj_set_style_line_width(line, 1, 0);
      lv_obj_set_style_line_color(line, health_color(h == Health::Unknown ? Health::Ok : h), 0);
      // The points must live as long as the line.
      lv_obj_add_event_cb(line, [](lv_event_t* e) { lv_free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, pts);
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

void Ui::render_detail(lv_obj_t* parent) {
  const Palette p = palette(dark_);
  if (selected_ >= snaps_.size()) return;
  const Snapshot& s = snaps_[selected_];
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
    color = p.text;
  } else {
    text = s.updated_at ? "Updated " + fmt::ago(now - s.updated_at) : "Waiting for data";
    text += "  ·  R refresh  ·  Esc back";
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
      {"Tab", "next page"},
      {"R", "refresh now"},
      {"L", "grid / list layout"},
      {"T", "dark / light theme"},
      {"P O E A", "actions shown in a widget"},
      {"Esc", "back / quit"},
  };
  int y = kHeaderH + 4;
  for (auto& r : rows) {
    lv_obj_t* k = label(parent, r[0], fonts_.bold, p.text);
    lv_obj_set_pos(k, 8, y);
    lv_obj_t* d = label(parent, r[1], fonts_.small, p.dim);
    lv_obj_set_pos(d, 150, y + 1);
    y += 16;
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

  std::string body;
  if (setup_.problem == "not found") {
    body = "No config yet. Copy the example and add your services:\n";
  } else {
    body = "The config has a problem:\n" + setup_.problem + "\n";
  }
  lv_obj_t* b = label(parent, body, fonts_.small, setup_.problem == "not found" ? p.text : p.warn);
  lv_label_set_long_mode(b, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_width(b, kScreenW - 12);
  lv_obj_set_pos(b, 6, kHeaderH + 3);

  std::string how = "cp " + setup_.example_path + " \\\n   ~/.config/labdash/config.json";
  lv_obj_t* h = label(parent, how, fonts_.small, p.border_sel);
  lv_obj_set_pos(h, 6, kHeaderH + 40);

  const std::string ip = local_ip();
  std::string hint = ip.empty() ? "Edit it over SSH or with nano on the device." : "Edit it over SSH: ssh <user>@" + ip;
  lv_obj_t* s = label(parent, hint, fonts_.small, p.dim);
  lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_width(s, kScreenW - 12);
  lv_obj_set_pos(s, 6, kHeaderH + 76);

  lv_obj_t* foot = box(parent, 0, kScreenH - 20, kScreenW, 20, p.header);
  lv_obj_t* f = label(foot, "D  try the demo      Esc  quit", fonts_.bold, p.text);
  lv_obj_align(f, LV_ALIGN_LEFT_MID, 6, 0);
}

bool Ui::handle(const KeyEvent& raw) {
  dirty_ = true;
  if (view_ == View::Setup) {
    if (raw.key == Key::Esc) return false;
    if (raw.key == Key::Char && (raw.ch == 'd' || raw.ch == 'D')) wants_demo_ = true;
    return true;
  }
  if (view_ == View::Help) {
    view_ = View::Dashboard;  // any key closes the help
    return true;
  }
  // Global keys.
  if (raw.key == Key::Char) {
    switch (raw.ch) {
      case 't': case 'T':
        dark_ = !dark_;
        return true;
      case '?': case 'h': case 'H':
        if (view_ == View::Dashboard) {
          view_ = View::Help;
          return true;
        }
        break;
      default: break;
    }
  }
  return view_ == View::Detail ? handle_detail(raw) : handle_dashboard(raw);
}

bool Ui::handle_dashboard(const KeyEvent& raw) {
  const KeyEvent k = navigation_key(raw);
  const size_t n = snaps_.size();
  if (k.key == Key::Esc) return false;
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
    case Key::Tab: case Key::PageDown:
      selected_ = page() + 1 < pages() ? (page() + 1) * per_page() : 0;
      break;
    case Key::PageUp:
      selected_ = page() > 0 ? (page() - 1) * per_page() : (pages() - 1) * per_page();
      break;
    case Key::Home: selected_ = 0; break;
    case Key::End: selected_ = n - 1; break;
    case Key::Enter:
      view_ = View::Detail;
      detail_row_ = 0;
      confirm_key_ = 0;
      break;
    case Key::Char:
      if (k.ch == 'r' || k.ch == 'R') poller_->refresh_all();
      if (k.ch == 'l' || k.ch == 'L') list_layout_ = !list_layout_;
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
      view_ = View::Dashboard;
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
