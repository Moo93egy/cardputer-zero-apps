#include "ui/widgets.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <vector>

#include "core/arabic_keys.h"
#include "core/log.h"
#include "platform/platform.h"

namespace zeroshark::ui {
namespace {

std::string find_font(const char* file) {
  std::vector<std::string> roots;
  if (const char* e = std::getenv("ZEROSHARK_ASSETS"); e && *e) roots.emplace_back(e);
  roots.emplace_back(ZEROSHARK_ASSETS_SOURCE_DIR);
  roots.emplace_back("/usr/share/zeroshark");
  for (const auto& r : roots) {
    const std::string p = r + "/fonts/" + file;
    std::error_code ec;
    if (std::filesystem::exists(p, ec)) return p;
  }
  return {};
}

// Fonts with CJK, Arabic, Cyrillic and more, when the system has one. DejaVu covers Latin, Greek
// and Cyrillic; titles in other scripts fall through to these instead of showing boxes.
const char* const kSystemFallbacks[] = {
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
    "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
    "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
};

const lv_font_t* system_fallback(uint32_t size, const lv_font_t* last) {
  for (const char* p : kSystemFallbacks) {
    std::error_code ec;
    if (!std::filesystem::exists(p, ec)) continue;
    lv_font_t* f = lv_freetype_font_create(p, LV_FREETYPE_FONT_RENDER_MODE_BITMAP, size, LV_FREETYPE_FONT_STYLE_NORMAL);
    if (f) {
      f->fallback = last;
      return f;
    }
  }
  return last;
}

const lv_font_t* load(const char* file, uint32_t size, const lv_font_t* fallback) {
  const std::string path = find_font(file);
  if (path.empty()) {
    log::warn("font %s not found, using the built-in font", file);
    return fallback;
  }
  lv_font_t* f = lv_freetype_font_create(path.c_str(), LV_FREETYPE_FONT_RENDER_MODE_BITMAP, size,
                                         LV_FREETYPE_FONT_STYLE_NORMAL);
  if (!f) {
    log::warn("cannot load font %s, using the built-in font", path.c_str());
    return fallback;
  }
  f->fallback = system_fallback(size, fallback);  // missing glyphs: system font, then Montserrat
  return f;
}

}  // namespace

Fonts load_fonts() {
  Fonts f;
  // lv_init() already starts FreeType when it is enabled in lv_conf.h; a second init only warns.
  const bool ft = true;
  f.small = ft ? load("DejaVuSansCondensed.ttf", 12, &lv_font_montserrat_12) : &lv_font_montserrat_12;
  f.normal = ft ? load("DejaVuSansCondensed.ttf", 14, &lv_font_montserrat_14) : &lv_font_montserrat_14;
  f.bold = ft ? load("DejaVuSansCondensed-Bold.ttf", 14, &lv_font_montserrat_14) : &lv_font_montserrat_14;
  f.title = ft ? load("DejaVuSansCondensed-Bold.ttf", 18, &lv_font_montserrat_18) : &lv_font_montserrat_18;
  f.huge = ft ? load("DejaVuSansCondensed-Bold.ttf", 34, &lv_font_montserrat_32) : &lv_font_montserrat_32;
  f.mono = ft ? load("DejaVuSansMono.ttf", 11, &lv_font_montserrat_12) : &lv_font_montserrat_12;
  return f;
}

namespace {
Theme g_theme = Theme::Light;

struct Palette {
  uint32_t bg, panel, card, border, text, dim, accent, accent2, select, select_text, select_dim, good, good_text, warn,
      bad, info, stopped, col_head, filter_ok, start_row, tree_layer, track;
};

constexpr Palette kLight{0xFFFFFF, 0xECECEC, 0xF6F6F6, 0xC4C4C4, 0x12272E, 0x67737E, 0x1679A7, 0x0E5A82,
                         0x3875D7, 0xFFFFFF, 0xC9D7EE, 0x2DA44E, 0x1A7F37, 0xBF7A00, 0xCF222E, 0x1679A7,
                         0x8C959F, 0xF2F2F2, 0xAFFFAF, 0xE4FFC7, 0xF0F0F0, 0xDDE1E6};
constexpr Palette kDark{0x1B1D21, 0x2A2D32, 0x24272B, 0x3D4148, 0xE3E7EB, 0x9AA4AE, 0x3AA0D8, 0x1679A7,
                        0x3875D7, 0xFFFFFF, 0x2D3F5E, 0x3FB950, 0x56D364, 0xD29922, 0xF85149, 0x3AA0D8,
                        0x6E7681, 0x23262A, 0x1F4D2B, 0x203A1E, 0x2A2D32, 0x353940};

// Light rule background -> dark tint. Text on the tints is the dark theme's text colour.
struct RuleTint {
  uint32_t light, dark;
};
constexpr RuleTint kRuleTints[] = {
    {0xE7E6FF, 0x2B2A4C},  // TCP
    {0xDAEEFF, 0x1C3449},  // UDP
    {0xE4FFC7, 0x29401F},  // HTTP
    {0xFAF0D7, 0x443920},  // ARP
    {0xFCE0FF, 0x46284D},  // ICMP
    {0xA0A0A0, 0x44474D},  // TCP SYN/FIN
    {0xFFF3D6, 0x463B23},  // Routing, Spanning Tree
    {0xFFFFFF, 0x1B1D21},  // Broadcast, other
};
}  // namespace

void apply_theme(Theme t) {
  g_theme = t;
  const Palette& p = t == Theme::Dark ? kDark : kLight;
  using namespace color;
  kBg = p.bg; kPanel = p.panel; kCard = p.card; kBorder = p.border; kText = p.text; kDim = p.dim;
  kAccent = p.accent; kAccent2 = p.accent2; kSelect = p.select; kSelectText = p.select_text;
  kSelectDim = p.select_dim; kGood = p.good; kGoodText = p.good_text; kWarn = p.warn; kBad = p.bad;
  kInfo = p.info; kStopped = p.stopped; kColHead = p.col_head; kFilterOk = p.filter_ok;
  kStartRow = p.start_row; kTreeLayer = p.tree_layer; kTrack = p.track;
}

Theme current_theme() { return g_theme; }

void themed_rule_colors(uint32_t bg, uint32_t fg, uint32_t* out_bg, uint32_t* out_fg) {
  *out_bg = bg;
  *out_fg = fg;
  if (g_theme == Theme::Light) return;
  for (const RuleTint& r : kRuleTints) {
    if (r.light != bg) continue;
    *out_bg = r.dark;
    // Broadcast keeps its grey text, a bit darker so it stays faint on the dark row.
    *out_fg = fg == 0xBABDB6 ? 0x7D838A : kDark.text;
    return;
  }
  // Rules that already use a dark background (Bad TCP, ICMP errors, TCP RST) stay as they are.
}

lv_obj_t* make_screen_root(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, platform::kScreenW, platform::kScreenH);
  lv_obj_set_pos(o, 0, 0);
  lv_obj_set_style_bg_color(o, lv_color_hex(color::kBg), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, uint32_t c, const std::string& text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
  lv_label_set_text(l, text.c_str());
  return l;
}

void style_gradient(lv_obj_t* o, bool horizontal) {
  lv_obj_set_style_bg_color(o, lv_color_hex(color::kAccent2), 0);
  lv_obj_set_style_bg_grad_color(o, lv_color_hex(color::kAccent), 0);
  lv_obj_set_style_bg_grad_dir(o, horizontal ? LV_GRAD_DIR_HOR : LV_GRAD_DIR_VER, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
}

lv_obj_t* make_badge(lv_obj_t* parent, const Fonts& f, int size) {
  lv_obj_t* b = lv_obj_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_set_size(b, size, size);
  lv_obj_set_style_radius(b, size / 4, 0);
  style_gradient(b);
  lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t* l = make_label(b, size >= 20 ? f.title : f.bold, 0xFFFFFF, "Z");
  lv_obj_center(l);
  return b;
}

// ---------- Header ----------

Header::Header(lv_obj_t* parent, const Fonts& f, const std::string& title) {
  lv_obj_t* bar = lv_obj_create(parent);
  lv_obj_remove_style_all(bar);
  lv_obj_set_size(bar, platform::kScreenW, 18);
  lv_obj_set_pos(bar, 0, 0);
  lv_obj_set_style_bg_color(bar, lv_color_hex(color::kPanel), 0);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
  // A thin rule under the bar, as under Wireshark's toolbars.
  lv_obj_t* line = lv_obj_create(bar);
  lv_obj_remove_style_all(line);
  lv_obj_set_size(line, platform::kScreenW, 1);
  lv_obj_align(line, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  lv_obj_set_style_bg_color(line, lv_color_hex(color::kBorder), 0);
  lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);

  title_ = make_label(bar, f.bold, color::kText, title);
  lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_height(title_, lv_font_get_line_height(lv_obj_get_style_text_font(title_, LV_PART_MAIN)));
  lv_obj_set_width(title_, platform::kScreenW - 12);
  lv_obj_align(title_, LV_ALIGN_LEFT_MID, 6, 0);

  hint_ = make_label(bar, f.small, color::kDim, "");
  lv_obj_align(hint_, LV_ALIGN_RIGHT_MID, -5, 0);
}

void Header::set_title(const std::string& t) { lv_label_set_text(title_, t.c_str()); }
void Header::set_hint(const std::string& h) {
  lv_label_set_text(hint_, h.c_str());
  // The title gives way to the hint (it ends with "..." when both do not fit).
  lv_obj_update_layout(hint_);
  const int hint_w = h.empty() ? 0 : static_cast<int>(lv_obj_get_width(hint_)) + 10;
  lv_obj_set_width(title_, std::max(90, platform::kScreenW - 11 - hint_w));
}

// ---------- ListView ----------

constexpr int kShareW = 40;  // ListView share bars

ListView::ListView(lv_obj_t* parent, const Fonts& f, int x, int y, int w, int h, int row_h, bool mono)
    : row_h_(row_h), h_(h) {
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_set_pos(root_, x, y);
  lv_obj_set_size(root_, w, h);
  lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

  const int count = std::max(1, h / row_h_);
  for (int i = 0; i < count; ++i) {
    Slot s{};
    s.box = lv_obj_create(root_);
    lv_obj_remove_style_all(s.box);
    lv_obj_set_pos(s.box, 0, i * row_h_);
    lv_obj_set_size(s.box, w - 3, row_h_);
    lv_obj_set_style_radius(s.box, 0, 0);
    lv_obj_set_style_bg_color(s.box, lv_color_hex(color::kSelect), 0);
    lv_obj_set_style_bg_opa(s.box, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(s.box, LV_OBJ_FLAG_SCROLLABLE);

    s.share = lv_obj_create(s.box);
    lv_obj_remove_style_all(s.share);
    lv_obj_set_style_bg_opa(s.share, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s.share, 2, 0);
    lv_obj_set_size(s.share, kShareW, 6);
    lv_obj_remove_flag(s.share, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s.share, LV_OBJ_FLAG_HIDDEN);
    s.share_fill = lv_obj_create(s.share);
    lv_obj_remove_style_all(s.share_fill);
    lv_obj_set_style_bg_opa(s.share_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s.share_fill, 2, 0);
    lv_obj_set_height(s.share_fill, 6);

    s.right = make_label(s.box, f.small, color::kDim, "");
    lv_obj_align(s.right, LV_ALIGN_RIGHT_MID, -4, 0);

    s.dot = lv_obj_create(s.box);
    lv_obj_remove_style_all(s.dot);
    lv_obj_set_size(s.dot, 7, 7);
    lv_obj_set_style_radius(s.dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s.dot, LV_OPA_COVER, 0);
    lv_obj_align(s.dot, LV_ALIGN_LEFT_MID, 5, 0);
    lv_obj_add_flag(s.dot, LV_OBJ_FLAG_HIDDEN);

    const lv_font_t* font = mono ? f.mono : f.normal;
    s.left = make_label(s.box, font, color::kText, "");
    lv_label_set_long_mode(s.left, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(s.left, w - 12);
    lv_obj_set_height(s.left, lv_font_get_line_height(font));  // one line: long names end in "..."
    lv_obj_align(s.left, LV_ALIGN_LEFT_MID, 5, 0);
    slots_.push_back(s);
  }

  bar_ = lv_obj_create(root_);
  lv_obj_remove_style_all(bar_);
  lv_obj_set_style_bg_color(bar_, lv_color_hex(color::kDim), 0);
  lv_obj_set_style_bg_opa(bar_, LV_OPA_60, 0);
  lv_obj_set_style_radius(bar_, 1, 0);
  lv_obj_set_width(bar_, 2);
  lv_obj_add_flag(bar_, LV_OBJ_FLAG_HIDDEN);

  empty_ = make_label(root_, f.normal, color::kDim, "");
  lv_obj_set_width(empty_, w - 20);
  lv_label_set_long_mode(empty_, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_align(empty_, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(empty_, LV_ALIGN_CENTER, 0, 0);
  redraw();
}

void ListView::set_rows(std::vector<Row> rows, bool keep_selection) {
  rows_ = std::move(rows);
  if (!keep_selection) {
    sel_ = 0;
    top_ = 0;
  }
  sel_ = std::clamp(sel_, 0, std::max(0, size() - 1));
  redraw();
}

void ListView::append(std::vector<Row> rows) {
  for (auto& r : rows) rows_.push_back(std::move(r));
  redraw();
}

void ListView::select(int index) {
  if (rows_.empty()) return;
  const int old = sel_;
  sel_ = std::clamp(index, 0, size() - 1);
  redraw();
  if (sel_ != old && on_change) on_change(sel_);
  const int page = static_cast<int>(slots_.size());
  if (on_near_end && sel_ >= size() - page) on_near_end();
}

void ListView::set_empty_text(const std::string& t) {
  lv_label_set_text(empty_, t.c_str());
  redraw();
}

void ListView::set_visible(bool v) {
  if (v) lv_obj_remove_flag(root_, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);
}

void ListView::set_focused(bool f) {
  focused_ = f;
  redraw();
}

bool ListView::handle_key(const KeyEvent& k) {
  if (rows_.empty()) return false;
  const int page = static_cast<int>(slots_.size());
  switch (k.key) {
    case Key::Up:
      if (sel_ == 0 && !k.repeat) select(size() - 1);  // wrap around, but not while a key is held
      else select(sel_ - 1);
      return true;
    case Key::Down:
      if (sel_ == size() - 1 && !k.repeat) select(0);
      else select(sel_ + 1);
      return true;
    case Key::Left:
    case Key::PageUp: select(sel_ - page); return true;
    case Key::Right:
    case Key::PageDown: select(sel_ + page); return true;
    case Key::Home: select(0); return true;
    case Key::End: select(size() - 1); return true;
    default: return false;
  }
}

bool ListView::jump_to_letter(char c) {
  const char want = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  const int n = size();
  for (int step = 1; step <= n; ++step) {
    const int i = (sel_ + step) % n;
    std::string t = rows_[static_cast<size_t>(i)].text;
    // Skip "12. " track/episode numbers and leading articles' punctuation.
    size_t p = 0;
    while (p < t.size() && !std::isalnum(static_cast<unsigned char>(t[p]))) ++p;
    if (p < t.size() && std::tolower(static_cast<unsigned char>(t[p])) == want) {
      select(i);
      return true;
    }
  }
  return false;
}

void ListView::redraw() {
  const int page = static_cast<int>(slots_.size());
  if (sel_ < top_) top_ = sel_;
  if (sel_ >= top_ + page) top_ = sel_ - page + 1;
  top_ = std::clamp(top_, 0, std::max(0, size() - page));

  for (int i = 0; i < page; ++i) {
    const int idx = top_ + i;
    Slot& s = slots_[static_cast<size_t>(i)];
    if (idx >= size()) {
      lv_obj_add_flag(s.box, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_remove_flag(s.box, LV_OBJ_FLAG_HIDDEN);
    const Row& r = rows_[static_cast<size_t>(idx)];
    lv_label_set_text(s.left, r.text.c_str());
    lv_label_set_text(s.right, r.right.c_str());
    const bool selected = idx == sel_;
    const bool hl = selected && focused_;
    lv_obj_set_style_text_color(s.right, lv_color_hex(hl ? color::kSelectText : r.right_color ? r.right_color : color::kDim), 0);
    const int indent = (r.dot ? 11 : 0) + r.indent;
    if (r.dot) {
      lv_obj_set_style_bg_color(s.dot, lv_color_hex(r.dot), 0);
      lv_obj_align(s.dot, LV_ALIGN_LEFT_MID, 5 + r.indent, 0);
      lv_obj_remove_flag(s.dot, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s.dot, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_align(s.left, LV_ALIGN_LEFT_MID, 5 + indent, 0);
    // Leave room for the right-hand text.
    lv_obj_update_layout(s.right);
    int right_w = r.right.empty() ? 0 : lv_obj_get_width(s.right) + 8;
    if (r.share >= 0) {
      const int box_w = static_cast<int>(lv_obj_get_width(s.box));
      lv_obj_set_pos(s.share, box_w - 4 - right_w - kShareW, (row_h_ - 6) / 2);
      lv_obj_set_style_bg_color(s.share, lv_color_hex(hl ? color::kAccent2 : color::kTrack), 0);
      lv_obj_set_width(s.share_fill, std::max(1, static_cast<int>(kShareW * std::clamp(r.share, 0.0f, 1.0f))));
      lv_obj_set_style_bg_color(s.share_fill, lv_color_hex(hl ? color::kSelectText : color::kAccent), 0);
      lv_obj_remove_flag(s.share, LV_OBJ_FLAG_HIDDEN);
      right_w += kShareW + 6;
    } else {
      lv_obj_add_flag(s.share, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_width(s.left, std::max(10, static_cast<int>(lv_obj_get_width(s.box)) - 10 - right_w - indent));
    if (selected) {
      lv_obj_set_style_bg_color(s.box, lv_color_hex(focused_ ? color::kSelect : color::kSelectDim), 0);
      lv_obj_set_style_bg_opa(s.box, LV_OPA_COVER, 0);
    } else if (r.bg) {
      lv_obj_set_style_bg_color(s.box, lv_color_hex(r.bg), 0);
      lv_obj_set_style_bg_opa(s.box, LV_OPA_COVER, 0);
    } else {
      lv_obj_set_style_bg_opa(s.box, LV_OPA_TRANSP, 0);
    }
    const uint32_t fg = hl ? color::kSelectText : r.fg ? r.fg : (r.dim ? color::kDim : color::kText);
    lv_obj_set_style_text_color(s.left, lv_color_hex(fg), 0);
  }

  if (size() > page) {
    const int track = h_;
    const int bar_h = std::max(8, track * page / size());
    const int y = (track - bar_h) * top_ / std::max(1, size() - page);
    lv_obj_set_height(bar_, bar_h);
    lv_obj_set_pos(bar_, lv_obj_get_width(root_) - 2, y);
    lv_obj_remove_flag(bar_, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(bar_, LV_OBJ_FLAG_HIDDEN);
  }

  if (rows_.empty()) lv_obj_remove_flag(empty_, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(empty_, LV_OBJ_FLAG_HIDDEN);
}

// ---------- TextField ----------

namespace {
std::vector<TextField*>& live_fields() {
  static std::vector<TextField*> v;
  return v;
}
}  // namespace

TextField::TextField(lv_obj_t* parent, const Fonts& f, int x, int y, int w, const std::string& label, bool password)
    : password_(password) {
  label_ = make_label(parent, f.small, color::kDim, label);
  lv_obj_set_pos(label_, x, y);

  box_ = lv_obj_create(parent);
  lv_obj_remove_style_all(box_);
  lv_obj_set_pos(box_, x, y + 15);
  lv_obj_set_size(box_, w, 22);
  lv_obj_set_style_radius(box_, 3, 0);
  lv_obj_set_style_bg_color(box_, lv_color_hex(color::kBg), 0);
  lv_obj_set_style_bg_opa(box_, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(box_, 1, 0);
  lv_obj_set_style_border_color(box_, lv_color_hex(color::kDim), 0);
  lv_obj_remove_flag(box_, LV_OBJ_FLAG_SCROLLABLE);

  value_ = make_label(box_, f.normal, color::kText, "");
  lv_label_set_long_mode(value_, LV_LABEL_LONG_MODE_CLIP);
  lv_obj_set_width(value_, w - 26);
  lv_obj_align(value_, LV_ALIGN_LEFT_MID, 5, 0);
  lang_ = make_label(box_, f.bold, color::kAccent, "\xD8\xB9");  // ع
  lv_obj_align(lang_, LV_ALIGN_RIGHT_MID, -5, 0);
  live_fields().push_back(this);
  redraw();
}

TextField::~TextField() {
  auto& v = live_fields();
  v.erase(std::remove(v.begin(), v.end(), this), v.end());
}

void TextField::redraw_all() {
  for (TextField* f : live_fields()) f->redraw();
}

void TextField::set_text(const std::string& t) {
  text_ = cz::arabic::head_bytes(t, 1024);
  redraw();
}

void TextField::set_label(const std::string& l) { lv_label_set_text(label_, l.c_str()); }

void TextField::set_password(bool p) {
  password_ = p;
  redraw();
}

void TextField::set_focused(bool f) {
  focused_ = f;
  redraw();
}

bool TextField::handle_key(const KeyEvent& k) {
  if (k.key == Key::Char && k.ch >= 32 && k.ch <= 126) {
    if (text_.size() >= 1024) return false;
    text_ += password_ ? std::string(1, k.ch) : cz::arabic::typed(k.ch);  // passwords stay Latin
    redraw();
    return true;
  }
  if (k.key == Key::SwitchLanguage) {
    redraw();
    return false;
  }
  if ((k.key == Key::Backspace || k.key == Key::Delete) && !text_.empty()) {
    cz::arabic::pop_back_char(text_);
    redraw();
    return true;
  }
  return false;
}

void TextField::redraw() {
  std::string shown = password_ ? std::string(cz::arabic::char_count(text_), '*') : text_;
  // Show the end of a long value (the part being typed), never half a character.
  constexpr size_t kVisible = 36;
  shown = cz::arabic::tail_chars(shown, kVisible);
  if (focused_) shown += "_";
  lv_label_set_text(value_, shown.c_str());
  const bool arabic = cz::arabic::active() && !password_;
  if (arabic) lv_obj_remove_flag(lang_, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(lang_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_border_color(box_, lv_color_hex(focused_ ? color::kAccent : color::kBorder), 0);
}

// ---------- Meter ----------

Meter::Meter(lv_obj_t* parent, const Fonts& f, int x, int y, int w, const std::string& label) {
  label_ = make_label(parent, f.small, color::kDim, label);
  lv_obj_set_pos(label_, x, y);
  // The value takes what the label leaves (labels are short: "CPU", "Memory").
  lv_obj_update_layout(label_);
  const int label_w = static_cast<int>(lv_obj_get_width(label_)) + 6;
  value_ = make_label(parent, f.small, color::kText, "");
  lv_obj_set_width(value_, std::max(40, w - label_w));
  lv_obj_set_style_text_align(value_, LV_TEXT_ALIGN_RIGHT, 0);
  lv_label_set_long_mode(value_, LV_LABEL_LONG_MODE_CLIP);
  lv_obj_set_pos(value_, x + w - std::max(40, w - label_w), y);
  bar_ = lv_bar_create(parent);
  lv_obj_remove_style_all(bar_);
  lv_obj_set_pos(bar_, x, y + 15);
  lv_obj_set_size(bar_, w, 4);
  lv_obj_set_style_radius(bar_, 2, LV_PART_MAIN);
  lv_obj_set_style_radius(bar_, 2, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(bar_, lv_color_hex(color::kTrack), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_bar_set_range(bar_, 0, 1000);
}

void Meter::set(double ratio, const std::string& text) {
  lv_label_set_text(value_, text.c_str());
  if (!(ratio >= 0)) {
    lv_bar_set_value(bar_, 0, LV_ANIM_OFF);
    return;
  }
  const double r = std::min(1.0, ratio);
  const uint32_t c = r > 0.9 ? color::kBad : r > 0.8 ? color::kWarn : color::kAccent;
  lv_obj_set_style_bg_color(bar_, lv_color_hex(c), LV_PART_INDICATOR);
  lv_bar_set_value(bar_, static_cast<int32_t>(r * 1000), LV_ANIM_OFF);
}

void Meter::set_visible(bool v) {
  for (lv_obj_t* o : {label_, bar_, value_}) {
    if (v) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  }
}

// ---------- Toast ----------

Toast::Toast(lv_obj_t* layer, const Fonts& f) {
  box_ = lv_obj_create(layer);
  lv_obj_remove_style_all(box_);
  lv_obj_set_style_bg_opa(box_, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(box_, 4, 0);
  lv_obj_set_style_pad_hor(box_, 8, 0);
  lv_obj_set_style_pad_ver(box_, 4, 0);
  lv_obj_set_size(box_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_max_width(box_, 300, 0);
  lv_obj_remove_flag(box_, LV_OBJ_FLAG_SCROLLABLE);
  label_ = make_label(box_, f.small, 0xFFFFFF, "");
  lv_label_set_long_mode(label_, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_max_width(label_, 284, 0);
  lv_obj_set_width(label_, LV_SIZE_CONTENT);
  lv_obj_align(box_, LV_ALIGN_BOTTOM_MID, 0, -6);
  lv_obj_add_flag(box_, LV_OBJ_FLAG_HIDDEN);
}

void Toast::show(const std::string& text, Kind kind, uint32_t ms) {
  const uint32_t c = kind == Kind::Error ? 0x8B2B2B : kind == Kind::Warning ? 0x7A5512 : 0x2A3340;
  lv_obj_set_style_bg_color(box_, lv_color_hex(c), 0);
  lv_label_set_text(label_, text.c_str());
  lv_obj_remove_flag(box_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_align(box_, LV_ALIGN_BOTTOM_MID, 0, -6);
  pending_start_ = true;
  duration_ = ms;
}

void Toast::tick(uint32_t now) {
  if (pending_start_) {
    hide_at_ = now + duration_;
    pending_start_ = false;
  }
  if (hide_at_ != 0 && static_cast<int32_t>(now - hide_at_) >= 0) {
    lv_obj_add_flag(box_, LV_OBJ_FLAG_HIDDEN);
    hide_at_ = 0;
  }
}

}  // namespace zeroshark::ui
