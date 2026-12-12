#include "ui/rows.h"

#include <algorithm>

#include "platform/platform.h"

namespace finch::ui {

std::pair<std::string, std::string> card_captions(const jf::Item& it) {
  if (it.type == "Episode") {
    std::string se;
    if (it.parent_index_number >= 0) se += "S" + std::to_string(it.parent_index_number);
    if (it.index_number >= 0) se += (se.empty() ? "E" : ":E") + std::to_string(it.index_number);
    if (!se.empty()) se += " - ";
    return {it.series_name.empty() ? it.name : it.series_name, se + it.name};
  }
  if (it.type == "Series") {
    std::string years;
    if (it.year > 0) {
      years = std::to_string(it.year);
      if (it.status == "Continuing") years += " - Present";
      else if (it.end_year > it.year) years += " - " + std::to_string(it.end_year);
    }
    return {it.name, years};
  }
  if (it.type == "MusicAlbum") return {it.name, it.album_artist};
  if (it.is_audio()) return {it.name, it.artists.empty() ? it.album_artist : it.artists.front()};
  if (it.type == "Season") {
    return {it.name, it.child_count > 0 ? std::to_string(it.child_count) + " episodes" : std::string()};
  }
  return {it.name, it.year > 0 ? std::to_string(it.year) : std::string()};
}

jf::ImageRef card_ref(const jf::Item& it, Shape shape) {
  return shape == Shape::Landscape ? jf::landscape_ref(it) : jf::poster_ref(it);
}

CardRow::CardRow(lv_obj_t* parent, const Fonts& f, const std::string& title, Shape shape, int caption_lines, int card_w,
                 int card_h)
    : shape_(shape), card_w_(card_w) {
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t* t = make_label(root_, f.bold, color::kText, title);
  lv_obj_set_pos(t, 8, 0);

  const int pitch = card_w + gap_;
  full_visible_ = std::max(1, (platform::kScreenW - 8 + gap_) / pitch);
  const int slots = (platform::kScreenW - 8 + pitch - 1) / pitch;
  for (int i = 0; i < slots; ++i) {
    auto c = std::make_unique<Card>(root_, f, card_w, card_h, caption_lines);
    c->set_pos(8 + i * pitch, 19);
    cards_.push_back(std::move(c));
  }
  height_ = 19 + cards_.front()->full_height() + 6;
  lv_obj_set_size(root_, platform::kScreenW, height_);
  redraw();
}

CardRow::~CardRow() {
  cards_.clear();
  lv_obj_delete(root_);
}

void CardRow::set_items(std::vector<jf::Item> items, bool keep_selection) {
  items_ = std::move(items);
  if (!keep_selection) sel_ = first_ = 0;
  sel_ = std::clamp(sel_, 0, std::max(0, static_cast<int>(items_.size()) - 1));
  redraw();
}

void CardRow::select(int i) {
  if (items_.empty()) return;
  sel_ = std::clamp(i, 0, static_cast<int>(items_.size()) - 1);
  redraw();
}

void CardRow::set_y(int y) { lv_obj_set_y(root_, y); }

void CardRow::set_visible(bool v) {
  if (v) lv_obj_remove_flag(root_, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);
}

void CardRow::set_focused(bool f) {
  focused_ = f;
  redraw();
}

bool CardRow::handle_key(const KeyEvent& k) {
  if (items_.empty()) return false;
  const int n = static_cast<int>(items_.size());
  switch (k.key) {
    case Key::Left:
      if (sel_ == 0) return true;
      select(sel_ - 1);
      return true;
    case Key::Right:
      if (sel_ == n - 1) return true;
      select(sel_ + 1);
      return true;
    case Key::Home: select(0); return true;
    case Key::End: select(n - 1); return true;
    default: return false;
  }
}

void CardRow::redraw() {
  const int n = static_cast<int>(items_.size());
  if (sel_ < first_) first_ = sel_;
  if (sel_ > first_ + full_visible_ - 1) first_ = sel_ - full_visible_ + 1;
  first_ = std::clamp(first_, 0, std::max(0, n - 1));
  for (int i = 0; i < static_cast<int>(cards_.size()); ++i) {
    Card& c = *cards_[static_cast<size_t>(i)];
    const int idx = first_ + i;
    if (idx >= n) {
      c.set_visible(false);
      continue;
    }
    const jf::Item& it = items_[static_cast<size_t>(idx)];
    const auto cap = captions ? captions(it) : card_captions(it);
    c.set(it, card_ref(it, shape_), cap.first, cap.second);
    c.set_selected(focused_ && idx == sel_);
    c.set_visible(true);
  }
}

void CardRow::refresh(ImageCache& cache) {
  for (auto& c : cards_) c->refresh(cache);
}

}  // namespace finch::ui
