// The list of signals with their values, and the box a value is typed in.
#pragma once

#include <string>
#include <vector>

#include "sim/engine.h"
#include "ui/widgets.h"

namespace fieldrack::ui {

class SignalTable {
 public:
  struct Row {
    std::string name, address, value;
    bool on_off = false;    // BOOL: a switch or a lamp
    bool on = false;
    bool input = false;     // the value can be typed here
    bool moving = false;    // changes by itself
    bool dim = false;       // not current
  };
  static constexpr int kRowH = 19;

  SignalTable(lv_obj_t* parent, const Fonts& f, int y, int h);
  void set_rows(std::vector<Row> rows);
  void set_empty_text(const std::string& t);
  void set_visible(bool v);
  int size() const { return static_cast<int>(rows_.size()); }
  int selected() const { return sel_; }
  void select(int i);
  bool handle_key(const KeyEvent& k);

 private:
  struct Slot {
    lv_obj_t *box, *mark, *name, *address, *field, *value, *pill, *knob;
  };
  void redraw();
  const Fonts& f_;
  lv_obj_t *root_, *bar_, *empty_;
  std::vector<Slot> slots_;
  std::vector<Row> rows_;
  int sel_ = 0, top_ = 0, h_;
};

// Shown over the table while a value is typed.
class ValueBox {
 public:
  ValueBox(lv_obj_t* parent, const Fonts& f);
  void open(const sim::Signal& s, const std::string& address, const std::string& now, char first);
  void close();
  bool is_open() const { return open_; }
  // Letters and Backspace.
  void handle_key(const KeyEvent& k);
  // The typed value; false with a message in the box when it doesn't fit.
  bool take(double& v);
  void fail(const std::string& why);

 private:
  void redraw();
  lv_obj_t *box_, *name_, *type_, *field_, *text_, *unit_, *hint_;
  sim::Signal signal_;
  std::string typed_, limits_;
  bool open_ = false, preset_ = false;
};

// A value the way it is typed: all digits, no unit.
std::string edit_text(const sim::Signal& s, double v);

}  // namespace fieldrack::ui
