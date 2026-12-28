// Statistics: capture summary, protocol hierarchy, endpoints, conversations and an I/O graph.
#include <algorithm>
#include <cstdio>

#include "platform/platform.h"
#include "ui/app.h"

namespace zeroshark::ui {

namespace {

const char* const kTabs[] = {"Summary", "Protocols", "Endpoints", "Conversations", "I/O"};
constexpr int kTabCount = 5;
constexpr int kBars = 120;

std::string pct(uint64_t part, uint64_t whole) {
  char b[16];
  snprintf(b, sizeof b, "%.1f%%", whole ? 100.0 * static_cast<double>(part) / static_cast<double>(whole) : 0.0);
  return b;
}

class StatsScreen : public Screen {
 public:
  explicit StatsScreen(App& app)
      : Screen(app), header_(root_, app.fonts, "Statistics"), list_(root_, app.fonts, 0, 34, 320, 136, 15, false) {
    header_.set_hint("Tab next  R refresh");
    tabs_ = lv_obj_create(root_);
    lv_obj_remove_style_all(tabs_);
    lv_obj_set_pos(tabs_, 0, 18);
    lv_obj_set_size(tabs_, platform::kScreenW, 16);
    lv_obj_remove_flag(tabs_, LV_OBJ_FLAG_SCROLLABLE);
    int x = 2;
    for (int i = 0; i < kTabCount; ++i) {
      tab_[i] = make_label(tabs_, app.fonts.small, color::kDim, kTabs[i]);
      lv_obj_set_style_pad_hor(tab_[i], 3, 0);
      lv_obj_set_style_radius(tab_[i], 2, 0);
      lv_obj_set_pos(tab_[i], x, 1);
      lv_obj_update_layout(tab_[i]);
      x += lv_obj_get_width(tab_[i]) + 3;
    }
    // I/O graph: one bar per second for the last two minutes.
    graph_ = lv_obj_create(root_);
    lv_obj_remove_style_all(graph_);
    lv_obj_set_pos(graph_, 0, 34);
    lv_obj_set_size(graph_, platform::kScreenW, 136);
    lv_obj_remove_flag(graph_, LV_OBJ_FLAG_SCROLLABLE);
    axis_ = make_label(graph_, app.fonts.small, color::kDim, "");
    lv_obj_set_pos(axis_, 4, 2);
    for (int i = 0; i < kBars; ++i) {
      bars_[i] = lv_obj_create(graph_);
      lv_obj_remove_style_all(bars_[i]);
      lv_obj_set_style_bg_color(bars_[i], lv_color_hex(color::kAccent), 0);
      lv_obj_set_style_bg_opa(bars_[i], LV_OPA_COVER, 0);
      lv_obj_set_width(bars_[i], 2);
    }
    // Grid lines at the peak and half of it, with their values on the left.
    for (int g = 0; g < 2; ++g) {
      grid_[g] = lv_obj_create(graph_);
      lv_obj_remove_style_all(grid_[g]);
      lv_obj_set_style_bg_color(grid_[g], lv_color_hex(color::kTrack), 0);
      lv_obj_set_style_bg_opa(grid_[g], LV_OPA_COVER, 0);
      lv_obj_set_size(grid_[g], kBars * 2 + 4, 1);
      lv_obj_set_pos(grid_[g], 38, kGraphBottom - (g + 1) * kGraphH / 2);
      grid_label_[g] = make_label(graph_, app.fonts.small, color::kDim, "");
      lv_obj_set_width(grid_label_[g], 34);
      lv_obj_set_style_text_align(grid_label_[g], LV_TEXT_ALIGN_RIGHT, 0);
      lv_obj_set_pos(grid_label_[g], 0, kGraphBottom - (g + 1) * kGraphH / 2 - 7);
      lv_obj_move_background(grid_[g]);
    }
    lv_obj_t* base = lv_obj_create(graph_);
    lv_obj_remove_style_all(base);
    lv_obj_set_style_bg_color(base, lv_color_hex(color::kBorder), 0);
    lv_obj_set_style_bg_opa(base, LV_OPA_COVER, 0);
    lv_obj_set_pos(base, 38, kGraphBottom);
    lv_obj_set_size(base, kBars * 2 + 4, 1);
    caption_ = make_label(graph_, app.fonts.small, color::kDim, "-2 min");
    lv_obj_set_pos(caption_, 38, kGraphBottom + 2);
    lv_obj_t* now = make_label(graph_, app.fonts.small, color::kDim, "now");
    lv_obj_set_pos(now, 262, kGraphBottom + 2);
    show();
  }

