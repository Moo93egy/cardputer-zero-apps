// The packet list: Wireshark's top pane, with its colouring rules, a toolbar, a display filter
// bar and a status bar.
#include <algorithm>
#include <cctype>

#include "platform/platform.h"
#include "ui/app.h"

namespace zeroshark::ui {

namespace {

constexpr int kToolbarH = 16;
constexpr int kFilterH = 14;
constexpr int kColHeadH = 13;
constexpr int kRowH = 14;
constexpr int kStatusH = 14;
constexpr int kCols = 5;

struct Column {
  const char* title;
  int x, w;
};

// Two column sets: Tab switches. Wireshark shows them all; 320 px holds one set at a time.
const Column kInfoCols[kCols] = {{"No.", 2, 32}, {"Time", 36, 58}, {"Protocol", 96, 54}, {"Info", 152, 168}, {"", 0, 0}};
const Column kAddrCols[kCols] = {
    {"No.", 2, 30}, {"Source", 34, 99}, {"Destination", 136, 99}, {"Protocol", 238, 48}, {"Len", 289, 30}};
constexpr int kSpark = 30;  // seconds in the toolbar's packet-rate sparkline

const char* const kDisplayPresets[] = {"tcp", "udp", "dns", "http", "tls", "arp", "icmp or icmp6", "dhcp",
                                       "modbus", "modbus.func_code == 3", "modbus.exception_code",
                                       "profinet", "pn_dcp", "pn_rt.ds_ok == 0", "pn_io.alarm_type", "opcua",
                                       "opcua.ServiceResult != 0", "frame contains \"GET\"",
                                       "tcp.payload contains 01:03", "dns.qry.name contains \"google\"",
                                       "tcp.port in {502 4840}", "ip.addr == 192.168.0.0/16",
                                       "not arp and not mdns and not ssdp", "tcp.flags.reset == 1",
                                       "ip.addr==192.168.1.1", "tcp.port==443", "frame.len>1000"};

bool is_mac(const std::string& s) { return s.size() == 17 && std::count(s.begin(), s.end(), ':') == 5; }

lv_obj_t* bar(lv_obj_t* parent, int y, int h, uint32_t bg) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, 0, y);
  lv_obj_set_size(o, platform::kScreenW, h);
  lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

class CaptureScreen : public Screen {
 public:
  explicit CaptureScreen(App& app) : Screen(app) {
    follow_ = app.config.autoscroll;
    const lv_font_t* f = app.fonts.small;
    // Toolbar.
    toolbar_ = bar(root_, 0, kToolbarH, color::kPanel);
    // State pill (REC / LIVE / STOPPED / FILE), then the interface and how long the capture runs.
    pill_ = make_label(toolbar_, f, 0xFFFFFF, "");
    lv_obj_set_style_bg_opa(pill_, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(pill_, 6, 0);
    lv_obj_set_style_pad_hor(pill_, 5, 0);
    lv_obj_align(pill_, LV_ALIGN_LEFT_MID, 3, 0);
    title_ = make_label(toolbar_, app.fonts.bold, color::kText, "");
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(title_, lv_font_get_line_height(app.fonts.bold));
    // Packets per second over the last half minute.
    spark_ = lv_obj_create(toolbar_);
    lv_obj_remove_style_all(spark_);
    lv_obj_set_size(spark_, kSpark * 2, kToolbarH - 4);
    lv_obj_remove_flag(spark_, LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < kSpark; ++i) {
      spark_bar_[i] = lv_obj_create(spark_);
      lv_obj_remove_style_all(spark_bar_[i]);
      lv_obj_set_style_bg_color(spark_bar_[i], lv_color_hex(color::kAccent), 0);
      lv_obj_set_style_bg_opa(spark_bar_[i], LV_OPA_COVER, 0);
      lv_obj_set_width(spark_bar_[i], 1);
      lv_obj_set_x(spark_bar_[i], i * 2);
    }
    counts_ = make_label(toolbar_, f, color::kDim, "");
    lv_obj_align(counts_, LV_ALIGN_RIGHT_MID, -4, 0);
    // Display filter bar (shown when a filter is set).
    filter_bar_ = bar(root_, kToolbarH, kFilterH, color::kFilterOk);
    filter_label_ = make_label(filter_bar_, f, color::kText, "");
    lv_label_set_long_mode(filter_label_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(filter_label_, platform::kScreenW - 8, lv_font_get_line_height(f));
    lv_obj_align(filter_label_, LV_ALIGN_LEFT_MID, 4, 0);
    // Column headings.
    col_head_ = bar(root_, kToolbarH, kColHeadH, color::kColHead);
    lv_obj_set_style_border_color(col_head_, lv_color_hex(color::kBorder), 0);
    lv_obj_set_style_border_width(col_head_, 1, 0);
    lv_obj_set_style_border_side(col_head_, LV_BORDER_SIDE_BOTTOM, 0);
    for (int c = 0; c < kCols; ++c) {
      head_[c] = make_label(col_head_, f, color::kDim, "");
      lv_obj_set_y(head_[c], -1);
    }
    // Rows (created for the tallest list; some hide when the filter bar shows).
    rows_area_ = lv_obj_create(root_);
    lv_obj_remove_style_all(rows_area_);
    lv_obj_remove_flag(rows_area_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(rows_area_, platform::kScreenW);
    const int max_rows = (platform::kScreenH - kToolbarH - kColHeadH - kStatusH) / kRowH;
    for (int r = 0; r < max_rows; ++r) {
      Slot s{};
      s.box = lv_obj_create(rows_area_);
      lv_obj_remove_style_all(s.box);
      lv_obj_set_size(s.box, platform::kScreenW, kRowH);
      lv_obj_set_pos(s.box, 0, r * kRowH);
      lv_obj_set_style_bg_opa(s.box, LV_OPA_COVER, 0);
      lv_obj_remove_flag(s.box, LV_OBJ_FLAG_SCROLLABLE);
      for (int c = 0; c < kCols; ++c) {
        s.cell[c] = make_label(s.box, f, color::kText, "");
        // Long text ends in "..." instead of running into the next column.
        lv_label_set_long_mode(s.cell[c], c == 0 ? LV_LABEL_LONG_MODE_CLIP : LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(s.cell[c], kRowH);
        lv_obj_set_y(s.cell[c], 0);
      }
      slots_.push_back(s);
    }
    empty_ = make_label(rows_area_, app.fonts.normal, color::kDim, "");
    lv_obj_set_width(empty_, platform::kScreenW - 30);
    lv_label_set_long_mode(empty_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(empty_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(empty_, LV_ALIGN_TOP_MID, 0, 34);
    // Status bar.
    status_bar_ = bar(root_, platform::kScreenH - kStatusH, kStatusH, color::kPanel);
    lv_obj_set_style_border_color(status_bar_, lv_color_hex(color::kBorder), 0);
    lv_obj_set_style_border_width(status_bar_, 1, 0);
    lv_obj_set_style_border_side(status_bar_, LV_BORDER_SIDE_TOP, 0);
    status_ = make_label(status_bar_, f, color::kText, "");
    lv_obj_align(status_, LV_ALIGN_LEFT_MID, 4, 0);
    status_right_ = make_label(status_bar_, f, color::kDim, "");
    lv_obj_align(status_right_, LV_ALIGN_RIGHT_MID, -4, 0);
    layout();
  }

  void on_show() override {
    layout();
    redraw();
  }

  void tick(uint32_t now) override {
    if (app_.generation != gen_) {
      gen_ = app_.generation;
      if (follow_ && !app_.shown.empty()) sel_ = static_cast<int>(app_.shown.size()) - 1;
      redraw();
    }
    if (now - last_bar_ > 500) {
      last_bar_ = now;
      update_bars();
    }
  }

  bool on_key(const KeyEvent& k) override {
    const int n = static_cast<int>(app_.shown.size());
    const int page = visible_rows();
    switch (k.key) {
      case Key::Esc: leave(); return true;
      case Key::Enter:
        if (n > 0) app_.nav->push(make_detail_screen(app_, app_.shown[static_cast<size_t>(sel_)]));
        return true;
      case Key::Up: move(sel_ - 1); return true;
      case Key::Down: move(sel_ + 1); return true;
      case Key::Left:
      case Key::PageUp: move(sel_ - page); return true;
      case Key::Right:
      case Key::PageDown: move(sel_ + page); return true;
      case Key::Home: move(0); return true;
      case Key::End: follow(); return true;
      case Key::Tab:
        addr_cols_ = !addr_cols_;
        redraw();
        return true;
      default: break;
    }
    if (k.key != Key::Char) return false;
    const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch)));
    switch (c) {
      case ' ':
      case 's': start_stop(); return true;
      case '/':
      case 'd': edit_filter(); return true;
      case 'a': filter_conversation(); return true;
      case 't': app_.nav->push(make_stats_screen(app_)); return true;
      case 'w': save(); return true;
      case 'g': follow(); return true;
      case 'v':
        if (const cap::Packet* p = current()) follow_packet(app_, *p);
        return true;
      case 'i': info(); return true;
      default: return false;
    }
  }

 private:
  struct Slot {
    lv_obj_t* box;
    lv_obj_t* cell[kCols];
  };

  int visible_rows() const {
    const int top = kToolbarH + (app_.display.empty() ? 0 : kFilterH) + kColHeadH;
    return (platform::kScreenH - kStatusH - top) / kRowH;
  }

  void layout() {
    const bool filt = !app_.display.empty();
    if (filt) lv_obj_remove_flag(filter_bar_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(filter_bar_, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(filter_label_, ("Display filter:  " + app_.display.expr()).c_str());
    const int head_y = kToolbarH + (filt ? kFilterH : 0);
    lv_obj_set_y(col_head_, head_y);
    lv_obj_set_y(rows_area_, head_y + kColHeadH);
    lv_obj_set_height(rows_area_, visible_rows() * kRowH);
    const Column* cols = addr_cols_ ? kAddrCols : kInfoCols;
    for (int c = 0; c < kCols; ++c) {
      lv_label_set_text(head_[c], cols[c].title);
      lv_obj_set_x(head_[c], cols[c].x);
    }
  }

  void move(int to) {
    const int n = static_cast<int>(app_.shown.size());
    if (n == 0) return;
    sel_ = std::clamp(to, 0, n - 1);
    follow_ = sel_ == n - 1 && app_.capture.running() && app_.config.autoscroll;
    redraw();
  }

  void follow() {
    follow_ = true;
    if (!app_.shown.empty()) sel_ = static_cast<int>(app_.shown.size()) - 1;
    redraw();
  }

  void redraw() {
    layout();
    const int n = static_cast<int>(app_.shown.size());
    const int page = visible_rows();
    sel_ = std::clamp(sel_, 0, std::max(0, n - 1));
    if (sel_ < top_) top_ = sel_;
    if (sel_ >= top_ + page) top_ = sel_ - page + 1;
    top_ = std::clamp(top_, 0, std::max(0, n - page));
    const Column* cols = addr_cols_ ? kAddrCols : kInfoCols;
    for (int r = 0; r < static_cast<int>(slots_.size()); ++r) {
      Slot& s = slots_[static_cast<size_t>(r)];
      const int idx = top_ + r;
      if (r >= page || idx >= n) {
        lv_obj_add_flag(s.box, LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      const cap::Packet* p = app_.packet(app_.shown[static_cast<size_t>(idx)]);
      if (!p) {
        lv_obj_add_flag(s.box, LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      lv_obj_remove_flag(s.box, LV_OBJ_FLAG_HIDDEN);
      const bool selected = idx == sel_;
      uint32_t bg = 0, fg = 0;
      themed_rule_colors(p->bg, p->fg, &bg, &fg);
      if (selected) {
        bg = color::kSelect;
        fg = color::kSelectText;
      }
      lv_obj_set_style_bg_color(s.box, lv_color_hex(bg), 0);
      std::string text[kCols];
      text[0] = std::to_string(p->number);
      if (addr_cols_) {
        text[1] = p->src;
        text[2] = p->dst;
        text[3] = cap::proto_name(p->top);
        text[4] = std::to_string(p->len);
      } else {
        text[1] = app_.time_text(*p, app_.packet(p->number - 1));
        text[2] = cap::proto_name(p->top);
        text[3] = p->info;
      }
      for (int c = 0; c < kCols; ++c) {
        lv_obj_t* l = s.cell[c];
        if (cols[c].w == 0) {
          lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
          continue;
        }
        lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_x(l, cols[c].x);
        lv_obj_set_width(l, cols[c].w - (c + 1 < kCols && cols[c + 1].w ? 3 : 0));
        lv_label_set_text(l, text[c].c_str());
        lv_obj_set_style_text_color(l, lv_color_hex(fg), 0);
      }
    }
    if (n == 0) {
      std::string msg;
      if (app_.capture.running()) msg = app_.from_file ? "Reading the file..." : "Waiting for packets on " + app_.source + "...";
      else if (!app_.packets.empty()) msg = "No packets match the display filter. Press / to change it.";
      else msg = "No packets. Press Space to capture again.";
      lv_label_set_text(empty_, msg.c_str());
      lv_obj_remove_flag(empty_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(empty_, LV_OBJ_FLAG_HIDDEN);
    }
    update_bars();
  }

  void update_bars() {
    const auto st = app_.capture.status();
    const bool live = !app_.from_file;
    const bool recording = st.running && !st.file.empty() && st.error.empty();
    uint32_t pill = color::kStopped;
    const char* state = live ? "STOPPED" : "FILE";
    if (st.running) {
      pill = recording ? color::kBad : live ? color::kGood : color::kAccent;
      state = !live ? "READING" : recording ? "\xE2\x97\x8F REC" : "LIVE";  // ● REC
      if (live && app_.tap_capture) state = recording ? "\xE2\x97\x8F TAP" : "TAP";
    } else if (!live) {
      pill = color::kAccent;
    }
    lv_obj_set_style_bg_color(pill_, lv_color_hex(pill), 0);
    lv_label_set_text(pill_, state);
    std::string title = app_.source;
    const int64_t span = app_.stats.packets() > 1 ? app_.stats.last_us() - app_.stats.first_us() : 0;
    if (span > 0) {
      const int64_t secs = span / 1000000;
      char b[24];
      if (secs >= 3600) snprintf(b, sizeof b, "  %lld:%02lld:%02lld", static_cast<long long>(secs / 3600),
                                 static_cast<long long>(secs / 60 % 60), static_cast<long long>(secs % 60));
      else snprintf(b, sizeof b, "  %02lld:%02lld", static_cast<long long>(secs / 60), static_cast<long long>(secs % 60));
      title += b;
    }
    lv_label_set_text(title_, title.c_str());

    std::string counts;
    const auto rate = app_.stats.rate(app_.stats.last_us());
    if (live && st.running) counts = std::to_string(rate.size() >= 2 ? rate[rate.size() - 2] : 0) + "/s  ";
    if (live && !st.file.empty()) counts += cap::human_bytes(st.file_bytes) + (recording ? "" : " saved");
    else counts += cap::human_bytes(app_.stats.bytes());
    lv_label_set_text(counts_, counts.c_str());
    lv_obj_align(counts_, LV_ALIGN_RIGHT_MID, -4, 0);

    // Sparkline: the last complete seconds, scaled to their own peak. Hidden when nothing is moving.
    uint32_t peak = 0;
    const size_t n_rate = rate.size();
    const size_t first = n_rate > kSpark + 1 ? n_rate - kSpark - 1 : 0;
    for (size_t i = first; i + 1 < n_rate; ++i) peak = std::max(peak, rate[i]);
    lv_obj_update_layout(toolbar_);
    const int pill_w = lv_obj_get_width(pill_);
    const int counts_x = lv_obj_get_x(counts_);
    const int spark_x = counts_x - kSpark * 2 - 6;
    const bool spark = peak > 0 && spark_x > pill_w + 60;
    if (spark) {
      lv_obj_remove_flag(spark_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_pos(spark_, spark_x, 2);
      const int h = kToolbarH - 4;
      for (int i = 0; i < kSpark; ++i) {
        const size_t idx = first + static_cast<size_t>(i);
        const uint32_t v = idx + 1 < n_rate ? rate[idx] : 0;
        const int bh = v ? std::max(1, static_cast<int>(static_cast<int64_t>(v) * h / peak)) : 0;
        lv_obj_set_height(spark_bar_[i], bh);
        lv_obj_set_y(spark_bar_[i], h - bh);
      }
    } else {
      lv_obj_add_flag(spark_, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_x(title_, 3 + pill_w + 5);
    lv_obj_set_y(title_, (kToolbarH - lv_font_get_line_height(app_.fonts.bold)) / 2);
    lv_obj_set_width(title_, std::max(20, (spark ? spark_x : counts_x) - (3 + pill_w + 5) - 4));

    const uint64_t total = app_.stats.packets();
    std::string s = "Packets: " + cap::human_count(total);
    if (!app_.display.empty()) {
      const double pct = total ? 100.0 * static_cast<double>(app_.shown.size()) / static_cast<double>(total) : 0;
      char b[48];
      snprintf(b, sizeof b, "  Displayed: %zu (%.1f%%)", app_.shown.size(), pct);
      s += b;
    }
    lv_label_set_text(status_, s.c_str());
    std::string right;
    const uint64_t drops = st.kernel_drops + st.queue_drops;
    if (drops) right = "Dropped: " + cap::human_count(drops);
    else if (app_.packets.dropped()) right = "Oldest " + cap::human_count(app_.packets.dropped()) + " out of list";
    else if (follow_ && st.running) right = "Following";
    else right = addr_cols_ ? "Tab: info" : "Tab: addresses";
    lv_label_set_text(status_right_, right.c_str());
    lv_obj_set_style_text_color(status_right_, lv_color_hex(drops ? color::kBad : color::kDim), 0);
    lv_obj_align(status_right_, LV_ALIGN_RIGHT_MID, -4, 0);
  }

  void start_stop() {
    if (app_.from_file) return;
    if (app_.capture.running()) {
      app_.stop_capture();
      follow_ = false;
      redraw();
      return;
    }
    App& app = app_;
    app_.confirm("Start a new capture?", "The packets in the list are cleared." +
                                             std::string(app.config.record ? " The last file stays saved." : " Save them first with W."),
                 [&app] { app.tap_capture && app.tap.running() ? app.start_tap_capture() : app.start_capture(); });
    follow_ = app_.config.autoscroll;
  }

  void edit_filter() {
    std::vector<std::string> presets;
    if (const cap::Packet* p = current(); p && !is_mac(p->src) && !p->src.empty()) presets.push_back("ip.addr==" + p->src);
    for (const auto& r : app_.config.recent_filters) presets.push_back(r);
    for (const char* p : kDisplayPresets) presets.emplace_back(p);
    App& app = app_;
    const int linktype = app_.capture.linktype();
    app_.ask_filter(
        "Display filter", app_.display.expr(), presets,
        [linktype](const std::string& f) {
          cap::Filter t;
          std::string err;
          return t.compile(f, linktype, err, cap::Filter::Kind::Display) ? std::string() : err;
        },
        [&app](const std::string& f) {
          std::string err;
          if (!app.set_display_filter(f, err)) app.error(err);
          app.config.remember_filter(f);
          app.save();
        });
  }

  // Wireshark's "Conversation filter": only the packets between these two hosts.
  void filter_conversation() {
    const cap::Packet* p = current();
    if (!p || p->src.empty() || p->dst.empty()) return;
    std::string f = is_mac(p->src) ? "ether host " + p->src + " and ether host " + p->dst
                                   : "host " + p->src + " and host " + p->dst;
    std::string err;
    if (!app_.set_display_filter(f, err)) app_.error(err);
    else app_.info("Showing the conversation. / changes the filter");
  }

  const cap::Packet* current() const {
    if (app_.shown.empty()) return nullptr;
    return app_.packet(app_.shown[static_cast<size_t>(std::clamp(sel_, 0, static_cast<int>(app_.shown.size()) - 1))]);
  }

  void save() {
    if (app_.packets.empty()) {
      app_.info("No packets to save");
      return;
    }
    const cap::Volume v = app_.save_volume();
    if (app_.display.empty()) {
      App& app = app_;
      app_.confirm("Save " + cap::human_count(app_.packets.size()) + " packets?", "To " + v.dir(),
                   [&app] { save_packets(app, false); });
      return;
    }
    App& app = app_;
    app_.pick("Save to " + v.label,
              {"Displayed packets (" + cap::human_count(app_.shown.size()) + ")",
               "All packets in the list (" + cap::human_count(app_.packets.size()) + ")"},
              [&app](int i) { save_packets(app, i == 0); });
  }

  void info() {
    const auto st = app_.capture.status();
    std::vector<std::string> lines;
    lines.push_back(std::string(app_.from_file ? "File: " : "Interface: ") + st.source);
    lines.push_back("Link type: " + std::to_string(app_.capture.linktype()) +
                    (app_.capture.linktype() == 1 ? " (Ethernet)" : app_.capture.linktype() == 127 ? " (802.11 radiotap)" : ""));
    if (!app_.from_file) {
      lines.push_back("Capture filter: " + (app_.config.capture_filter.empty() ? std::string("none") : app_.config.capture_filter));
      lines.push_back("Kernel drops: " + cap::human_count(st.kernel_drops) + ", screen drops: " + cap::human_count(st.queue_drops));
    }
    lines.push_back("Packets: " + cap::human_count(app_.stats.packets()) + ", " + cap::human_bytes(app_.stats.bytes()));
    lines.push_back("In the list: " + cap::human_count(app_.packets.size()) + " (" + cap::human_bytes(app_.packets.memory_bytes()) + " RAM)");
    if (!st.file.empty()) {
      lines.push_back("");
      lines.push_back("Recording to:");
      lines.push_back(st.file);
      lines.push_back(cap::human_bytes(st.file_bytes) + (st.files > 1 ? " in " + std::to_string(st.files) + " files" : ""));
    }
    if (!st.error.empty()) {
      lines.push_back("");
      lines.push_back(st.error);
    }
    app_.show_text("Capture", lines, false);
  }

  void leave() {
    if (!app_.capture.running() || app_.from_file) {
      if (app_.from_file) app_.capture.stop();
      app_.nav->pop();
      return;
    }
    App& app = app_;
    app_.pick("The capture is running",
              {"Stop it and go back", "Keep capturing in the background", "Stay here"}, [&app](int i) {
                if (i == 0) {
                  app.stop_capture();
                  app.nav->pop();
                } else if (i == 1) {
                  app.nav->pop();
                }
              });
  }

  lv_obj_t* toolbar_;
  lv_obj_t* pill_;
  lv_obj_t* spark_;
  lv_obj_t* spark_bar_[kSpark];
  lv_obj_t* title_;
  lv_obj_t* counts_;
  lv_obj_t* filter_bar_;
  lv_obj_t* filter_label_;
  lv_obj_t* col_head_;
  lv_obj_t* head_[kCols];
  lv_obj_t* rows_area_;
  lv_obj_t* empty_;
  lv_obj_t* status_bar_;
  lv_obj_t* status_;
  lv_obj_t* status_right_;
  std::vector<Slot> slots_;
  int sel_ = 0, top_ = 0;
  int gen_ = -1;
  uint32_t last_bar_ = 0;
  bool follow_ = true;
  bool addr_cols_ = false;
};

}  // namespace

std::unique_ptr<Screen> make_capture_screen(App& app) { return std::make_unique<CaptureScreen>(app); }

}  // namespace zeroshark::ui
