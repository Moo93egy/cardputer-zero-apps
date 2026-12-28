// A running session. Every key goes to the other side; fn+Q opens the menu, fn+W and fn+E scroll,
// fn+S and fn+D change the size of the letters.
#include <algorithm>
#include <ctime>
#include <filesystem>

#include "core/files.h"
#include "platform/platform.h"
#include "term/render.h"
#include "ui/form.h"

namespace zutty::ui {
namespace {

using net::TermKey;
constexpr int kW = platform::kScreenW, kH = platform::kScreenH;

class TerminalScreen : public Screen {
 public:
  TerminalScreen(App& app, std::shared_ptr<net::Session> s) : Screen(app), s_(std::move(s)), pixels_(static_cast<size_t>(kW) * kH) {
    canvas_ = lv_canvas_create(root_);
    lv_canvas_set_buffer(canvas_, pixels_.data(), kW, kH, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(canvas_, 0, 0);
    status_ = make_label(root_, app.fonts.small, color::kText, "");
    lv_obj_set_style_bg_color(status_, lv_color_hex(color::kPanel), 0);
    lv_obj_set_style_bg_opa(status_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(status_, 1, 0);
    lv_obj_set_style_border_color(status_, lv_color_hex(color::kAccent), 0);
    lv_obj_set_style_pad_all(status_, 5, 0);
    lv_obj_set_style_radius(status_, 5, 0);
    lv_obj_set_width(status_, 300);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_WRAP);
    if (!s_->closed()) show("fn+Q menu   fn+W, fn+E scroll   fn+S, fn+D letters", 3000);
  }

  bool wants_raw_keys() const override { return true; }
  void on_show() override {
    draw_ = true;
    last_state_ = -1;
  }

  void tick(uint32_t now) override {
    const auto* l = s_->link();
    // ssh says nothing until the host has answered.
    const bool connecting = l && (l->state() == net::Link::State::Connecting || (s_->open() && !s_->is_helper() && s_->profile.kind == Kind::Ssh && !l->received()));
    const int state = s_->asking() ? 10 : connecting ? 12 : l ? static_cast<int>(l->state()) : 11;
    if (state != last_state_) {
      last_state_ = state;
      if (connecting) show("Connecting to " + s_->title() + " ...", 0);
      else if (s_->closed()) show_end();
      else if (!hide_at_) hide();
    }
    if (hide_at_ && static_cast<int32_t>(now - hide_at_) >= 0) hide();
    if (probing_)
      if (auto* p = s_->serial(); p && p->baud() != s_->profile.baud) probing_ = false, s_->profile.baud = p->baud(), app_.remember_look(*s_);
    if (s_->screen.take_bell()) flash_ = now + 120, draw_ = true;
    if (flash_ && static_cast<int32_t>(now - flash_) >= 0) flash_ = 0, draw_ = true;
    if (s_->screen.take_dirty()) draw_ = true;
    if (draw_ && now - drawn_ >= 25) {
      drawn_ = now;
      draw_ = false;
      draw();
    }
  }

  bool on_key(const KeyEvent& k) override {
    if (hide_at_) hide();
    if (copying_) return copy_key(k), true;
    switch (k.key) {
      case Key::PlayPause: menu(); return true;
      case Key::Prev: scroll(-std::max(1, view_rows() / 2)); return true;
      case Key::Next: scroll(std::max(1, view_rows() / 2)); return true;
      case Key::VolumeDown: font(s_->profile.font - 1); return true;
      case Key::VolumeUp: font(s_->profile.font + 1); return true;
      default: break;
    }
    if (s_->closed()) {
      if (k.key == Key::Esc) {
        app_.drop(s_.get());
        app_.nav->pop();
      } else if (k.key == Key::Enter && !s_->is_helper()) {
        again();
      } else if (k.key == Key::Enter) {
        app_.drop(s_.get());
        app_.nav->pop();
      } else if (k.key == Key::Char && std::tolower(static_cast<unsigned char>(k.ch)) == 'o' && s_->hint() == net::Session::Hint::OldDevice) {
        allow_old();
      } else if (k.key == Key::Char && std::tolower(static_cast<unsigned char>(k.ch)) == 'f' && s_->hint() == net::Session::Hint::HostKeyChanged) {
        forget_key();
      }
      return true;
    }
    if (scrolled_) scrolled_ = false, draw_ = true;
    send(k);
    return true;
  }

 private:
  const term::BitmapFont& bitmap() const { return term::kFonts[std::clamp(s_->profile.font, 0, term::kFontCount - 1)]; }
  int view_rows() const { return std::min(kH / bitmap().h, s_->screen.rows()); }
  int view_cols() const { return std::min(kW / bitmap().w, s_->screen.cols()); }

  // ---------- lines wider than the picture ----------

  // Only where the other side can't know the width. Full-screen programs keep their columns, the view moves instead.
  bool folding() const {
    const Kind k = s_->profile.kind;
    return (k == Kind::Serial || k == Kind::Raw) && !s_->is_helper() && !s_->profile.fixed_size && !s_->screen.full_screen() && s_->screen.cols() >= view_cols();
  }

  // The rows of the line that starts at id.
  std::vector<term::Piece> pieces(int64_t id) const {
    const auto& scr = s_->screen;
    const int64_t at = copying_ ? mark_id_ : scr.first_live() + scr.cursor_y();
    const int keep = at >= id && at < term::line_after(scr, id) ? static_cast<int>(at - id) * scr.cols() + (copying_ ? mark_x_ : scr.cursor_x()) : -1;
    return term::fold(scr, id, view_cols(), keep);
  }
  int64_t last_line() const { return s_->screen.first_live() + s_->screen.rows() - 1; }

  // Moves top_ and sub_ (the piece of that line) by rows of the picture.
  void move_top(int n) {
    for (; n < 0; ++n) {
      if (sub_ > 0) --sub_;
      else if (top_ > s_->screen.oldest()) top_ = term::line_start(s_->screen, top_ - 1), sub_ = static_cast<int>(pieces(top_).size()) - 1;
    }
    for (; n > 0; --n) {
      if (sub_ + 1 < static_cast<int>(pieces(top_).size())) ++sub_;
      else if (const int64_t next = term::line_after(s_->screen, top_); next <= last_line()) top_ = next, sub_ = 0;
    }
  }

  // The live screen from its top, or its end when folding made it too long.
  void top_to_live() {
    const auto& scr = s_->screen;
    const int64_t cursor = scr.first_live() + scr.cursor_y();
    int64_t last = last_line();
    while (last > cursor && term::line_length(scr.line(last)) == 0) --last;
    int all = 0, cursor_row = 0;
    const int64_t first = term::line_start(scr, scr.first_live());
    for (int64_t id = first; id <= last; id = term::line_after(scr, id)) {
      const auto p = pieces(id);
      if (cursor >= id)
        for (size_t i = 0; i < p.size(); ++i)
          if ((cursor - id) * scr.cols() + scr.cursor_x() >= p[i].x0) cursor_row = all + static_cast<int>(i);
      all += static_cast<int>(p.size());
    }
    top_ = first, sub_ = 0;
    move_top(std::min(cursor_row, std::max(0, all - view_rows())));
  }

  std::vector<term::Piece> folded_rows() {
    if (copying_) {
      const int64_t line = term::line_start(s_->screen, mark_id_);
      const auto p = pieces(line);
      int sub = 0;
      for (size_t i = 0; i < p.size(); ++i)
        if ((mark_id_ - line) * s_->screen.cols() + mark_x_ >= p[i].x0) sub = static_cast<int>(i);
      const auto before = [](int64_t a, int as, int64_t b, int bs) { return a < b || (a == b && as < bs); };
      const int64_t t = top_;
      const int ts = sub_;
      top_ = line, sub_ = sub;
      if (!before(line, sub, t, ts)) {  // not above the picture: only move it when the mark is below
        move_top(1 - view_rows());
        if (before(top_, sub_, t, ts)) top_ = t, sub_ = ts;
      }
    } else if (!scrolled_) {
      top_to_live();
    }
    std::vector<term::Piece> rows;
    top_ = std::max(top_, s_->screen.oldest());
    for (int64_t id = top_; id <= last_line() && static_cast<int>(rows.size()) < view_rows(); id = term::line_after(s_->screen, id)) {
      const auto p = pieces(id);
      rows.insert(rows.end(), p.begin() + (id == top_ ? std::min<int>(sub_, static_cast<int>(p.size()) - 1) : 0), p.end());
    }
    return rows;
  }

  void send(const KeyEvent& k) {
    if (k.alt) s_->type(27);
    switch (k.key) {
      case Key::Up: return s_->key(TermKey::Up);
      case Key::Down: return s_->key(TermKey::Down);
      case Key::Left: return s_->key(TermKey::Left);
      case Key::Right: return s_->key(TermKey::Right);
      case Key::Enter: return s_->key(TermKey::Enter);
      case Key::Esc: return s_->key(TermKey::Esc);
      case Key::Tab: return s_->key(TermKey::Tab);
      case Key::Backspace: return s_->key(TermKey::Backspace);
      case Key::Delete: return s_->key(TermKey::Delete);
      case Key::Home: return s_->key(TermKey::Home);
      case Key::End: return s_->key(TermKey::End);
      case Key::PageUp: return s_->key(TermKey::PageUp);
      case Key::PageDown: return s_->key(TermKey::PageDown);
      case Key::SwitchLanguage: return s_->type(k.ctrl ? 0 : ' ');
      case Key::Char: break;
      default: return;
    }
    const char c = k.ch;
    if (!k.ctrl) return s_->type(static_cast<unsigned char>(c));
    if (c >= '1' && c <= '9') return s_->key(static_cast<TermKey>(static_cast<int>(TermKey::F1) + (c - '1')));
    if (c == '0') return s_->key(TermKey::F10);
    if ((c >= 'a' && c <= 'z') || (c >= '@' && c <= '_')) return s_->type(static_cast<char32_t>(c & 31));
    if (c == '/' || c == '-') return s_->type(31);
    if (c == '?') return s_->type(127);
    s_->type(static_cast<unsigned char>(c));
  }

  // ---------- the picture ----------

  void draw() {
    const auto& scr = s_->screen;
    const int rows = view_rows(), cols = view_cols();
    term::View v;
    v.font = s_->profile.font;
    if (copying_) mark_id_ = std::clamp(mark_id_, scr.oldest(), scr.first_live() + scr.rows() - 1);
    if (folding()) v.rows = folded_rows();
    if (copying_) {
      if (!folding()) top_ = std::clamp(top_, mark_id_ - rows + 1, mark_id_);
      left_ = std::clamp(left_, mark_x_ - cols + 1, mark_x_);
      v.mark = true, v.mark_id = mark_id_, v.mark_x = mark_x_, v.selecting = selecting_, v.from_id = from_id_, v.from_x = from_x_;
    } else if (scrolled_) {
      if (top_ < scr.oldest()) top_ = scr.oldest(), sub_ = 0;
    } else if (!folding()) {
      // The live screen. When it is larger than the view, the view goes along with the cursor.
      const int64_t cy = scr.first_live() + scr.cursor_y();
      top_ = std::clamp(top_, std::max(scr.first_live(), cy - rows + 1), std::min(cy, scr.first_live() + scr.rows() - rows));
      if (scr.cursor_x() < left_ || scr.cursor_x() >= left_ + cols) left_ = scr.cursor_x() < cols ? 0 : scr.cursor_x() - cols * 2 / 3;
    }
    left_ = std::clamp(left_, 0, std::max(0, scr.cols() - cols));
    v.top = top_;
    v.left = left_;
    v.cursor = !s_->closed();
    const term::Scheme* sc = &term::kSchemes[0];
    for (const auto& x : term::kSchemes)
      if (s_->profile.scheme == x.id) sc = &x;
    term::render(scr, v, *sc, pixels_.data(), kW, kH);
    const auto px = [&](uint32_t c) { return static_cast<uint16_t>((c >> 8 & 0xF800) | (c >> 5 & 0x07E0) | (c >> 3 & 0x1F)); };
    if (scrolled_ || copying_) {  // how far back: a bar on the right
      const int64_t all = scr.first_live() + scr.rows() - scr.oldest();
      const int h = std::max(10, static_cast<int>(kH * rows / std::max<int64_t>(all, 1)));
      const int y = static_cast<int>((kH - h) * (top_ - scr.oldest()) / std::max<int64_t>(all - rows, 1));
      for (int i = std::max(0, y); i < std::min(kH, y + h); ++i)
        for (int x = kW - 3; x < kW; ++x) pixels_[static_cast<size_t>(i * kW + x)] = px(sc->cursor);
    }
    if (s_->logging())  // a red dot
      for (int y = 2; y < 6; ++y)
        for (int x = kW - 8; x < kW - 4; ++x) pixels_[static_cast<size_t>(y * kW + x)] = px(color::kBad);
    if (flash_)  // the bell
      for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x)
          if (x < 3 || y < 3 || x >= kW - 3 || y >= kH - 3) pixels_[static_cast<size_t>(y * kW + x)] = px(sc->cursor);
    lv_obj_invalidate(canvas_);
  }

