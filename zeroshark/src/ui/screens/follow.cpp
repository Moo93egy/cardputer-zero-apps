// Follow stream: one TCP or UDP conversation as text (or a hex dump), client in red, server in
// blue, as in Wireshark's "Follow TCP Stream" window.
#include <algorithm>
#include <cctype>
#include <cstdio>

#include "cap/follow.h"
#include "platform/platform.h"
#include "ui/app.h"

namespace zeroshark::ui {

namespace {

constexpr int kHeadH = 18;
constexpr int kFootH = 14;
constexpr int kRowH = 13;
constexpr size_t kMaxRows = 20000;

struct Colors {
  uint32_t client_bg, client_fg, server_bg, server_fg;
};

Colors stream_colors() {
  if (current_theme() == Theme::Dark) return {0x3A1F24, 0xFF9E9E, 0x1F2540, 0xA8BCFF};
  return {0xFBEDED, 0x7F0000, 0xEDEDFB, 0x00007F};  // Wireshark's
}

class FollowScreen : public Screen {
 public:
  FollowScreen(App& app, cap::Stream s)
      : Screen(app),
        stream_(std::move(s)),
        header_(root_, app.fonts, stream_.l4 == cap::Proto::Tcp ? "Follow TCP stream" : "Follow UDP stream"),
        list_(root_, app.fonts, 0, kHeadH, 320, platform::kScreenH - kHeadH - kFootH, kRowH, true) {
    header_.set_hint("Tab hex  B side  Enter filter");
    foot_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(foot_, platform::kScreenW - 8);
    lv_label_set_long_mode(foot_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(foot_, 4, platform::kScreenH - kFootH + 1);
    const int cw = std::max<int>(5, lv_font_get_glyph_width(app.fonts.mono, '0', '0'));
    cols_ = std::max(20, (platform::kScreenW - 8) / cw);
    // Mostly binary (Modbus, OPC UA, ...): start with the hex dump.
    size_t printable = 0, total = 0;
    for (const auto& c : stream_.chunks)
      for (uint8_t b : c.bytes) {
        ++total;
        if ((b >= 32 && b < 127) || b == '\n' || b == '\r' || b == '\t') ++printable;
      }
    hex_ = total > 0 && printable * 10 < total * 8;
    list_.set_empty_text("No data in this conversation (only handshakes or empty packets)");
    rebuild();
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Tab) {
      hex_ = !hex_;
      rebuild();
      return true;
    }
    if (k.key == Key::Char && (k.ch == 'b' || k.ch == 'B')) {
      side_ = (side_ + 1) % 3;
      rebuild();
      return true;
    }
    if (k.key == Key::Enter) {  // show only this conversation in the packet list
      std::string err;
      const std::string f = stream_.filter;
      App& app = app_;
      app.nav->pop();  // destroys this screen: only locals from here on
      if (!app.set_display_filter(f, err)) app.error(err);
      else app.info("Showing this conversation. / changes the filter");
      return true;
    }
    return list_.handle_key(k);
  }

 private:
  void rebuild() {
    const Colors col = stream_colors();
    std::vector<ListView::Row> rows;
    const auto add = [&](std::string text, bool client) {
      if (rows.size() >= kMaxRows) return;
      ListView::Row r;
      r.text = std::move(text);
      r.bg = client ? col.client_bg : col.server_bg;
      r.fg = client ? col.client_fg : col.server_fg;
      rows.push_back(std::move(r));
    };
    for (const auto& c : stream_.chunks) {
      if ((side_ == 1 && !c.from_client) || (side_ == 2 && c.from_client)) continue;
      if (c.missing) {
        ListView::Row r;
        r.text = "[" + std::to_string(c.missing) + " bytes missing in the capture]";
        r.dim = true;
        rows.push_back(std::move(r));
        continue;
      }
      if (hex_) hex_rows(c, add);
      else text_rows(c, add);
      if (rows.size() >= kMaxRows) break;
    }
    list_.set_rows(std::move(rows));
    std::string f = cap::human_bytes(stream_.client_bytes) + " from client, " + cap::human_bytes(stream_.server_bytes) +
                    " from server, " + cap::human_count(stream_.packets) + " packets";
    if (stream_.retransmissions) f += ", " + std::to_string(stream_.retransmissions) + " repeated";
    if (stream_.truncated) f += " (shortened)";
    static const char* const kSide[] = {"", "  [client only]", "  [server only]"};
    lv_label_set_text(foot_, (f + kSide[side_]).c_str());
    header_.set_title(stream_.title());
  }

  template <class Add>
  void text_rows(const cap::StreamChunk& c, Add& add) {
    std::string line;
    const auto flush = [&]() {
      // Wrap long lines to the screen width.
      if (line.empty()) add(" ", c.from_client);
      for (size_t i = 0; i < line.size(); i += static_cast<size_t>(cols_)) add(line.substr(i, static_cast<size_t>(cols_)), c.from_client);
      line.clear();
    };
    for (size_t i = 0; i < c.bytes.size(); ++i) {
      const uint8_t b = c.bytes[i];
      if (b == '\n') {
        flush();
        continue;
      }
      if (b == '\r') continue;
      line += b == '\t' ? ' ' : (b >= 32 && b < 127) ? static_cast<char>(b) : '.';
    }
    if (!line.empty()) flush();
  }

  template <class Add>
  void hex_rows(const cap::StreamChunk& c, Add& add) {
    const size_t per = cols_ >= 54 ? 12 : 8;
    for (size_t i = 0; i < c.bytes.size(); i += per) {
      char b[160];
      int n = std::snprintf(b, sizeof b, "%04zx ", i & 0xffff);
      for (size_t j = 0; j < per; ++j) {
        if (i + j < c.bytes.size()) n += std::snprintf(b + n, sizeof b - static_cast<size_t>(n), "%02x ", c.bytes[i + j]);
        else n += std::snprintf(b + n, sizeof b - static_cast<size_t>(n), "   ");
        if (j == per / 2 - 1) b[n++] = ' ';
      }
      b[n++] = ' ';
      for (size_t j = 0; j < per && i + j < c.bytes.size(); ++j) {
        const uint8_t v = c.bytes[i + j];
        b[n++] = (v >= 32 && v < 127) ? static_cast<char>(v) : '.';
      }
      b[n] = 0;
      add(b, c.from_client);
    }
  }

  cap::Stream stream_;
  Header header_;
  ListView list_;
  lv_obj_t* foot_;
  int cols_ = 45;
  bool hex_ = false;
  int side_ = 0;  // 0 both, 1 client, 2 server
};

}  // namespace

void follow_packet(App& app, const cap::Packet& p) {
  cap::Stream s;
  std::string why;
  if (!cap::follow_stream(app.packets, app.capture.linktype(), p, s, why)) {
    app.info(why);
    return;
  }
  app.nav->push(std::make_unique<FollowScreen>(app, std::move(s)));
}

}  // namespace zeroshark::ui
