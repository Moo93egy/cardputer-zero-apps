#include "ui/widgets.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <vector>

#include "core/arabic_keys.h"
#include "core/log.h"
#include "platform/platform.h"

namespace zlc::ui {

std::string assets_dir() {
  static const std::string dir = [] {
    std::vector<std::string> roots;
    if (const char* e = std::getenv("ZLC_ASSETS"); e && *e) roots.emplace_back(e);
    roots.emplace_back(ZLC_ASSETS_SOURCE_DIR);
    roots.emplace_back("/usr/share/zlc");
    for (const auto& r : roots) {
      std::error_code ec;
      if (std::filesystem::exists(r + "/fonts", ec)) return r;
    }
    return roots.back();
  }();
  return dir;
}

namespace {

std::string find_font(const char* file) {
  const std::string p = assets_dir() + "/fonts/" + file;
  std::error_code ec;
  return std::filesystem::exists(p, ec) ? p : std::string();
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
  f.icons = &lv_font_montserrat_12;
  f.big_icons = &lv_font_montserrat_32;
  return f;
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

void show(lv_obj_t* o, bool visible) {
  if (visible) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t* make_line(lv_obj_t* parent, const lv_font_t* font, uint32_t c, int x, int y, int w) {
  lv_obj_t* l = make_label(parent, font, c, "");
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(l, x, y);
  lv_obj_set_size(l, w, lv_font_get_line_height(font));
  return l;
}

lv_obj_t* make_bar(lv_obj_t* parent, int x, int y, int w, int h) {
  lv_obj_t* b = lv_bar_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_size(b, w, h);
  for (const auto part : {LV_PART_MAIN, LV_PART_INDICATOR}) {
    lv_obj_set_style_bg_color(b, lv_color_hex(part == LV_PART_MAIN ? 0x4A5058 : color::kAccent), part);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, part);
    lv_obj_set_style_radius(b, h / 2, part);
  }
  lv_bar_set_range(b, 0, 1000);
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
  // A thin accent gradient under the bar.
  lv_obj_t* line = lv_obj_create(bar);
  lv_obj_remove_style_all(line);
  lv_obj_set_size(line, platform::kScreenW, 1);
  lv_obj_align(line, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  style_gradient(line, true);

  title_ = make_label(bar, f.bold, color::kText, title);
  lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_height(title_, lv_font_get_line_height(lv_obj_get_style_text_font(title_, LV_PART_MAIN)));
  lv_obj_set_width(title_, 200);
  lv_obj_align(title_, LV_ALIGN_LEFT_MID, 6, 0);

  hint_ = make_label(bar, f.small, color::kDim, "");
  lv_obj_align(hint_, LV_ALIGN_RIGHT_MID, -5, 0);
}

void Header::set_title(const std::string& t) { lv_label_set_text(title_, t.c_str()); }
void Header::set_hint(const std::string& h) { lv_label_set_text(hint_, h.c_str()); }

// ---------- Art ----------

Art::Art(lv_obj_t* parent, const Fonts& f, int x, int y, int size) : size_(size) {
  frame_ = lv_obj_create(parent);
  lv_obj_remove_style_all(frame_);
  lv_obj_set_pos(frame_, x, y);
  lv_obj_set_size(frame_, size, size);
  lv_obj_set_style_radius(frame_, 6, 0);
  lv_obj_set_style_clip_corner(frame_, true, 0);
  style_gradient(frame_);
  lv_obj_remove_flag(frame_, LV_OBJ_FLAG_SCROLLABLE);
  icon_ = make_label(frame_, f.big_icons, 0xFFFFFF, "");
  lv_obj_center(icon_);
  image_ = lv_image_create(frame_);
  show(image_, false);
}

void Art::set(const ImageRef& ref, const char* icon) {
  lv_label_set_text(icon_, icon);
  lv_obj_center(icon_);
  if (ref == ref_) return;
  ref_ = ref;
  show(image_, false);
  picture_.reset();
}

void Art::refresh(ImageCache& cache) {
  if (picture_ || !ref_.valid()) return;
  picture_ = cache.get(ref_, size_, size_);
  if (!picture_) return;
  lv_image_set_src(image_, &picture_->dsc);
  show(image_, true);
}

// ---------- ListView ----------

namespace {
constexpr int kThumbW = 60, kThumbH = 34;
}

ListView::ListView(lv_obj_t* parent, const Fonts& f, int x, int y, int w, int h, bool tall) : row_h_(tall ? 38 : 19), h_(h), tall_(tall) {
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
    lv_obj_set_size(s.box, w - 4, row_h_);
    lv_obj_set_style_radius(s.box, 3, 0);
    lv_obj_set_style_bg_color(s.box, lv_color_hex(color::kSelect), 0);
    lv_obj_set_style_bg_opa(s.box, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(s.box, LV_OBJ_FLAG_SCROLLABLE);
    s.right = make_label(s.box, f.small, color::kDim, "");
    if (tall) {
      lv_obj_t* frame = lv_obj_create(s.box);
      lv_obj_remove_style_all(frame);
      lv_obj_set_pos(frame, 2, 2);
      lv_obj_set_size(frame, kThumbW, kThumbH);
      lv_obj_set_style_bg_color(frame, lv_color_hex(color::kCard), 0);
      lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
      lv_obj_remove_flag(frame, LV_OBJ_FLAG_SCROLLABLE);
      s.icon = make_label(frame, f.icons, color::kDim, "");
      s.image = lv_image_create(frame);
      s.bar = make_bar(frame, 0, kThumbH - 3, kThumbW, 3);
      s.left = make_line(s.box, f.normal, color::kText, kThumbW + 8, 2, 10);
      s.sub = make_line(s.box, f.small, color::kDim, kThumbW + 8, 20, w - kThumbW - 16);
    } else {
      s.icon = make_label(s.box, f.icons, color::kDim, "");
      lv_obj_align(s.icon, LV_ALIGN_LEFT_MID, 4, 0);
      s.left = make_line(s.box, f.normal, color::kText, 0, 0, 10);
    }
    slots_.push_back(std::move(s));
  }

  bar_ = lv_obj_create(root_);
  lv_obj_remove_style_all(bar_);
  lv_obj_set_style_bg_color(bar_, lv_color_hex(color::kDim), 0);
  lv_obj_set_style_bg_opa(bar_, LV_OPA_60, 0);
  lv_obj_set_style_radius(bar_, 1, 0);
  lv_obj_set_width(bar_, 2);

  empty_ = make_label(root_, f.normal, color::kDim, "");
  lv_obj_set_width(empty_, w - 20);
  lv_label_set_long_mode(empty_, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_align(empty_, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(empty_, LV_ALIGN_CENTER, 0, 0);
  redraw();
}

void ListView::set(int count, Source source, bool keep_selection) {
  count_ = count;
  source_ = std::move(source);
  if (!keep_selection) sel_ = top_ = 0;
  sel_ = std::clamp(sel_, 0, std::max(0, count_ - 1));
  redraw();
}

void ListView::select(int index) {
  sel_ = std::clamp(index, 0, std::max(0, count_ - 1));
  redraw();
}

void ListView::set_empty_text(const std::string& t) {
  lv_label_set_text(empty_, t.c_str());
}

void ListView::set_visible(bool v) { show(root_, v); }

void ListView::set_focused(bool f) {
  if (focused_ == f) return;
  focused_ = f;
  redraw();
}

bool ListView::handle_key(const KeyEvent& k) {
  if (count_ == 0) return false;
  const int page = static_cast<int>(slots_.size());
  switch (k.key) {
    case Key::Up:
      if (sel_ == 0 && !k.repeat) select(count_ - 1);  // wrap around, but not while a key is held
      else select(sel_ - 1);
      return true;
    case Key::Down:
      if (sel_ == count_ - 1 && !k.repeat) select(0);
      else select(sel_ + 1);
      return true;
    case Key::Left:
    case Key::PageUp: select(sel_ - page); return true;
    case Key::Right:
    case Key::PageDown: select(sel_ + page); return true;
    case Key::Home: select(0); return true;
    case Key::End: select(count_ - 1); return true;
    default: return false;
  }
}

void ListView::redraw() {
  const int page = static_cast<int>(slots_.size());
  if (sel_ < top_) top_ = sel_;
  if (sel_ >= top_ + page) top_ = sel_ - page + 1;
  top_ = std::clamp(top_, 0, std::max(0, count_ - page));

  for (int i = 0; i < page; ++i) {
    const int idx = top_ + i;
    Slot& s = slots_[static_cast<size_t>(i)];
    show(s.box, idx < count_);
    if (idx >= count_) continue;
    Row r = source_(idx);
    if (tall_ && !r.right.empty()) {  // the whole line for the name: "S01E02" is at its end
      r.sub = r.right + (r.sub.empty() ? "" : " \xC2\xB7 " + r.sub);
      r.right.clear();
    }
    const bool selected = idx == sel_;
    lv_label_set_text(s.left, r.text.c_str());
    lv_label_set_text(s.right, r.right.c_str());
    lv_label_set_text(s.icon, r.icon ? r.icon : "");
    lv_obj_align(s.right, tall_ ? LV_ALIGN_TOP_RIGHT : LV_ALIGN_RIGHT_MID, -4, tall_ ? 4 : 0);
    lv_obj_update_layout(s.right);
    const int left = tall_ ? kThumbW + 8 : r.icon ? 24 : 5;
    const int right = r.right.empty() ? 4 : lv_obj_get_width(s.right) + 10;
    lv_obj_set_width(s.left, std::max(20, lv_obj_get_width(s.box) - left - right));
    if (tall_) {
      lv_obj_center(s.icon);
      lv_label_set_text(s.sub, r.sub.c_str());
      PicturePtr p = images && r.image.valid() ? images->get(r.image, kThumbW, kThumbH) : nullptr;
      if (p) lv_image_set_src(s.image, &p->dsc);
      show(s.image, p != nullptr);
      s.picture = std::move(p);
      show(s.bar, r.progress > 0);
      lv_bar_set_value(s.bar, r.progress * 10, LV_ANIM_OFF);
    } else {
      lv_obj_align(s.left, LV_ALIGN_LEFT_MID, left, 0);
    }
    lv_obj_set_style_bg_opa(s.box, selected ? (focused_ ? LV_OPA_COVER : LV_OPA_40) : LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_color(s.left, lv_color_hex(r.marked ? color::kAccent : r.dim && !selected ? color::kDim : color::kText), 0);
  }

  show(bar_, count_ > page);
  if (count_ > page) {
    const int bar_h = std::max(8, h_ * page / count_);
    lv_obj_set_height(bar_, bar_h);
    lv_obj_set_pos(bar_, lv_obj_get_width(root_) - 2, static_cast<int>(static_cast<int64_t>(h_ - bar_h) * top_ / (count_ - page)));
  }
  show(empty_, count_ == 0);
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
  lv_obj_set_style_bg_color(box_, lv_color_hex(color::kPanel), 0);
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

void TextField::set_visible(bool v) {
  for (lv_obj_t* o : {label_, box_}) {
    if (v) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  }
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
  lv_obj_set_style_border_color(box_, lv_color_hex(focused_ ? color::kAccent : 0x3A4350), 0);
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
  place();
  lv_obj_add_flag(box_, LV_OBJ_FLAG_HIDDEN);
}

void Toast::show(const std::string& text, Kind kind, uint32_t ms) {
  const uint32_t c = kind == Kind::Error ? 0x8B2B2B : kind == Kind::Warning ? 0x7A5512 : 0x2A3340;
  lv_obj_set_style_bg_color(box_, lv_color_hex(c), 0);
  lv_label_set_text(label_, text.c_str());
  lv_obj_remove_flag(box_, LV_OBJ_FLAG_HIDDEN);
  place();
  pending_start_ = true;
  duration_ = ms;
}

void Toast::place() { lv_obj_align(box_, top_ ? LV_ALIGN_TOP_RIGHT : LV_ALIGN_BOTTOM_MID, top_ ? -6 : 0, top_ ? 25 : -6); }

void Toast::set_top(bool top) {
  if (top_ == top) return;
  top_ = top;
  place();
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

}  // namespace zlc::ui