  void show(const std::string& text, uint32_t ms) {
    lv_label_set_text(status_, text.c_str());
    lv_obj_remove_flag(status_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(status_, LV_ALIGN_BOTTOM_MID, 0, -4);
    hide_at_ = ms ? std::max<uint32_t>(1, app_.now + ms) : 0;
  }
  void hide() {
    hide_at_ = 0;
    if (!s_->closed()) lv_obj_add_flag(status_, LV_OBJ_FLAG_HIDDEN);
  }

  void show_end() {
    const std::string e = s_->error();
    if (s_->is_helper()) return show((e.empty() ? "Done" : e) + "\nEnter: back", 0);
    std::string t = e.empty() ? "The session ended." : e;
    if (s_->hint() == net::Session::Hint::OldDevice) t = "The device only knows outdated encryption.\nO: allow it for this session";
    if (s_->hint() == net::Session::Hint::HostKeyChanged) t = "The host's key is not the one from last time.\nF: read what that means, and forget the old key";
    show(t + "\nEnter: connect again   Esc: close", 0);
  }

  void again() {
    s_->reconnect();
    last_state_ = -1;
    hide();
    lv_obj_add_flag(status_, LV_OBJ_FLAG_HIDDEN);
    draw_ = true;
  }

  void allow_old() {
    app_.confirm("Allow outdated encryption?", "Old switches and controllers often know nothing newer. It is weak: someone on the same network could read along. Fine for a device on your own cable or network, not over the internet.", [this] {
      s_->profile.old_devices = true;
      if (Profile* p = app_.store.find(s_->saved_as); p && !s_->saved_as.empty()) p->old_devices = true, app_.save_store();
      again();
    });
  }

  void forget_key() {
    app_.confirm("Forget the old key?", "Normal after the device was replaced, reset or reinstalled. If nothing like that happened, someone may be answering in its place: then don't log in. Next, compare the new fingerprint before you say yes.", [this] {
      std::string out;
      zutty::run({"ssh-keygen", "-R", s_->known_host(), "-f", net::ssh_dir() + "/known_hosts"}, out);
      again();
    }, true);
  }

  // ---------- scrolling, letters ----------

  void scroll(int lines) {
    const auto& scr = s_->screen;
    if (folding()) {
      const int64_t t = top_;
      const int ts = sub_;
      top_to_live();
      const int64_t live = top_;
      const int live_sub = sub_;
      if (scrolled_) top_ = t, sub_ = ts;
      move_top(lines);
      scrolled_ = top_ < live || (top_ == live && sub_ < live_sub);
      draw_ = true;
      return;
    }
    const int64_t live = scr.first_live() + scr.rows() - view_rows();
    const int64_t from = scrolled_ ? top_ : live;
    top_ = std::max(from + lines, scr.oldest());
    sub_ = 0;
    scrolled_ = top_ < live;
    draw_ = true;
  }

  void font(int i) {
    if (i < 0 || i >= term::kFontCount) return;
    s_->profile.font = i;
    refit();
    show(std::to_string(view_cols()) + " x " + std::to_string(view_rows()), 900);
  }

  void refit() {
    int cols, rows;
    terminal_size(s_->profile, cols, rows);
    s_->resize(cols, rows);
    scrolled_ = false;
    left_ = 0;
    draw_ = true;
    app_.remember_look(*s_);
  }

  // ---------- copying ----------

  void start_copy() {
    copying_ = true;
    selecting_ = false;
    if (!scrolled_) top_ = std::max(s_->screen.oldest(), top_);
    mark_id_ = scrolled_ ? top_ : s_->screen.first_live() + s_->screen.cursor_y();
    mark_x_ = scrolled_ ? 0 : s_->screen.cursor_x();
    draw_ = true;
    show("Arrows move   Space: start   Enter: copy   Esc: back", 5000);
  }

  void copy_key(const KeyEvent& raw) {
    const KeyEvent k = translate_navigation_key(raw);
    draw_ = true;
    switch (k.key) {
      case Key::Up: --mark_id_; break;
      case Key::Down: ++mark_id_; break;
      case Key::Left: if (mark_x_ > 0) --mark_x_; break;
      case Key::Right: if (mark_x_ < s_->screen.cols() - 1) ++mark_x_; break;
      case Key::Prev: case Key::PageUp: mark_id_ -= view_rows() - 1; break;
      case Key::Next: case Key::PageDown: mark_id_ += view_rows() - 1; break;
      case Key::Home: mark_x_ = 0; break;
      case Key::End: mark_x_ = std::max(0, term::line_length(s_->screen.line(mark_id_)) - 1); break;
      case Key::Char:
        if (k.ch == ' ') selecting_ = !selecting_, from_id_ = mark_id_, from_x_ = mark_x_;
        break;
      case Key::Enter: {
        int64_t a = selecting_ ? from_id_ : mark_id_, b = mark_id_;
        int ax = selecting_ ? from_x_ : 0, bx = selecting_ ? mark_x_ : s_->screen.cols() - 1;  // nothing marked: the line
        if (a > b || (a == b && ax > bx)) std::swap(a, b), std::swap(ax, bx);
        app_.clipboard = s_->screen.text(a, ax, b, bx);
        app_.info("Copied. Paste is in the menu, fn+Q.");
        copying_ = scrolled_ = false;
        break;
      }
      case Key::Esc: case Key::PlayPause: copying_ = scrolled_ = false; break;
      default: break;
    }
  }

  // ---------- the menu ----------

  void menu() {
    std::vector<std::string> names;
    std::vector<std::function<void()>> acts;
    const auto add = [&](const std::string& n, std::function<void()> f) { names.push_back(n), acts.push_back(std::move(f)); };
    const bool live = !s_->closed();
    const Kind kind = s_->profile.kind;
    const bool helper = s_->is_helper();
    add("Leave it open, back to the list", [this] { app_.nav->pop(); });
    add("Close this session", [this] {
      app_.drop(s_.get());
      app_.nav->pop();
    });
    if (live) add("Special keys (F1 to F12 ...)", [this] { special(); });
    if (live && !helper && (kind == Kind::Serial || kind == Kind::Telnet)) add("Send a break", [this] {
      if (s_->link()) s_->link()->send_break();
      app_.info("Break sent");
    });
    add("Look around and copy", [this] { start_copy(); });
    if (live && !app_.clipboard.empty()) add("Paste \"" + app_.clipboard.substr(0, std::min<size_t>(24, app_.clipboard.find('\n'))) + "\"", [this] { paste(); });
    if (auto* p = s_->serial(); p && live) {
      add("Speed: " + std::to_string(p->baud()), [this] { speed(); });
      add("Find the speed", [this] { find_speed(); });
      if (s_->profile.flow != 2) add(std::string("Lines: DTR ") + (p->dtr() ? "on" : "off") + ", RTS " + (p->rts() ? "on" : "off"), [this] { lines(); });
    }
    add("Colours", [this] {
      std::vector<std::string> n;
      int sel = 0;
      for (int i = 0; i < term::kSchemeCount; ++i) {
        n.push_back(term::kSchemes[i].name);
        if (s_->profile.scheme == term::kSchemes[i].id) sel = i;
      }
      app_.pick("Colours", n, [this](int i) { s_->profile.scheme = term::kSchemes[i].id, draw_ = true, app_.remember_look(*s_); }, sel);
    });
    if (s_->logging()) add("Stop the log", [this] {
      s_->stop_log();
      app_.info("Saved: " + s_->log_path().substr(s_->log_path().rfind('/') + 1));
    });
    else if (live && !helper) add("Start a log", [this] {
      app_.choose_volume("Where to?", [this](const Volume& v) {
        const std::string e = s_->start_log(v.dir() + "/logs", 1);
        if (e.empty()) app_.info("Logging to Zutty/logs");
        else app_.error(e);
      });
    });
    add("Save the text to a file", [this] { save_text(); });
    if (!helper && s_->saved_as.empty()) add("Save this session", [this] { save_as(app_, s_); });
    if (!helper && kind == Kind::Ssh && !s_->profile.key.empty()) add("Put my key on this host", [this] { put_key(); });
    app_.pick(s_->title(), names, [acts](int i) { acts[static_cast<size_t>(i)](); });
  }

  void special() {
    static const std::vector<std::string> names = {"F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12", "Home", "End", "Page up", "Page down", "Insert", "Delete"};
    static const TermKey keys[] = {TermKey::F1, TermKey::F2, TermKey::F3, TermKey::F4, TermKey::F5, TermKey::F6, TermKey::F7, TermKey::F8, TermKey::F9, TermKey::F10, TermKey::F11, TermKey::F12, TermKey::Home, TermKey::End, TermKey::PageUp, TermKey::PageDown, TermKey::Insert, TermKey::Delete};
    app_.pick("Send a key", names, [this](int i) { s_->key(keys[i]); });
  }

  void paste() {
    const auto lines = std::count(app_.clipboard.begin(), app_.clipboard.end(), '\n');
    if (!lines) return s_->paste(app_.clipboard);
    app_.confirm("Paste " + std::to_string(lines + 1) + " lines?", app_.clipboard.substr(0, 300), [this] { s_->paste(app_.clipboard); });
  }

  void speed() {
    static const std::vector<uint32_t> v = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600};
    std::vector<std::string> n;
    int sel = 3;
    for (size_t i = 0; i < v.size(); ++i) {
      n.push_back(std::to_string(v[i]));
      if (s_->profile.baud == v[i]) sel = static_cast<int>(i);
    }
    app_.pick("Speed (baud)", n, [this](int i) {
      s_->profile.baud = v[static_cast<size_t>(i)];
      app_.remember_look(*s_);
      again();
    }, sel);
  }

