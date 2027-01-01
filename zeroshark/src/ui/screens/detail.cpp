// Packet details (Wireshark's middle pane, a foldable tree of protocol layers) and packet bytes
// (its bottom pane, hex + ASCII, with the selected field's bytes highlighted).
#include <algorithm>
#include <cctype>
#include <cstdio>

#include "platform/platform.h"
#include "ui/app.h"

namespace zeroshark::ui {

namespace {

constexpr int kHeadH = 18;
constexpr int kTreeRowH = 13;
constexpr int kHexLineH = 13;
constexpr int kBytesPerLine = 8;

class DetailScreen : public Screen {
 public:
  DetailScreen(App& app, uint64_t number)
      : Screen(app), number_(number), header_(root_, app.fonts, "") {
    tree_ = std::make_unique<ListView>(root_, app.fonts, 0, kHeadH, 320, 10, kTreeRowH, true);
    // Hex pane: a divider, then one label per line over highlight boxes.
    hex_area_ = lv_obj_create(root_);
    lv_obj_remove_style_all(hex_area_);
    lv_obj_set_style_bg_color(hex_area_, lv_color_hex(color::kBg), 0);
    lv_obj_set_style_bg_opa(hex_area_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(hex_area_, lv_color_hex(color::kBorder), 0);
    lv_obj_set_style_border_width(hex_area_, 1, 0);
    lv_obj_set_style_border_side(hex_area_, LV_BORDER_SIDE_TOP, 0);
    lv_obj_remove_flag(hex_area_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_width(hex_area_, platform::kScreenW);
    const lv_font_t* mono = app.fonts.mono;
    char_w_ = std::max<int>(5, lv_font_get_glyph_width(mono, '0', '0'));
    const int lines = (platform::kScreenH - kHeadH) / kHexLineH;
    for (int i = 0; i < lines; ++i) {
      Line l{};
      for (auto*& h : l.hl) {
        h = lv_obj_create(hex_area_);
        lv_obj_remove_style_all(h);
        lv_obj_set_style_bg_color(h, lv_color_hex(color::kSelect), 0);
        lv_obj_set_style_bg_opa(h, LV_OPA_COVER, 0);
        lv_obj_set_height(h, kHexLineH);
        lv_obj_add_flag(h, LV_OBJ_FLAG_HIDDEN);
      }
      l.text = make_label(hex_area_, mono, color::kText, "");
      lv_obj_set_pos(l.text, 4, 2 + i * kHexLineH);
      // The highlighted bytes get their own white text on top.
      for (auto*& t : l.hl_text) {
        t = make_label(hex_area_, mono, color::kSelectText, "");
        lv_obj_add_flag(t, LV_OBJ_FLAG_HIDDEN);
      }
      lines_.push_back(l);
    }
    tree_->on_change = [this](int) { show_bytes(); };
    load();
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Tab) {
      mode_ = (mode_ + 1) % 3;
      layout();
      return true;
    }
    if (k.key == Key::Enter) {
      toggle();
      return true;
    }
    if (k.key == Key::Char) {
      const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch)));
      if (c == 'n' || c == '.') return step(1), true;
      if (c == 'p' || c == ',') return step(-1), true;
      if (c == ' ') return toggle(), true;
      if (c == 'e') return expand_all(true), true;
      if (c == 'v') {
        if (const cap::Packet* p = app_.packet(number_)) follow_packet(app_, *p);
        return true;
      }
      if (c == 'w') return expand_all(false), true;
    }
    if (mode_ == 2) {
      // Bytes only: Up/Down scroll the bytes.
      if (k.key == Key::Up) return scroll(-1), true;
      if (k.key == Key::Down) return scroll(1), true;
      if (k.key == Key::Left || k.key == Key::PageUp) return scroll(-hex_lines()), true;
      if (k.key == Key::Right || k.key == Key::PageDown) return scroll(hex_lines()), true;
      return false;
    }
    return tree_->handle_key(k);
  }

 private:
  struct Line {
    lv_obj_t* text;
    lv_obj_t* hl[2];       // behind the hex digits, behind the ASCII
    lv_obj_t* hl_text[2];
  };

