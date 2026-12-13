// Consoles: a text terminal (node shell, container console, VM serial port, via termproxy) and the
// VM screen (noVNC's protocol, via vncproxy). Every key goes to the server; fn+Q leaves.
#include <algorithm>
#include <cstring>

#include "pve/console.h"
#include "pve/rfb.h"
#include "pve/term.h"
#include "platform/platform.h"
#include "ui/app.h"

namespace proxzero::ui {
namespace {

constexpr uint32_t kTermFg = 0xD8DEE6;
constexpr uint32_t kTermBg = 0x0B0E12;

// The emulator stores 0xRRGGBB (it resolves palette indexes itself) or kDefault.
uint32_t palette(uint32_t c, bool fg) {
  if (c == term::kDefault) return fg ? kTermFg : kTermBg;
  return c & 0xFFFFFF;
}

// Appends one code point as UTF-8.
void put_utf8(std::string& s, uint32_t cp) {
  if (cp < 0x80) {
    s += static_cast<char>(cp);
  } else if (cp < 0x800) {
    s += static_cast<char>(0xC0 | (cp >> 6));
    s += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    s += static_cast<char>(0xE0 | (cp >> 12));
    s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    s += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    s += static_cast<char>(0xF0 | (cp >> 18));
    s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    s += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

class TerminalScreen : public Screen {
 public:
  TerminalScreen(App& app, std::string path, std::string title)
      : Screen(app), path_(std::move(path)), title_(std::move(title)), font_(app.fonts.mono) {
    lv_obj_set_style_bg_color(root_, lv_color_hex(kTermBg), 0);
    cw_ = std::max<int>(1, lv_font_get_glyph_width(font_, 'M', 0));
    ch_ = std::max<int>(1, lv_font_get_line_height(font_));
    cols_ = std::max(20, (platform::kScreenW - 2) / cw_);
    rows_ = std::max(5, (platform::kScreenH - 2) / ch_);
    screen_ = std::make_unique<term::Screen>(cols_, rows_);
    view_ = lv_obj_create(root_);
    lv_obj_remove_style_all(view_);
    lv_obj_set_pos(view_, 1, 1);
    lv_obj_set_size(view_, cols_ * cw_, rows_ * ch_);
    lv_obj_add_event_cb(view_, &TerminalScreen::draw_cb, LV_EVENT_DRAW_MAIN, this);
    status_ = make_label(root_, app.fonts.small, color::kText, "");
    lv_obj_set_style_bg_color(status_, lv_color_hex(color::kCard), 0);
    lv_obj_set_style_bg_opa(status_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(status_, 4, 0);
    lv_obj_set_style_radius(status_, 4, 0);
    lv_obj_set_width(status_, 280);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(status_, LV_ALIGN_BOTTOM_MID, 0, -4);
    connect();
  }

  ~TerminalScreen() override {
    if (session_) session_->close();
  }

  bool wants_raw_keys() const override { return !closed_; }

  void tick(uint32_t now) override {
    if (!session_) return;
    std::string in = session_->take_incoming();
    if (!in.empty()) {
      screen_->feed(in);
      const std::string reply = screen_->take_reply();
      if (!reply.empty()) session_->send(reply);
      if (scroll_ != 0) scroll_ = 0;
    }
    const auto st = session_->state();
    if (st == pve::ConsoleSession::State::Open && !opened_) {
      opened_ = true;
      hint_until_ = now + 2500;
      show_status(title_ + "\nfn+Q leaves the console. fn+W / fn+E scroll back.");
    }
    if (opened_ && hint_until_ && static_cast<int32_t>(now - hint_until_) >= 0) {
      hint_until_ = 0;
      show_status("");
    }
    if (st == pve::ConsoleSession::State::Closed && !closed_) {
      closed_ = true;
      const std::string e = session_->error();
      show_status((e.empty() ? std::string("Console closed.") : "Console closed: " + e) + "\nEnter: connect again   Esc: back");
    }
    if (screen_->take_dirty()) lv_obj_invalidate(view_);
  }

  bool on_key(const KeyEvent& k) override {
    if (closed_) {
      if (k.key == Key::Enter) {
        connect();
        return true;
      }
      if (k.key == Key::Esc || k.key == Key::PlayPause) {
        app_.nav->pop();
        return true;
      }
      return true;
    }
    if (k.key == Key::PlayPause) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Prev || k.key == Key::Next) {
      const int step = rows_ / 2;
      scroll_ = std::clamp(scroll_ + (k.key == Key::Prev ? step : -step), 0, screen_->history_size());
      lv_obj_invalidate(view_);
      return true;
    }
    const std::string bytes = encode(k);
    if (!bytes.empty() && session_) {
      session_->send(bytes);
      if (scroll_) {
        scroll_ = 0;
        lv_obj_invalidate(view_);
      }
    }
    return true;
  }

 private:
  void connect() {
    if (session_) session_->close();
    closed_ = false;
    opened_ = false;
    scroll_ = 0;
    screen_ = std::make_unique<term::Screen>(cols_, rows_);
    show_status("Connecting to " + title_ + "...");
    session_ = std::make_unique<pve::ConsoleSession>(app_.client, pve::ConsoleSession::Kind::Terminal, path_, cols_, rows_);
    lv_obj_invalidate(view_);
  }

  void show_status(const std::string& s) {
    if (s.empty()) {
      lv_obj_add_flag(status_, LV_OBJ_FLAG_HIDDEN);
      return;
    }
    lv_label_set_text(status_, s.c_str());
    lv_obj_remove_flag(status_, LV_OBJ_FLAG_HIDDEN);
  }

  std::string encode(const KeyEvent& k) const {
    const bool app_keys = screen_->app_cursor_keys();
    auto arrow = [&](char c) { return std::string(app_keys ? "\x1bO" : "\x1b[") + c; };
    switch (k.key) {
      case Key::Up: return arrow('A');
      case Key::Down: return arrow('B');
      case Key::Right: return arrow('C');
      case Key::Left: return arrow('D');
      case Key::Enter: return "\r";
      case Key::Esc: return "\x1b";
      case Key::Tab: return "\t";
      case Key::Backspace: return "\x7f";
      case Key::Delete: return "\x1b[3~";
      case Key::Home: return "\x1b[H";
      case Key::End: return "\x1b[F";
      case Key::PageUp: return "\x1b[5~";
      case Key::PageDown: return "\x1b[6~";
      case Key::Char: {
        char c = k.ch;
        if (k.ctrl) {
          if (c >= 'a' && c <= 'z') return std::string(1, static_cast<char>(c - 'a' + 1));
          if (c >= 'A' && c <= 'Z') return std::string(1, static_cast<char>(c - 'A' + 1));
          if (c == ' ' || c == '@' || c == '2') return std::string(1, '\0');
          if (c == '[') return "\x1b";
          if (c == '\\') return "\x1c";
          if (c == ']') return "\x1d";
          if (c == '/' || c == '_') return "\x1f";
        }
        return std::string(1, c);
      }
      default: return "";
    }
  }

  static void draw_cb(lv_event_t* e) {
    auto* self = static_cast<TerminalScreen*>(lv_event_get_user_data(e));
    self->draw(lv_event_get_layer(e));
  }

  void draw(lv_layer_t* layer) {
    lv_area_t origin;
    lv_obj_get_coords(view_, &origin);
    lv_draw_fill_dsc_t fill;
    lv_draw_fill_dsc_init(&fill);
    lv_draw_label_dsc_t label;
    lv_draw_label_dsc_init(&label);
    label.font = font_;
    label.text_local = 1;
    std::string run;
    for (int y = 0; y < rows_; ++y) {
      const auto& row = screen_->row(y, scroll_);
      const int top = origin.y1 + y * ch_;
      int x = 0;
      const int n = std::min<int>(cols_, static_cast<int>(row.size()));
      while (x < n) {
        const term::Cell& c0 = row[static_cast<size_t>(x)];
        auto colors = [&](const term::Cell& c, uint32_t& fg, uint32_t& bg) {
          fg = palette(c.fg, true);
          bg = palette(c.bg, false);
          if (c.attr & term::kInverse) std::swap(fg, bg);
          if (c.attr & term::kDim) fg = ((fg >> 1) & 0x7F7F7F);
        };
        uint32_t fg0, bg0;
        colors(c0, fg0, bg0);
        int end = x + 1;
        while (end < n) {
          uint32_t fg, bg;
          colors(row[static_cast<size_t>(end)], fg, bg);
          if (fg != fg0 || bg != bg0 || row[static_cast<size_t>(end)].attr != c0.attr) break;
          ++end;
        }
        if (bg0 != kTermBg) {
          lv_area_t a = {origin.x1 + x * cw_, top, origin.x1 + end * cw_ - 1, top + ch_ - 1};
          fill.color = lv_color_hex(bg0);
          lv_draw_fill(layer, &fill, &a);
        }
        run.clear();
        bool any = false;
        for (int i = x; i < end; ++i) {
          const uint32_t cp = row[static_cast<size_t>(i)].ch;
          if (cp != ' ' && cp != 0) any = true;
          put_utf8(run, cp ? cp : ' ');
        }
        if (any) {
          // One label per run; the font is monospaced so the columns line up.
          lv_area_t a = {origin.x1 + x * cw_, top, origin.x1 + end * cw_ + cw_, top + ch_ - 1};
          label.color = lv_color_hex(fg0);
          label.text = run.c_str();
          label.decor = (c0.attr & term::kUnderline) ? LV_TEXT_DECOR_UNDERLINE : LV_TEXT_DECOR_NONE;
          lv_draw_label(layer, &label, &a);
        }
        x = end;
      }
    }
    // Cursor: an underline block in the accent colour.
    if (scroll_ == 0 && screen_->cursor_visible() && opened_) {
      const int cx = std::min(screen_->cursor_x(), cols_ - 1);
      lv_area_t a = {origin.x1 + cx * cw_, origin.y1 + screen_->cursor_y() * ch_ + ch_ - 2, origin.x1 + cx * cw_ + cw_ - 1,
                     origin.y1 + screen_->cursor_y() * ch_ + ch_ - 1};
      fill.color = lv_color_hex(color::kAccent);
      lv_draw_fill(layer, &fill, &a);
    }
    if (scroll_ > 0) {
      lv_area_t a = {origin.x2 - 3, origin.y1, origin.x2, origin.y1 + 20};
      fill.color = lv_color_hex(color::kAccent);
      lv_draw_fill(layer, &fill, &a);
    }
  }

  std::string path_;
  std::string title_;
  const lv_font_t* font_;
  int cw_ = 7, ch_ = 13, cols_ = 45, rows_ = 13;
  std::unique_ptr<term::Screen> screen_;
  std::unique_ptr<pve::ConsoleSession> session_;
  lv_obj_t* view_;
  lv_obj_t* status_;
  int scroll_ = 0;
  bool opened_ = false;
  bool closed_ = false;
  uint32_t hint_until_ = 0;
};

// The VM screen, scaled down to fit (box filter, so text stays readable) or zoomed 2x and panned.
class VncScreen : public Screen {
 public:
  VncScreen(App& app, std::string path, std::string title) : Screen(app), path_(std::move(path)), title_(std::move(title)) {
    lv_obj_set_style_bg_color(root_, lv_color_hex(0x000000), 0);
    buf_.assign(static_cast<size_t>(platform::kScreenW * platform::kScreenH), 0);
    canvas_ = lv_canvas_create(root_);
    lv_canvas_set_buffer(canvas_, buf_.data(), platform::kScreenW, platform::kScreenH, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(canvas_, 0, 0);
    status_ = make_label(root_, app.fonts.small, color::kText, "");
    lv_obj_set_style_bg_color(status_, lv_color_hex(color::kCard), 0);
    lv_obj_set_style_bg_opa(status_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(status_, 4, 0);
    lv_obj_set_style_radius(status_, 4, 0);
    lv_obj_set_width(status_, 290);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(status_, LV_ALIGN_BOTTOM_MID, 0, -4);
    connect();
  }

  ~VncScreen() override {
    if (session_) session_->close();
  }

  bool wants_raw_keys() const override { return !closed_; }

  void tick(uint32_t now) override {
    if (!session_) return;
    const auto st = session_->state();
    if (st == pve::ConsoleSession::State::Open && !rfb_) {
      rfb_ = std::make_unique<rfb::Client>(session_->vnc_password());
      hint_until_ = now + 3000;
      show_status(title_ + "\nfn+Q leave  fn+E zoom  fn+W move view  fn+S Ctrl+Alt+Del");
    }
    if (rfb_) {
      const std::string in = session_->take_incoming();
      if (!in.empty() && !rfb_->feed(in.data(), in.size())) {
        show_status("VNC error: " + rfb_->error());
      }
      if (rfb_->ready() && !rfb_->waiting_update() && static_cast<int32_t>(now - next_request_) >= 0) {
        rfb_->request_update(asked_full_);
        asked_full_ = true;
        next_request_ = now + 80;
      }
      flush();
      if (rfb_->take_dirty() || layout_dirty_) {
        layout_dirty_ = false;
        render();
      }
    }
    if (hint_until_ && static_cast<int32_t>(now - hint_until_) >= 0) {
      hint_until_ = 0;
      show_status("");
    }
    if (st == pve::ConsoleSession::State::Closed && !closed_) {
      closed_ = true;
      const std::string e = session_->error();
      show_status((e.empty() ? std::string("Console closed.") : "Console closed: " + e) + "\nEnter: connect again   Esc: back");
    }
  }

  bool on_key(const KeyEvent& k) override {
    if (closed_) {
      if (k.key == Key::Enter) connect();
      else if (k.key == Key::Esc || k.key == Key::PlayPause) app_.nav->pop();
      return true;
    }
    switch (k.key) {
      case Key::PlayPause: app_.nav->pop(); return true;
      case Key::Next:  // zoom
        zoom_ = !zoom_;
        layout_dirty_ = true;
        app_.toast->show(zoom_ ? "Zoom 2x (fn+W moves the view)" : "Fit to screen", Toast::Kind::Info, 1200);
        return true;
      case Key::Prev:  // next part of the screen while zoomed
        if (zoom_) {
          pan_ = (pan_ + 1) % 9;
          layout_dirty_ = true;
        }
        return true;
      case Key::VolumeDown:  // Ctrl+Alt+Del
        if (rfb_ && rfb_->ready()) {
          rfb_->key(rfb::keysym::kControlL, true);
          rfb_->key(rfb::keysym::kAltL, true);
          rfb_->key(rfb::keysym::kDelete, true);
          rfb_->key(rfb::keysym::kDelete, false);
          rfb_->key(rfb::keysym::kAltL, false);
          rfb_->key(rfb::keysym::kControlL, false);
          flush();
          app_.toast->show("Sent Ctrl+Alt+Del", Toast::Kind::Info, 1200);
        }
        return true;
      default: break;
    }
    if (!rfb_ || !rfb_->ready()) return true;
    uint32_t sym = 0;
    bool shift = false;
    switch (k.key) {
      case Key::Up: sym = rfb::keysym::kUp; break;
      case Key::Down: sym = rfb::keysym::kDown; break;
      case Key::Left: sym = rfb::keysym::kLeft; break;
      case Key::Right: sym = rfb::keysym::kRight; break;
      case Key::Enter: sym = rfb::keysym::kReturn; break;
      case Key::Esc: sym = rfb::keysym::kEscape; break;
      case Key::Tab: sym = rfb::keysym::kTab; break;
      case Key::Backspace: sym = rfb::keysym::kBackspace; break;
      case Key::Delete: sym = rfb::keysym::kDelete; break;
      case Key::Home: sym = rfb::keysym::kHome; break;
      case Key::End: sym = rfb::keysym::kEnd; break;
      case Key::PageUp: sym = rfb::keysym::kPageUp; break;
      case Key::PageDown: sym = rfb::keysym::kPageDown; break;
      case Key::VolumeUp: sym = rfb::keysym::kSuperL; break;
      case Key::Char:
        sym = static_cast<unsigned char>(k.ch);
        if (k.ctrl && k.ch >= 'A' && k.ch <= 'Z') sym = static_cast<uint32_t>(k.ch - 'A' + 'a');
        shift = !k.ctrl && rfb::needs_shift(k.ch);
        break;
      default: return true;
    }
    if (k.ctrl) rfb_->key(rfb::keysym::kControlL, true);
    if (shift) rfb_->key(rfb::keysym::kShiftL, true);
    rfb_->key(sym, true);
    rfb_->key(sym, false);
    if (shift) rfb_->key(rfb::keysym::kShiftL, false);
    if (k.ctrl) rfb_->key(rfb::keysym::kControlL, false);
    flush();
    return true;
  }

 private:
  void connect() {
    if (session_) session_->close();
    rfb_.reset();
    closed_ = false;
    asked_full_ = false;
    std::fill(buf_.begin(), buf_.end(), 0);
    lv_obj_invalidate(canvas_);
    show_status("Connecting to the screen of " + title_ + "...");
    session_ = std::make_unique<pve::ConsoleSession>(app_.client, pve::ConsoleSession::Kind::Vnc, path_);
  }

  void flush() {
    if (!rfb_ || !session_) return;
    const std::string out = rfb_->take_out();
    if (!out.empty()) session_->send(out);
  }

  void show_status(const std::string& s) {
    if (s.empty()) {
      lv_obj_add_flag(status_, LV_OBJ_FLAG_HIDDEN);
      return;
    }
    lv_label_set_text(status_, s.c_str());
    lv_obj_remove_flag(status_, LV_OBJ_FLAG_HIDDEN);
  }

  // Scales the server's screen into the 320x170 canvas.
  void render() {
    const int sw = rfb_->width(), sh = rfb_->height();
    const auto& src = rfb_->pixels();
    std::fill(buf_.begin(), buf_.end(), 0);
    if (sw <= 0 || sh <= 0 || src.size() < static_cast<size_t>(sw) * static_cast<size_t>(sh)) {
      lv_obj_invalidate(canvas_);
      return;
    }
    const int W = platform::kScreenW;
    const int H = platform::kScreenH;
    // Source rectangle shown.
    double fx = 0, fy = 0, fw = sw, fh = sh;
    if (zoom_) {
      fw = std::min<double>(sw, W * 2.0);
      fh = std::min<double>(sh, H * 2.0);
      const int px = pan_ % 3, py = pan_ / 3;
      fx = (sw - fw) * px / 2.0;
      fy = (sh - fh) * py / 2.0;
    }
    const double scale = std::min(W / fw, H / fh);
    const int dw = std::max(1, static_cast<int>(fw * scale)), dh = std::max(1, static_cast<int>(fh * scale));
    const int ox = (W - dw) / 2, oy = (H - dh) / 2;
    for (int y = 0; y < dh; ++y) {
      const int sy0 = static_cast<int>(fy + y / scale);
      const int sy1 = std::max(sy0 + 1, std::min(sh, static_cast<int>(fy + (y + 1) / scale)));
      for (int x = 0; x < dw; ++x) {
        const int sx0 = static_cast<int>(fx + x / scale);
        const int sx1 = std::max(sx0 + 1, std::min(sw, static_cast<int>(fx + (x + 1) / scale)));
        uint32_t r = 0, g = 0, b = 0, n = 0;
        for (int yy = sy0; yy < sy1 && yy < sh; ++yy) {
          const uint16_t* line = &src[static_cast<size_t>(yy) * static_cast<size_t>(sw)];
          for (int xx = sx0; xx < sx1 && xx < sw; ++xx) {
            const uint16_t p = line[xx];
            r += p >> 11, g += (p >> 5) & 0x3F, b += p & 0x1F, ++n;
          }
        }
        if (!n) continue;
        const uint16_t out = static_cast<uint16_t>(((r / n) << 11) | ((g / n) << 5) | (b / n));
        buf_[static_cast<size_t>(oy + y) * W + static_cast<size_t>(ox + x)] = out;
      }
    }
    lv_obj_invalidate(canvas_);
  }

  std::string path_;
  std::string title_;
  std::vector<uint16_t> buf_;
  lv_obj_t* canvas_;
  lv_obj_t* status_;
  std::unique_ptr<pve::ConsoleSession> session_;
  std::unique_ptr<rfb::Client> rfb_;
  bool closed_ = false;
  bool asked_full_ = false;
  bool zoom_ = false;
  bool layout_dirty_ = false;
  int pan_ = 4;
  uint32_t next_request_ = 0;
  uint32_t hint_until_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_terminal_screen(App& app, const std::string& path, const std::string& title) {
  return std::make_unique<TerminalScreen>(app, path, title);
}

std::unique_ptr<Screen> make_vnc_screen(App& app, const std::string& path, const std::string& title) {
  return std::make_unique<VncScreen>(app, path, title);
}

}  // namespace proxzero::ui
