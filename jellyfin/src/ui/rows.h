#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "net/models.h"
#include "ui/widgets.h"

namespace finch::ui {

enum class Shape { Portrait, Landscape, Square };

// Jellyfin-style captions for a card: (title, detail).
std::pair<std::string, std::string> card_captions(const jf::Item& it);
// The artwork a card of this shape shows.
jf::ImageRef card_ref(const jf::Item& it, Shape shape);

// A titled horizontal row of cards ("Continue Watching", "Latest Movies", ...). Only the cards on
// screen exist; they are reused as the selection moves.
class CardRow {
 public:
  CardRow(lv_obj_t* parent, const Fonts& f, const std::string& title, Shape shape, int caption_lines, int card_w,
          int card_h);
  ~CardRow();
  CardRow(const CardRow&) = delete;
  CardRow& operator=(const CardRow&) = delete;

  void set_items(std::vector<jf::Item> items, bool keep_selection = false);
  const std::vector<jf::Item>& items() const { return items_; }
  int selected() const { return sel_; }
  void select(int i);
  const jf::Item* current() const { return items_.empty() ? nullptr : &items_[static_cast<size_t>(sel_)]; }
  bool empty() const { return items_.empty(); }

  void set_y(int y);
  void set_visible(bool v);
  void set_focused(bool f);
  int height() const { return height_; }
  // Left/Right. True when used.
  bool handle_key(const KeyEvent& k);
  void refresh(ImageCache& cache);

  // Optional caption override (e.g. episodes inside one season).
  std::function<std::pair<std::string, std::string>(const jf::Item&)> captions;

 private:
  void redraw();

  lv_obj_t* root_;
  std::vector<std::unique_ptr<Card>> cards_;
  std::vector<jf::Item> items_;
  Shape shape_;
  int card_w_, gap_ = 6;
  int sel_ = 0, first_ = 0, full_visible_ = 1;
  int height_;
  bool focused_ = false;
};

}  // namespace finch::ui