  void load() {
    p_ = app_.packet(number_);
    if (!p_) {
      header_.set_title("Packet " + std::to_string(number_) + " (no longer in memory)");
      fields_.clear();
      rows_.clear();
      refresh_tree();
      layout();
      return;
    }
    cap::Dissection d = cap::dissect(p_->data.data(), p_->data.size(), p_->len, app_.capture.linktype(), true);
    fields_ = std::move(d.fields);
    // Frame is folded by default (as in Wireshark, the protocols are what people look at), the
    // others are open.
    open_.assign(fields_.size(), true);
    for (size_t i = 0; i < fields_.size(); ++i)
      if (fields_[i].depth == 0 && i == 0) open_[i] = false;
    header_.set_title("No. " + std::to_string(number_) + "  " + cap::proto_name(p_->top) + "  " + std::to_string(p_->len) + " B");
    refresh_tree();
    // Start on the top protocol's layer.
    int pick = 0;
    for (size_t r = 0; r < rows_.size(); ++r)
      if (fields_[static_cast<size_t>(rows_[r])].depth == 0) pick = static_cast<int>(r);
    tree_->select(pick);
    layout();
  }

  void refresh_tree() {
    rows_.clear();
    std::vector<ListView::Row> list;
    bool skip = false;
    for (size_t i = 0; i < fields_.size(); ++i) {
      const auto& f = fields_[i];
      if (f.depth == 0) skip = !open_[i];
      else if (skip) continue;
      ListView::Row r;
      if (f.depth == 0) r.text = std::string(open_[i] ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ") + f.text;
      else r.text = f.text;
      r.indent = f.depth == 0 ? 0 : 6 + 8 * (f.depth - 1);
      if (f.depth == 0) r.bg = color::kTreeLayer;
      else r.dim = f.text.size() > 1 && f.text[0] == '[';
      rows_.push_back(static_cast<int>(i));
      list.push_back(std::move(r));
    }
    tree_->set_rows(std::move(list), true);
  }

  void toggle() {
    if (rows_.empty()) return;
    const int fi = rows_[static_cast<size_t>(tree_->selected())];
    // A field folds its layer.
    int layer = fi;
    while (layer > 0 && fields_[static_cast<size_t>(layer)].depth != 0) --layer;
    open_[static_cast<size_t>(layer)] = !open_[static_cast<size_t>(layer)];
    refresh_tree();
    for (size_t r = 0; r < rows_.size(); ++r)
      if (rows_[r] == layer) tree_->select(static_cast<int>(r));
    show_bytes();
  }

  void expand_all(bool open) {
    for (size_t i = 0; i < fields_.size(); ++i)
      if (fields_[i].depth == 0) open_[i] = open;
    refresh_tree();
    show_bytes();
  }

  void step(int dir) {
    auto& shown = app_.shown;
    auto it = std::lower_bound(shown.begin(), shown.end(), number_);
    if (dir > 0) {
      if (it != shown.end() && *it == number_) ++it;
      if (it == shown.end()) return app_.info("Last packet");
    } else {
      if (it == shown.begin()) return app_.info("First packet");
      --it;
    }
    number_ = *it;
    load();
  }

  int hex_lines() const {
    const int h = mode_ == 2 ? platform::kScreenH - kHeadH : hex_h();
    return std::max(1, (h - 2) / kHexLineH);
  }
  int hex_h() const { return 5 * kHexLineH + 3; }

  void layout() {
    // 0: tree + bytes, 1: tree only, 2: bytes only.
    const int body = platform::kScreenH - kHeadH;
    if (mode_ == 2) {
      tree_->set_visible(false);
      lv_obj_remove_flag(hex_area_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_pos(hex_area_, 0, kHeadH);
      lv_obj_set_height(hex_area_, body);
    } else if (mode_ == 1) {
      tree_->set_visible(true);
      lv_obj_add_flag(hex_area_, LV_OBJ_FLAG_HIDDEN);
    } else {
      tree_->set_visible(true);
      lv_obj_remove_flag(hex_area_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_pos(hex_area_, 0, platform::kScreenH - hex_h());
      lv_obj_set_height(hex_area_, hex_h());
    }
    resize_tree(mode_ == 1 ? body : body - hex_h());
    header_.set_hint(mode_ == 0 ? "Enter fold  Tab view  N/P packet" : mode_ == 1 ? "Tab: bytes only" : "Tab: tree + bytes");
    show_bytes();
  }

  void resize_tree(int h) {
    // ListView has a fixed row count, so rebuild it at the new height.
    if (h == tree_h_) return;
    tree_h_ = h;
    const int sel = tree_->selected();
    lv_obj_delete(tree_->obj());
    tree_ = std::make_unique<ListView>(root_, app_.fonts, 0, kHeadH, 320, h, kTreeRowH, true);
    tree_->on_change = [this](int) { show_bytes(); };
    lv_obj_move_foreground(hex_area_);
    refresh_tree();
    tree_->select(sel);
  }

  void scroll(int by) {
    if (!p_) return;
    const int total = static_cast<int>((p_->data.size() + kBytesPerLine - 1) / kBytesPerLine);
    hex_top_ = std::clamp(hex_top_ + by, 0, std::max(0, total - hex_lines()));
    draw_hex();
  }

  void show_bytes() {
    sel_off_ = sel_len_ = 0;
    if (p_ && !rows_.empty()) {
      const auto& f = fields_[static_cast<size_t>(rows_[static_cast<size_t>(tree_->selected())])];
      sel_off_ = f.off;
      sel_len_ = f.len;
      // Bring the start of the field into view.
      const int line = static_cast<int>(f.off / kBytesPerLine);
      const int vis = hex_lines();
      if (line < hex_top_ || line >= hex_top_ + vis) hex_top_ = std::max(0, line - 1);
    }
    draw_hex();
  }

  void draw_hex() {
    const int vis = hex_lines();
    const size_t n = p_ ? p_->data.size() : 0;
    for (int i = 0; i < static_cast<int>(lines_.size()); ++i) {
      Line& l = lines_[static_cast<size_t>(i)];
      const size_t start = static_cast<size_t>(hex_top_ + i) * kBytesPerLine;
      for (auto* h : l.hl) lv_obj_add_flag(h, LV_OBJ_FLAG_HIDDEN);
      for (auto* t : l.hl_text) lv_obj_add_flag(t, LV_OBJ_FLAG_HIDDEN);
      if (i >= vis || start >= n) {
        lv_obj_add_flag(l.text, LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      lv_obj_remove_flag(l.text, LV_OBJ_FLAG_HIDDEN);
      const size_t end = std::min(n, start + kBytesPerLine);
      // "0008  45 00 00 3c 1c 46 40 00  E..<.F@."
      char buf[64];
      int o = snprintf(buf, sizeof buf, "%04zx  ", start);
      for (size_t b = start; b < start + kBytesPerLine; ++b)
        o += b < end ? snprintf(buf + o, sizeof buf - o, "%02x ", p_->data[b]) : snprintf(buf + o, sizeof buf - o, "   ");
      buf[o++] = ' ';
      for (size_t b = start; b < end; ++b) {
        const uint8_t c = p_->data[b];
        buf[o++] = (c >= 32 && c < 127) ? static_cast<char>(c) : '.';
      }
      buf[o] = 0;
      lv_label_set_text(l.text, buf);
      const int y = 2 + i * kHexLineH;
      // Highlight the selected field's bytes on this line.
      const size_t hs = std::max<size_t>(start, sel_off_), he = std::min<size_t>(end, sel_off_ + sel_len_);
      if (sel_len_ == 0 || hs >= he) continue;
      const int hex_x = 4 + (6 + static_cast<int>(hs - start) * 3) * char_w_;
      const int hex_w = (static_cast<int>(he - hs) * 3 - 1) * char_w_;
      const int asc_x = 4 + (6 + kBytesPerLine * 3 + 1 + static_cast<int>(hs - start)) * char_w_;
      const int asc_w = static_cast<int>(he - hs) * char_w_;
      std::string hex_txt, asc_txt;
      for (size_t b = hs; b < he; ++b) {
        char h[4];
        snprintf(h, sizeof h, b + 1 < he ? "%02x " : "%02x", p_->data[b]);
        hex_txt += h;
        const uint8_t c = p_->data[b];
        asc_txt += (c >= 32 && c < 127) ? static_cast<char>(c) : '.';
      }
      const int xs[2] = {hex_x, asc_x}, ws[2] = {hex_w, asc_w};
      const std::string* ts[2] = {&hex_txt, &asc_txt};
      for (int k = 0; k < 2; ++k) {
        lv_obj_set_pos(l.hl[k], xs[k] - 1, y - 1);
        lv_obj_set_width(l.hl[k], ws[k] + 2);
        lv_obj_remove_flag(l.hl[k], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(l.hl_text[k], ts[k]->c_str());
        lv_obj_set_pos(l.hl_text[k], xs[k], y);
        lv_obj_remove_flag(l.hl_text[k], LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(l.hl_text[k]);
      }
    }
  }

  uint64_t number_;
  const cap::Packet* p_ = nullptr;
  Header header_;
  std::unique_ptr<ListView> tree_;
  lv_obj_t* hex_area_;
  std::vector<Line> lines_;
  std::vector<cap::Field> fields_;
  std::vector<bool> open_;
  std::vector<int> rows_;  // tree row -> index in fields_
  int mode_ = 0;
  int tree_h_ = -1;
  int hex_top_ = 0;
  int char_w_ = 7;
  size_t sel_off_ = 0, sel_len_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_detail_screen(App& app, uint64_t number) { return std::make_unique<DetailScreen>(app, number); }

}  // namespace zeroshark::ui