  void tick(uint32_t now) override {
    if (app_.capture.running() && now - last_ > 1000) {
      last_ = now;
      show(true);
    }
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Tab) {
      tab_i_ = (tab_i_ + 1) % kTabCount;
      show();
      return true;
    }
    if (k.key == Key::Char && (k.ch == 'r' || k.ch == 'R')) return show(true), true;
    if (k.key == Key::Char && k.ch >= '1' && k.ch <= '5') {
      tab_i_ = k.ch - '1';
      show();
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  static constexpr int kGraphBottom = 112;
  static constexpr int kGraphH = kGraphBottom - 22;

  void show(bool keep = false) {
    for (int i = 0; i < kTabCount; ++i) {
      const bool on = i == tab_i_;
      lv_obj_set_style_bg_color(tab_[i], lv_color_hex(color::kSelect), 0);
      lv_obj_set_style_bg_opa(tab_[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
      lv_obj_set_style_text_color(tab_[i], lv_color_hex(on ? color::kSelectText : color::kDim), 0);
    }
    const bool graph = tab_i_ == 4;
    list_.set_visible(!graph);
    if (graph) lv_obj_remove_flag(graph_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(graph_, LV_OBJ_FLAG_HIDDEN);
    const cap::Stats& s = app_.stats;
    std::vector<ListView::Row> rows;
    const auto row = [&rows](const std::string& t, const std::string& r, int indent = 0, float share = -1) {
      ListView::Row x;
      x.text = t;
      x.right = r;
      x.indent = indent;
      x.share = share;
      rows.push_back(x);
    };
    const auto share = [](uint64_t part, uint64_t whole) {
      return whole ? static_cast<float>(static_cast<double>(part) / static_cast<double>(whole)) : 0.0f;
    };
    switch (tab_i_) {
      case 0: {
        const double secs = s.packets() > 1 ? static_cast<double>(s.last_us() - s.first_us()) / 1e6 : 0;
        char b[64];
        row(app_.from_file ? "File" : "Interface", app_.source);
        row("Packets", cap::human_count(s.packets()));
        row("Bytes", cap::human_bytes(s.bytes()));
        snprintf(b, sizeof b, "%.1f s", secs);
        row("Duration", b);
        snprintf(b, sizeof b, "%.1f /s", secs > 0 ? static_cast<double>(s.packets()) / secs : 0.0);
        row("Average packets", b);
        snprintf(b, sizeof b, "%s/s", cap::human_bytes(secs > 0 ? static_cast<uint64_t>(static_cast<double>(s.bytes()) / secs) : 0).c_str());
        row("Average rate", b);
        snprintf(b, sizeof b, "%.0f bytes", s.packets() ? static_cast<double>(s.bytes()) / static_cast<double>(s.packets()) : 0.0);
        row("Average size", b);
        if (!app_.display.empty()) row("Displayed", cap::human_count(app_.shown.size()) + "  (" + app_.display.expr() + ")");
        const auto st = app_.capture.status();
        if (!app_.from_file) row("Dropped", cap::human_count(st.kernel_drops + st.queue_drops));
        if (!st.file.empty()) row("Saved to", st.file);
        break;
      }
      case 1: {
        // The tree, sorted by path so children follow their parent.
        for (const auto& [path, c] : s.hierarchy()) {
          const int depth = static_cast<int>(std::count(path.begin(), path.end(), '/'));
          const std::string name = path.substr(path.find_last_of('/') == std::string::npos ? 0 : path.find_last_of('/') + 1);
          row(name, cap::human_count(c.packets) + "  " + pct(c.packets, s.packets()), depth * 9,
              share(c.packets, s.packets()));
        }
        break;
      }
      case 2:
      case 3: {
        const auto& m = tab_i_ == 2 ? s.endpoints() : s.conversations();
        std::vector<std::pair<std::string, cap::Counter>> v(m.begin(), m.end());
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second.bytes > b.second.bytes; });
        if (v.size() > 200) v.resize(200);
        // Endpoints get a share bar; conversations need the room for both addresses.
        const uint64_t top = v.empty() ? 0 : v.front().second.bytes;
        for (const auto& [k, c] : v)
          row(k, cap::human_count(c.packets) + " pkts  " + cap::human_bytes(c.bytes), 0,
              tab_i_ == 2 ? share(c.bytes, top) : -1);
        break;
      }
      default: draw_graph(); break;
    }
    if (!graph) {
      list_.set_empty_text(app_.stats.packets() ? "Nothing here yet" : "No packets yet");
      list_.set_rows(std::move(rows), keep);
    }
  }

  void draw_graph() {
    const auto r = app_.stats.rate(app_.capture.running() && !app_.from_file ? app_.stats.last_us() : app_.stats.last_us());
    uint32_t peak = 1;
    for (uint32_t v : r) peak = std::max(peak, v);
    // Round the scale up to a tidy number so the grid values read well (1 2 5 10 20 50 ...).
    uint32_t scale = 2;
    for (uint32_t step = 1; scale < peak; step *= 10) {
      for (uint32_t m : {1u, 2u, 5u}) {
        scale = std::max(2u, m * step);
        if (scale >= peak) break;
      }
    }
    uint64_t total = 0;
    for (int i = 0; i < kBars; ++i) {
      const uint32_t v = r[static_cast<size_t>(i)];
      total += v;
      const int bh = v ? std::max(1, static_cast<int>(static_cast<int64_t>(v) * kGraphH / scale)) : 0;
      lv_obj_set_pos(bars_[i], 40 + i * 2, kGraphBottom - bh);
      lv_obj_set_height(bars_[i], bh);
      lv_obj_set_style_bg_color(bars_[i], lv_color_hex(v == peak && peak > 1 ? color::kAccent2 : color::kAccent), 0);
    }
    lv_label_set_text(grid_label_[0], std::to_string(scale / 2).c_str());
    lv_label_set_text(grid_label_[1], std::to_string(scale).c_str());
    char b[80];
    snprintf(b, sizeof b, "Packets per second   peak %u   avg %.1f", peak, static_cast<double>(total) / kBars);
    lv_label_set_text(axis_, b);
  }

  Header header_;
  ListView list_;
  lv_obj_t* tabs_;
  lv_obj_t* tab_[kTabCount];
  lv_obj_t* graph_;
  lv_obj_t* axis_;
  lv_obj_t* caption_;
  lv_obj_t* bars_[kBars];
  lv_obj_t* grid_[2];
  lv_obj_t* grid_label_[2];
  int tab_i_ = 0;
  uint32_t last_ = 0;
};

// ---------- files ----------

class FilesScreen : public Screen {
 public:
  explicit FilesScreen(App& app)
      : Screen(app), header_(root_, app.fonts, "Capture files"), list_(root_, app.fonts, 0, 19, 320, 133, 19) {
    header_.set_hint("Enter open  Del delete");
    detail_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(detail_, platform::kScreenW - 10);
    lv_label_set_long_mode(detail_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(detail_, lv_font_get_line_height(app.fonts.small));
    lv_obj_set_pos(detail_, 5, platform::kScreenH - 16);
    list_.on_change = [this](int) { show_detail(); };
    list_.set_empty_text("No capture files yet. They are saved in ~/Captures on the SD card or in the ZeroShark folder of a USB drive.");
  }
  void on_show() override { load(); }
  void load() {
    files_ = cap::list_capture_files(app_.volumes());
    std::vector<ListView::Row> rows;
    for (const auto& f : files_) {
      ListView::Row r;
      r.text = f.name;
      r.right = cap::human_bytes(f.size);
      r.dot = f.where == "SD card" ? color::kGood : color::kAccent;
      rows.push_back(r);
    }
    list_.set_rows(rows, true);
    show_detail();
  }
  void show_detail() {
    if (files_.empty()) {
      lv_label_set_text(detail_, "");
      return;
    }
    const auto& f = files_[static_cast<size_t>(list_.selected())];
    char when[32] = "";
    const time_t t = static_cast<time_t>(f.mtime);
    tm lt{};
    localtime_r(&t, &lt);
    strftime(when, sizeof when, "%Y-%m-%d %H:%M", &lt);
    lv_label_set_text(detail_, (f.where + "  " + when).c_str());
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (files_.empty()) return false;
    const cap::CaptureFile f = files_[static_cast<size_t>(list_.selected())];
    if (k.key == Key::Enter) {
      if (app_.capture.running() && !app_.from_file) {
        App& app = app_;
        app_.confirm("Stop the running capture?", "Opening a file ends it.", [&app, f] {
          app.stop_capture();
          if (app.open_file(f.path).empty()) app.nav->push(make_capture_screen(app));
        });
        return true;
      }
      if (app_.open_file(f.path).empty()) app_.nav->push(make_capture_screen(app_));
      return true;
    }
    if (k.key == Key::Backspace || k.key == Key::Delete) {
      if (app_.capture.status().file == f.path && app_.capture.running()) {
        app_.error("This file is being recorded");
        return true;
      }
      App& app = app_;
      app_.confirm("Delete " + f.name + "?", cap::human_bytes(f.size) + " on " + f.where, [this, &app, f] {
        if (std::remove(f.path.c_str()) != 0) app.error("Could not delete it");
        else app.info("Deleted");
        load();
      }, true);
      return true;
    }
    if (k.key == Key::Char && (k.ch == 'r' || k.ch == 'R')) return load(), true;
    return list_.handle_key(k);
  }

 private:
  Header header_;
  ListView list_;
  lv_obj_t* detail_;
  std::vector<cap::CaptureFile> files_;
};

}  // namespace

std::unique_ptr<Screen> make_stats_screen(App& app) { return std::make_unique<StatsScreen>(app); }
std::unique_ptr<Screen> make_files_screen(App& app) { return std::make_unique<FilesScreen>(app); }

}  // namespace zeroshark::ui
