#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui/app.h"

namespace zerostream::ui {

// The strip along the top of the five main pages.
class TabBar {
 public:
  TabBar(lv_obj_t* parent, const Fonts& f, Tab active);
  void set_focused(bool on);
  bool focused() const { return focused_; }
  void move(int delta);
  Tab selected() const { return static_cast<Tab>(at_); }
  void set_clock(const std::string& t);

 private:
  void redraw();
  std::vector<lv_obj_t*> boxes_, labels_;
  lv_obj_t* clock_;
  int active_, at_;
  bool focused_ = false;
};

// A main page. Up at the top, Tab or 1 to 5 go to the other pages; Esc goes home.
class TabScreen : public Screen {
 public:
  TabScreen(App& app, Tab tab);
  bool on_key(const KeyEvent& k) final;
  void tick(uint32_t now) override;

 protected:
  // Return false for keys the page has no use for.
  virtual bool page_key(const KeyEvent& k) = 0;
  // The strip got or lost the keys.
  virtual void on_focus(bool page) { (void)page; }
  bool page_focused() const { return !bar_.focused(); }

 private:
  void focus_bar(bool on);
  void go(Tab t);
  Tab tab_;
  TabBar bar_;
  uint32_t clock_at_ = 0;
};

// Rows of posters under each other, with the title and facts of the selected one on top.
class RowsView {
 public:
  RowsView(App& app, lv_obj_t* parent, int y);
  // Keeps the selection when it still fits.
  void set_rows(std::vector<media::Row> rows);
  const std::vector<media::Row>& rows() const { return rows_; }
  const media::Entry* selected() const;
  int row() const { return row_; }
  int column() const { return rows_.empty() ? 0 : cols_[static_cast<size_t>(row_)]; }
  void select(int row, int column);
  // Shown in the middle while there are no rows.
  void set_empty_text(const std::string& t);
  // Small text at the top right.
  void set_note(const std::string& t);
  void set_focused(bool f);
  // Arrows and h (library). False when not used, also for Up on the first row.
  bool handle_key(const KeyEvent& k);
  void tick();
  void redraw();
  std::function<void()> on_near_end;

 private:
  static constexpr int kCardW = 56, kCardH = 80, kGap = 6, kPerRow = 6;
  App& app_;
  int y_;
  lv_obj_t *title_, *info_, *note_, *empty_;
  std::vector<lv_obj_t*> names_;
  std::vector<std::unique_ptr<Card>> cards_;
  std::vector<media::Row> rows_;
  std::vector<int> cols_, first_;  // per row: selected and first visible column
  int row_ = 0;
  bool focused_ = true;
  uint32_t image_gen_ = 0;
};

// One line that ends with "..." when it is too long.
lv_obj_t* make_line(lv_obj_t* parent, const lv_font_t* font, uint32_t color, int x, int y, int w);

}  // namespace zerostream::ui