  void find_speed() {
    app_.confirm("Find the speed?", "Zutty presses Enter at each common speed and looks for readable text. It takes about ten seconds.\n\nDon't do this while the device runs something that Enter could confirm.", [this] {
      if (auto* p = s_->serial()) p->find_speed(), probing_ = true;
    });
  }

  void lines() {
    auto* p = s_->serial();
    if (!p) return;
    static const std::vector<std::string> n = {"DTR on, RTS on", "DTR on, RTS off", "DTR off, RTS on", "DTR off, RTS off"};
    app_.pick("Control lines", n, [this](int i) {
      if (auto* l = s_->serial()) l->set_line(i < 2, i % 2 == 0);
    }, (p->dtr() ? 0 : 2) + (p->rts() ? 0 : 1));
  }

  void save_text() {
    app_.choose_volume("Where to?", [this](const Volume& v) {
      char stamp[48];
      const std::time_t t = std::time(nullptr);
      std::strftime(stamp, sizeof stamp, "text_%Y-%m-%d_%H%M%S.txt", std::localtime(&t));
      const auto& scr = s_->screen;
      const std::string e = write_file(v.dir() + "/" + stamp, scr.text(scr.oldest(), 0, scr.first_live() + scr.rows() - 1, 1 << 20) + "\n", true);
      if (e.empty()) app_.info("Saved to " + v.label + ": Zutty/" + stamp);
      else app_.error(e);
    });
  }

