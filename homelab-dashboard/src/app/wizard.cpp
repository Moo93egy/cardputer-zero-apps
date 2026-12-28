#include "app/wizard.h"

#include <algorithm>
#include <cctype>
#include <thread>

#include "app/platform.h"

namespace labdash::app {
namespace {

constexpr int kHeaderH = 18;
constexpr int kFooterH = 16;
constexpr int kRowH = 19;

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string bullets(size_t n) {
  std::string s;
  for (size_t i = 0; i < n; ++i) s += "\xE2\x80\xA2";  // U+2022
  return s;
}

}  // namespace

struct Wizard::Job {
  std::unique_ptr<Http> http;
  std::unique_ptr<SetupFlow> flow;
  std::mutex mu;
  bool running = false;
  bool done = false;
  SetupResult result;
};

Wizard::Wizard(const Fonts& fonts, bool dark, int other_widgets, bool start_with_add)
    : fonts_(fonts), dark_(dark), other_widgets_(other_widgets) {
  if (!load_services(services_path(), services_, load_error_)) services_.clear();
  if (start_with_add) view_ = View::Pick;
}

Wizard::~Wizard() = default;  // a running job keeps itself alive and ends on its own

lv_obj_t* Wizard::label(lv_obj_t* parent, const std::string& text, const lv_font_t* font, lv_color_t color) {
  lv_obj_t* l = lv_label_create(parent);
  lv_label_set_text(l, text.c_str());
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  return l;
}

std::string Wizard::tail_fit(const std::string& text, const lv_font_t* font, int width) const {
  auto w = [&](const std::string& s) {
    lv_point_t p;
    lv_text_get_size(&p, s.c_str(), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return p.x;
  };
  if (w(text) <= width) return text;
  std::string s = text;
  while (!s.empty() && w("\xE2\x80\xA6" + s) > width) {
    // Drop one UTF-8 character from the front.
    size_t n = 1;
    while (n < s.size() && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) ++n;
    s.erase(0, n);
  }
  return "\xE2\x80\xA6" + s;
}

std::string Wizard::kind_title(const std::string& type) const {
  for (const ServiceKind& k : service_kinds())
    if (k.type == type) return k.title;
  return type;
}

std::vector<size_t> Wizard::visible_fields() const {
  std::vector<size_t> v;
  for (size_t i = 0; i < form_.size(); ++i)
    if (field_visible(form_, form_[i])) v.push_back(i);
  return v;
}

std::vector<size_t> Wizard::filtered_entities() const {
  std::vector<size_t> v;
  const std::string f = lower(filter_);
  for (size_t i = 0; i < result_.entities.size(); ++i) {
    const EntityInfo& e = result_.entities[i];
    if (f.empty() || lower(e.id).find(f) != std::string::npos || lower(e.name).find(f) != std::string::npos) {
      v.push_back(i);
    }
  }
  return v;
}

// ------------------------------------------------------------------ actions

void Wizard::open_form(const std::string& type, int edit_index) {
  auto job = std::make_shared<Job>();
  job->http = make_curl_http();
  job->flow = make_setup_flow(type, *job->http);
  if (!job->flow) {
    flash_ = "Edit this one in services.json";
    flash_until_ = tick_ms() + 4000;
    return;
  }
  job_ = job;
  type_ = type;
  edit_index_ = edit_index;
  form_ = job->flow->fields(edit_index >= 0 ? services_[static_cast<size_t>(edit_index)] : json::object());
  field_sel_ = 0;
  view_ = View::Form;
}

void Wizard::connect() {
  if (!job_ || job_->running) return;
  auto job = job_;
  {
    std::lock_guard<std::mutex> lock(job->mu);
    job->running = true;
    job->done = false;
  }
  const std::vector<FormField> form = form_;
  std::thread([job, form] {
    SetupResult r = job->flow->start(form);
    std::lock_guard<std::mutex> lock(job->mu);
    job->result = std::move(r);
    job->done = true;
    job->running = false;
  }).detach();
  view_ = View::Working;
}

void Wizard::send_code() {
  if (!job_ || job_->running) return;
  auto job = job_;
  {
    std::lock_guard<std::mutex> lock(job->mu);
    job->running = true;
    job->done = false;
  }
  const std::string code = code_;
  std::thread([job, code] {
    SetupResult r = job->flow->submit_code(code);
    std::lock_guard<std::mutex> lock(job->mu);
    job->result = std::move(r);
    job->done = true;
    job->running = false;
  }).detach();
  view_ = View::Working;
}

void Wizard::finish_job() {
  {
    std::lock_guard<std::mutex> lock(job_->mu);
    result_ = job_->result;
    job_->done = false;
  }
  // Forget the password as soon as it is not needed.
  if (result_.status == SetupResult::Status::Done) {
    for (FormField& f : form_)
      if (f.key == "password" || f.key == "ipassword") f.value.clear();
  }
  if (result_.status == SetupResult::Status::NeedCode) {
    code_.clear();
    code_prompt_ = result_.message;
    view_ = View::Code;
    return;
  }
  if (result_.status == SetupResult::Status::Done && !result_.entities.empty()) {
    picked_.assign(result_.entities.size(), false);
    // Editing: keep the entities picked before.
    if (edit_index_ >= 0) {
      const json& old = services_[static_cast<size_t>(edit_index_)];
      for (const json& id : old.value("entities", json::array())) {
        const std::string s = id.is_string() ? id.get<std::string>() : id.value("id", std::string());
        for (size_t i = 0; i < result_.entities.size(); ++i)
          if (result_.entities[i].id == s) picked_[i] = true;
      }
    }
  }
  view_ = View::Result;
}

void Wizard::save(const json& widget_in) {
  json widget = widget_in;
  if (type_ == "homeassistant") {
    json ids = json::array();
    for (size_t i = 0; i < picked_.size() && i < result_.entities.size(); ++i)
      if (picked_[i]) ids.push_back(result_.entities[i].id);
    if (!ids.empty()) widget["entities"] = ids;
  }
  if (edit_index_ >= 0 && static_cast<size_t>(edit_index_) < services_.size()) {
    services_[static_cast<size_t>(edit_index_)] = widget;
    list_sel_ = static_cast<size_t>(edit_index_) + 1;
  } else {
    services_.push_back(widget);
    list_sel_ = services_.size();
  }
  std::string err;
  if (save_services(services_path(), services_, err)) {
    changed_ = true;
    flash_ = "Saved " + widget.value("name", std::string("service"));
  } else {
    flash_ = err;
  }
  flash_until_ = tick_ms() + 5000;
  job_.reset();
  form_.clear();
  view_ = View::List;
}

void Wizard::delete_selected() {
  if (list_sel_ == 0 || list_sel_ > services_.size()) return;
  const std::string name = services_[list_sel_ - 1].value("name", std::string("service"));
  services_.erase(services_.begin() + static_cast<long>(list_sel_ - 1));
  std::string err;
  if (save_services(services_path(), services_, err)) {
    changed_ = true;
    flash_ = "Deleted " + name;
  } else {
    flash_ = err;
  }
  flash_until_ = tick_ms() + 4000;
  if (list_sel_ > services_.size()) list_sel_ = services_.size();
}

// ------------------------------------------------------------------ keys

void Wizard::handle(const KeyEvent& k) {
  switch (view_) {
    case View::List: handle_list(k); break;
    case View::Pick: handle_pick(k); break;
    case View::Form: handle_form(k); break;
    case View::Working: break;  // wait for the answer (every request has a timeout)
    case View::Code: handle_code(k); break;
    case View::Result: handle_result(k); break;
    case View::Entities: handle_entities(k); break;
  }
}

void Wizard::handle_list(const KeyEvent& raw) {
  const KeyEvent k = navigation_key(raw);
  const size_t rows = services_.size() + 1;  // "Add" first
  if (k.key != Key::Backspace) confirm_delete_ = false;
  switch (k.key) {
    case Key::Esc: closed_ = true; break;
    case Key::Up: if (list_sel_ > 0) --list_sel_; break;
    case Key::Down: case Key::Tab: if (list_sel_ + 1 < rows) ++list_sel_; break;
    case Key::Enter:
      if (list_sel_ == 0) {
        view_ = View::Pick;
      } else {
        const json& s = services_[list_sel_ - 1];
        open_form(s.value("type", std::string()), static_cast<int>(list_sel_ - 1));
      }
      break;
    case Key::Backspace:
      if (list_sel_ == 0) break;
      if (confirm_delete_) {
        confirm_delete_ = false;
        delete_selected();
      } else {
        confirm_delete_ = true;
      }
      break;
    case Key::Char:
      if (k.ch == 'a' || k.ch == 'A' || k.ch == '+') view_ = View::Pick;
      break;
    default: break;
  }
}

void Wizard::handle_pick(const KeyEvent& raw) {
  const KeyEvent k = navigation_key(raw);
  const size_t n = service_kinds().size();
  switch (k.key) {
    case Key::Esc: view_ = View::List; break;
    case Key::Up: if (pick_sel_ >= 2) pick_sel_ -= 2; break;
    case Key::Down: if (pick_sel_ + 2 < n) pick_sel_ += 2; break;
    case Key::Left: if (pick_sel_ > 0) --pick_sel_; break;
    case Key::Right: if (pick_sel_ + 1 < n) ++pick_sel_; break;
    case Key::Tab: pick_sel_ = (pick_sel_ + 1) % n; break;
    case Key::Enter: open_form(service_kinds()[pick_sel_].type, -1); break;
    case Key::Char:
      if (k.ch >= '1' && k.ch < static_cast<char>('1' + n)) open_form(service_kinds()[static_cast<size_t>(k.ch - '1')].type, -1);
      break;
    default: break;
  }
}

void Wizard::handle_form(const KeyEvent& k) {
  const std::vector<size_t> vis = visible_fields();
  if (field_sel_ > vis.size()) field_sel_ = vis.size();
  const bool on_button = field_sel_ == vis.size();
  FormField* f = on_button ? nullptr : &form_[vis[field_sel_]];
  auto cycle = [&](int dir) {
    if (!f || f->kind != FormField::Kind::Choice) return;
    auto it = std::find(f->options.begin(), f->options.end(), f->value);
    long i = it == f->options.end() ? 0 : it - f->options.begin();
    const long n = static_cast<long>(f->options.size());
    f->value = f->options[static_cast<size_t>(((i + dir) % n + n) % n)];
    // The visible fields change with the mode; stay on this one.
    const std::vector<size_t> now = visible_fields();
    const size_t idx = static_cast<size_t>(f - form_.data());
    field_sel_ = static_cast<size_t>(std::find(now.begin(), now.end(), idx) - now.begin());
  };
  switch (k.key) {
    case Key::Esc:
      job_.reset();
      view_ = edit_index_ >= 0 ? View::List : View::Pick;
      break;
    case Key::Up:
      if (field_sel_ > 0) --field_sel_;
      break;
    case Key::Down:
      if (field_sel_ < vis.size()) ++field_sel_;
      break;
    case Key::Tab:
      field_sel_ = field_sel_ < vis.size() ? field_sel_ + 1 : 0;
      break;
    case Key::Enter:
      if (on_button) connect();
      else ++field_sel_;
      break;
    case Key::Left: cycle(-1); break;
    case Key::Right: cycle(1); break;
    case Key::Backspace:
      if (f && f->kind != FormField::Kind::Choice && !f->value.empty()) f->value.pop_back();
      break;
    case Key::Char:
      if (!f) break;
      if (f->kind == FormField::Kind::Choice) {
        if (k.ch == ' ') cycle(1);
      } else if (f->value.size() < 512) {
        f->value += k.ch;
        last_typed_ = tick_ms();
      }
      break;
    default: break;
  }
}

void Wizard::handle_code(const KeyEvent& k) {
  switch (k.key) {
    case Key::Esc: view_ = View::Form; break;
    case Key::Backspace: if (!code_.empty()) code_.pop_back(); break;
    case Key::Enter: if (!code_.empty()) send_code(); break;
    case Key::Char: if (code_.size() < 32 && k.ch != ' ') code_ += k.ch; break;
    default: break;
  }
}

void Wizard::handle_result(const KeyEvent& raw) {
  const KeyEvent k = navigation_key(raw);
  if (result_.status != SetupResult::Status::Done) {
    if (k.key == Key::Enter || k.key == Key::Esc || k.key == Key::Backspace) view_ = View::Form;
    return;
  }
  if (k.key == Key::Enter) {
    save(result_.widget);
  } else if (k.key == Key::Esc) {
    view_ = View::Form;
  } else if (k.key == Key::Char && (k.ch == 'p' || k.ch == 'P') && !result_.entities.empty()) {
    filter_.clear();
    entity_sel_ = 0;
    view_ = View::Entities;
  }
}

void Wizard::handle_entities(const KeyEvent& k) {
  const std::vector<size_t> list = filtered_entities();
  switch (k.key) {
    case Key::Esc: view_ = View::Result; break;
    case Key::Up: if (entity_sel_ > 0) --entity_sel_; break;
    case Key::Down: if (entity_sel_ + 1 < list.size()) ++entity_sel_; break;
    case Key::PageDown: entity_sel_ = std::min(entity_sel_ + 6, list.empty() ? 0 : list.size() - 1); break;
    case Key::PageUp: entity_sel_ = entity_sel_ > 6 ? entity_sel_ - 6 : 0; break;
    case Key::Enter:
      if (entity_sel_ < list.size()) picked_[list[entity_sel_]] = !picked_[list[entity_sel_]];
      break;
    case Key::Tab: save(result_.widget); break;
    case Key::Backspace:
      if (!filter_.empty()) filter_.pop_back(), entity_sel_ = 0;
      break;
    case Key::Char:
      if (filter_.size() < 40) filter_ += k.ch, entity_sel_ = 0;
      break;
    default: break;
  }
}

// ------------------------------------------------------------------ drawing

bool Wizard::tick() {
  bool redraw = false;
  if (job_) {
    bool done;
    {
      std::lock_guard<std::mutex> lock(job_->mu);
      done = job_->done;
    }
    if (done && view_ == View::Working) {
      finish_job();
      redraw = true;
    }
  }
  const uint32_t now = tick_ms();
  const uint32_t period = view_ == View::Working ? 350 : 500;
  if (now - last_blink_ >= period) {
    last_blink_ = now;
    blink_ = !blink_;
    if (view_ == View::Form || view_ == View::Code || view_ == View::Entities || view_ == View::Working) redraw = true;
  }
  if (!flash_.empty() && now > flash_until_) {
    flash_.clear();
    redraw = true;
  }
  return redraw;
}

void Wizard::header(lv_obj_t* scr, const std::string& title, const std::string& right) {
  const Palette p = palette(dark_);
  lv_obj_t* bar = box(scr, 0, 0, kScreenW, kHeaderH, p.header);
  lv_obj_t* t = label(bar, title, fonts_.bold, p.text);
  one_line(t, right.empty() ? kScreenW - 10 : 200);
  lv_obj_align(t, LV_ALIGN_LEFT_MID, 5, 0);
  if (!right.empty()) {
    lv_obj_t* r = label(bar, right, fonts_.small, p.dim);
    lv_obj_align(r, LV_ALIGN_RIGHT_MID, -5, 0);
  }
}

void Wizard::footer(lv_obj_t* scr, const std::string& text, bool warn) {
  const Palette p = palette(dark_);
  lv_obj_t* foot = box(scr, 0, kScreenH - kFooterH, kScreenW, kFooterH, p.header);
  lv_obj_t* f = label(foot, text, fonts_.small, warn ? p.warn : p.dim);
  one_line(f, kScreenW - 10);
  lv_obj_align(f, LV_ALIGN_LEFT_MID, 5, 0);
}

void Wizard::render(lv_obj_t* scr) {
  const Palette p = palette(dark_);
  lv_obj_clean(scr);
  lv_obj_set_style_bg_color(scr, p.bg, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  switch (view_) {
    case View::List: render_list(scr); break;
    case View::Pick: render_pick(scr); break;
    case View::Form: render_form(scr); break;
    case View::Working: render_working(scr); break;
    case View::Code: render_code(scr); break;
    case View::Result: render_result(scr); break;
    case View::Entities: render_entities(scr); break;
  }
}

void Wizard::render_list(lv_obj_t* scr) {
  const Palette p = palette(dark_);
  header(scr, "Services", std::to_string(services_.size()) + " added here");
  const size_t rows = services_.size() + 1;
  const int top = kHeaderH + 2, row_h = 22;
  const int fit = (kScreenH - kFooterH - top - (other_widgets_ ? 14 : 0)) / row_h;
  size_t first = list_sel_ >= static_cast<size_t>(fit) ? list_sel_ - fit + 1 : 0;
  for (size_t r = 0; r < static_cast<size_t>(fit) && first + r < rows; ++r) {
    const size_t i = first + r;
    const int y = top + static_cast<int>(r) * row_h;
    const bool sel = i == list_sel_;
    lv_obj_t* row = box(scr, 2, y, kScreenW - 4, row_h - 2, sel ? p.tile_sel : p.tile, 3);
    if (sel) {
      lv_obj_set_style_border_color(row, confirm_delete_ ? p.down : p.border_sel, 0);
      lv_obj_set_style_border_width(row, 1, 0);
    }
    if (i == 0) {
      lv_obj_t* l = label(row, LV_SYMBOL_PLUS "  Add a service", fonts_.bold, p.border_sel);
      lv_obj_align(l, LV_ALIGN_LEFT_MID, 8, 0);
      lv_obj_t* d = label(row, "Jellyfin, Wazuh, Proxmox...", fonts_.small, p.dim);
      one_line(d, 150);
      lv_obj_align(d, LV_ALIGN_RIGHT_MID, -6, 0);
      continue;
    }
    const json& s = services_[i - 1];
    lv_obj_t* n = label(row, s.value("name", std::string("?")), fonts_.bold, p.text);
    one_line(n, 120);
    lv_obj_align(n, LV_ALIGN_LEFT_MID, 8, 0);
    std::string where = s.value("url", std::string());
    const auto sep = where.find("://");
    if (sep != std::string::npos) where = where.substr(sep + 3);
    lv_obj_t* d = label(row, kind_title(s.value("type", std::string())) + " · " + where, fonts_.small, p.dim);
    one_line(d, kScreenW - 4 - 136);
    lv_obj_align(d, LV_ALIGN_LEFT_MID, 132, 0);
  }
  if (other_widgets_) {
    lv_obj_t* o = label(scr, "+ " + std::to_string(other_widgets_) + " more from config.json (edit that file to change them)",
                        fonts_.small, p.dim);
    one_line(o, kScreenW - 10);
    lv_obj_set_pos(o, 6, kScreenH - kFooterH - 15);
  }
  if (!flash_.empty()) footer(scr, flash_, false);
  else if (!load_error_.empty()) footer(scr, load_error_, true);
  else if (confirm_delete_) footer(scr, "Press Del again to delete " + services_[list_sel_ - 1].value("name", std::string()), true);
  else if (list_sel_ == 0) footer(scr, "Enter add  \xC2\xB7  Esc back to the dashboard");
  else footer(scr, "Enter edit  \xC2\xB7  Del delete  \xC2\xB7  Esc back");
}

void Wizard::render_pick(lv_obj_t* scr) {
  const Palette p = palette(dark_);
  header(scr, "Add a service");
  const auto& kinds = service_kinds();
  const int top = kHeaderH + 4, row_h = 44, col_w = (kScreenW - 10) / 2;
  for (size_t i = 0; i < kinds.size(); ++i) {
    const int x = 4 + static_cast<int>(i % 2) * (col_w + 2), y = top + static_cast<int>(i / 2) * row_h;
    const bool sel = i == pick_sel_;
    lv_obj_t* row = box(scr, x, y, col_w, row_h - 4, sel ? p.tile_sel : p.tile, 4);
    if (sel) {
      lv_obj_set_style_border_color(row, p.border_sel, 0);
      lv_obj_set_style_border_width(row, 1, 0);
    }
    lv_obj_t* num = label(row, std::to_string(i + 1), fonts_.big, sel ? p.border_sel : p.dim);
    lv_obj_align(num, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_t* t = label(row, kinds[i].title, fonts_.bold, p.text);
    one_line(t, col_w - 30);
    lv_obj_set_pos(t, 26, 4);
    lv_obj_t* b = label(row, kinds[i].blurb, fonts_.small, p.dim);
    one_line(b, col_w - 30);
    lv_obj_set_pos(b, 26, 20);
  }
  footer(scr, "Enter or 1-" + std::to_string(kinds.size()) + " choose  \xC2\xB7  Esc back");
}

void Wizard::render_form(lv_obj_t* scr) {
  const Palette p = palette(dark_);
  header(scr, (edit_index_ >= 0 ? "Edit " : "Add ") + kind_title(type_));
  const std::vector<size_t> vis = visible_fields();
  if (field_sel_ > vis.size()) field_sel_ = vis.size();
  const int top = kHeaderH + 2;
  const int fit = (kScreenH - kFooterH - top) / kRowH;
  const size_t rows = vis.size() + 1;
  const size_t first = field_sel_ >= static_cast<size_t>(fit) ? field_sel_ - fit + 1 : 0;
  const int lw = 78, vx = 84, vw = kScreenW - vx - 4;
  for (size_t r = 0; r < static_cast<size_t>(fit) && first + r < rows; ++r) {
    const size_t i = first + r;
    const int y = top + static_cast<int>(r) * kRowH;
    const bool sel = i == field_sel_;
    if (i == vis.size()) {  // the button
      lv_obj_t* b = box(scr, vx, y + 1, 110, kRowH - 3, sel ? p.border_sel : p.tile, 4);
      lv_obj_t* t = label(b, LV_SYMBOL_OK "  Connect", fonts_.bold, sel ? lv_color_white() : p.text);
      lv_obj_center(t);
      continue;
    }
    const FormField& f = form_[vis[i]];
    lv_obj_t* l = label(scr, f.label, fonts_.small, sel ? p.text : p.dim);
    one_line(l, lw);
    lv_obj_set_pos(l, 6, y + 3);
    lv_obj_t* v = box(scr, vx, y + 1, vw, kRowH - 3, sel ? p.tile_sel : p.tile, 3);
    if (sel) {
      lv_obj_set_style_border_color(v, p.border_sel, 0);
      lv_obj_set_style_border_width(v, 1, 0);
    }
    std::string text;
    lv_color_t color = p.text;
    if (f.kind == FormField::Kind::Choice) {
      text = sel ? LV_SYMBOL_LEFT "  " + f.value + "  " LV_SYMBOL_RIGHT : f.value;
    } else if (f.value.empty() && !sel) {
      text = f.hint;
      color = p.unknown;
    } else {
      if (f.kind == FormField::Kind::Secret) {
        // Show the last character for a moment, like a phone does.
        const bool peek = sel && !f.value.empty() && tick_ms() - last_typed_ < 1200;
        text = peek ? bullets(f.value.size() - 1) + f.value.back() : bullets(f.value.size());
      } else {
        text = f.value;
      }
      if (sel) text += blink_ ? "|" : " ";
      text = tail_fit(text, fonts_.normal, vw - 10);
      if (f.value.empty() && sel && !f.hint.empty()) {
        lv_obj_t* h = label(v, f.hint, fonts_.small, p.unknown);
        one_line(h, vw - 20);
        lv_obj_align(h, LV_ALIGN_LEFT_MID, 12, 0);
      }
    }
    lv_obj_t* t = label(v, text, f.kind == FormField::Kind::Choice ? fonts_.small : fonts_.normal, color);
    if (f.kind == FormField::Kind::Choice) one_line(t, vw - 10);
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 5, 0);
  }
  std::string hint;
  if (field_sel_ == vis.size()) {
    hint = "Enter connect  \xC2\xB7  \xE2\x86\x91 back to the fields  \xC2\xB7  Esc cancel";
  } else if (form_[vis[field_sel_]].kind == FormField::Kind::Choice) {
    hint = "\xE2\x86\x90 \xE2\x86\x92 or Space change  \xC2\xB7  Enter next  \xC2\xB7  Esc cancel";
  } else {
    hint = "Type  \xC2\xB7  Enter next  \xC2\xB7  Tab / fn+arrows move  \xC2\xB7  Esc cancel";
  }
  footer(scr, hint);
}

void Wizard::render_working(lv_obj_t* scr) {
  const Palette p = palette(dark_);
  header(scr, kind_title(type_));
  static const char* kDots[] = {"", ".", "..", "..."};
  const int phase = static_cast<int>((tick_ms() / 350) % 4);
  lv_obj_t* l = label(scr, std::string("Signing in") + kDots[phase], fonts_.big, p.text);
  lv_obj_set_pos(l, 20, 56);
  lv_obj_t* d = label(scr, "Talking to " + field_value(form_, "url") + "\nThis can take a few seconds.", fonts_.small, p.dim);
  lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_width(d, kScreenW - 40);
  lv_obj_set_pos(d, 20, 84);
  // A small bar that runs left to right.
  const int x = 20 + static_cast<int>((tick_ms() / 25) % 240);
  box(scr, 20, 120, 280, 3, p.tile, 1);
  box(scr, std::min(x, 260), 120, 40, 3, p.border_sel, 1);
}

void Wizard::render_code(lv_obj_t* scr) {
  const Palette p = palette(dark_);
  header(scr, kind_title(type_) + "  \xC2\xB7  two-factor code");
  lv_obj_t* l = label(scr, code_prompt_, fonts_.normal, p.text);
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_width(l, kScreenW - 24);
  lv_obj_set_pos(l, 12, 34);
  lv_obj_t* v = box(scr, 60, 70, 200, 30, p.tile_sel, 4);
  lv_obj_set_style_border_color(v, p.border_sel, 0);
  lv_obj_set_style_border_width(v, 1, 0);
  lv_obj_t* t = label(v, code_ + (blink_ ? "|" : " "), fonts_.big, p.text);
  lv_obj_center(t);
  footer(scr, "Enter send  \xC2\xB7  Esc back to the form");
}

void Wizard::render_result(lv_obj_t* scr) {
  const Palette p = palette(dark_);
  const bool ok = result_.status == SetupResult::Status::Done;
  header(scr, kind_title(type_));
  lv_obj_t* icon = label(scr, ok ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE, &lv_font_montserrat_16, ok ? p.ok : p.down);
  lv_obj_set_pos(icon, 12, 30);
  lv_obj_t* t = label(scr, ok ? "Connected" : "Could not connect", fonts_.big, ok ? p.ok : p.down);
  lv_obj_set_pos(t, 34, 27);
  lv_obj_t* m = label(scr, result_.message, fonts_.normal, p.text);
  lv_label_set_long_mode(m, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_width(m, kScreenW - 24);
  lv_obj_set_pos(m, 12, 54);
  if (ok) {
    lv_obj_t* n = label(scr, "Tile name: " + result_.widget.value("name", std::string()), fonts_.small, p.dim);
    lv_obj_set_pos(n, 12, 96);
    if (!result_.entities.empty()) {
      size_t count = 0;
      for (bool b : picked_) count += b;
      const std::string what = count ? std::to_string(count) + " picked entities" : "the whole-home overview";
      lv_obj_t* e = label(scr, "Shows " + what + ". Press P to pick favourite entities.", fonts_.small, p.dim);
      lv_label_set_long_mode(e, LV_LABEL_LONG_MODE_WRAP);
      lv_obj_set_width(e, kScreenW - 24);
      lv_obj_set_pos(e, 12, 112);
    }
    footer(scr, "Enter save  \xC2\xB7  Esc back to the form");
  } else {
    footer(scr, "Enter back to the form to fix it");
  }
}

void Wizard::render_entities(lv_obj_t* scr) {
  const Palette p = palette(dark_);
  size_t count = 0;
  for (bool b : picked_) count += b;
  header(scr, "Pick entities", std::to_string(count) + " picked");
  // Search box.
  lv_obj_t* s = box(scr, 2, kHeaderH + 2, kScreenW - 4, 18, p.tile, 3);
  lv_obj_t* st = label(s, filter_.empty() ? std::string(LV_SYMBOL_EYE_OPEN "  type to search") : filter_ + (blink_ ? "|" : " "),
                       fonts_.small, filter_.empty() ? p.unknown : p.text);
  one_line(st, kScreenW - 16);
  lv_obj_align(st, LV_ALIGN_LEFT_MID, 5, 0);

  const std::vector<size_t> list = filtered_entities();
  const int top = kHeaderH + 22, row_h = 16;
  const int fit = (kScreenH - kFooterH - top) / row_h;
  if (entity_sel_ >= list.size()) entity_sel_ = list.empty() ? 0 : list.size() - 1;
  const size_t first = entity_sel_ >= static_cast<size_t>(fit) ? entity_sel_ - fit + 1 : 0;
  for (size_t r = 0; r < static_cast<size_t>(fit) && first + r < list.size(); ++r) {
    const size_t i = list[first + r];
    const EntityInfo& e = result_.entities[i];
    const int y = top + static_cast<int>(r) * row_h;
    if (first + r == entity_sel_) box(scr, 2, y, kScreenW - 4, row_h, p.tile_sel, 3);
    lv_obj_t* c = label(scr, picked_[i] ? LV_SYMBOL_OK : "", &lv_font_montserrat_12, p.ok);
    lv_obj_set_pos(c, 6, y + 2);
    lv_obj_t* n = label(scr, e.name, fonts_.small, picked_[i] ? p.text : p.dim);
    one_line(n, 170);
    lv_obj_set_pos(n, 22, y + 1);
    lv_obj_t* v = label(scr, e.state, fonts_.small, p.dim);
    one_line(v, kScreenW - 200);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(v, 196, y + 1);
  }
  if (list.empty()) {
    lv_obj_t* l = label(scr, "Nothing matches", fonts_.small, p.dim);
    lv_obj_set_pos(l, 10, top + 4);
  }
  footer(scr, "Enter pick  \xC2\xB7  fn+\xE2\x86\x91\xE2\x86\x93 move  \xC2\xB7  Tab save  \xC2\xB7  Esc back");
}

// ------------------------------------------------------------------ screenshots

void Wizard::demo_view(View v, const std::string& type) {
  type_ = type;
  if (v == View::List) {
    services_ = {
        {{"type", "proxmox"}, {"name", "homelab"}, {"url", "https://192.168.1.10:8006"}},
        {{"type", "homeassistant"}, {"name", "Home"}, {"url", "http://homeassistant.local:8123"}},
        {{"type", "truenas"}, {"name", "nas"}, {"url", "https://192.168.1.30"}},
    };
    list_sel_ = 0;
  }
  if (v == View::Form || v == View::Working) {
    auto http = make_fixture_http("/nonexistent");
    form_ = make_setup_flow(type, *http)->fields(json::object());
    for (FormField& f : form_) {
      if (f.key == "url") f.value = type == "proxmox" ? "192.168.1.10" : type == "truenas" ? "192.168.1.30"
                                      : type == "homeassistant" ? "homeassistant.local" : type + ".lan";
      if (f.key == "user" && type == "proxmox") f.value = "root";
      if (f.key == "user" && type == "homeassistant") f.value = "sam";
      if (f.key == "password" || f.key == "ipassword") f.value = "hunter22";
    }
    field_sel_ = 3;
    last_typed_ = 0;
  }
  if (v == View::Result || v == View::Entities) {
    result_.status = SetupResult::Status::Done;
    if (type == "homeassistant") {
      result_.message = "Home Assistant 2026.11.3 \xC2\xB7 18 entities";
      result_.widget = {{"name", "Home"}};
      result_.entities = {{"person.sam", "Sam", "home"},
                          {"binary_sensor.back_door", "Back door", "on"},
                          {"lock.front_door", "Front door", "locked"},
                          {"climate.living_room", "Living room", "heat"},
                          {"sensor.house_power", "House power", "1342.7 W"},
                          {"sensor.outdoor_temperature", "Outside", "4.2 \xC2\xB0" "C"},
                          {"light.kitchen", "Kitchen", "on"},
                          {"light.desk", "Desk lamp", "on"}};
      picked_ = {false, true, true, false, true, true, false, false};
      entity_sel_ = 2;
    } else {
      result_.message = "CPU 23% \xC2\xB7 4/5 guests \xC2\xB7 RAM 62%";
      result_.widget = {{"name", "homelab"}};
    }
  }
  if (v == View::Code) code_ = "4821", code_prompt_ = "Enter the code from your authenticator app";
  blink_ = true;
  view_ = v;
}

}  // namespace labdash::app