  void put_key() {
    const Profile& p = s_->profile;
    std::vector<std::string> a = {"ssh-copy-id", "-i", net::ssh_dir() + "/" + p.key + ".pub", "-p", std::to_string(p.port)};
    if (!p.jump.empty()) a.push_back("-o"), a.push_back("ProxyJump=" + p.jump);
    a.push_back((p.user.empty() ? "" : p.user + "@") + p.host);
    auto s = std::make_shared<net::Session>("Put " + p.key + " on " + p.host, a, s_->screen.cols(), s_->screen.rows());
    s->profile.font = p.font;
    s->profile.fixed_size = p.fixed_size;
    s->profile.scheme = p.scheme;
    app_.start(std::move(s));
  }

  std::shared_ptr<net::Session> s_;
  std::vector<uint16_t> pixels_;
  lv_obj_t *canvas_, *status_;
  int64_t top_ = 0, mark_id_ = 0, from_id_ = 0;
  int sub_ = 0;  // folded lines: the piece of the line top_ that is at the top
  int left_ = 0, mark_x_ = 0, from_x_ = 0;
  bool scrolled_ = false, copying_ = false, selecting_ = false, draw_ = true, probing_ = false;
  uint32_t drawn_ = 0, hide_at_ = 0, flash_ = 0;
  int last_state_ = -1;
};

}  // namespace

std::unique_ptr<Screen> make_terminal_screen(App& app, std::shared_ptr<net::Session> s) { return std::make_unique<TerminalScreen>(app, std::move(s)); }

}  // namespace zutty::ui
