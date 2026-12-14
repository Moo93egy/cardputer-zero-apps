#pragma once

#include <cctype>

#include "ui/app.h"

namespace proxzero::ui {

// A list loaded with one call, refreshed on R and after tasks end.
class ListScreen : public Screen {
 public:
  ListScreen(App& app, const std::string& title, const std::string& hint, int row_h = 19, bool mono = false)
      : Screen(app), header_(root_, app.fonts, title), list_(root_, app.fonts, 2, 20, 316, 150, row_h, mono) {
    header_.set_hint(hint);
    list_.set_empty_text("Loading...");
  }
  void on_show() override { load(); }
  void tick(uint32_t) override {
    if (app_.tasks->generation() != gen_) {
      gen_ = app_.tasks->generation();
      load();
    }
  }
  virtual void load() = 0;
  virtual void open(int) {}
  virtual bool key(char) { return false; }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) {
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Enter) {
      if (list_.size() > 0) open(list_.selected());
      return true;
    }
    if (k.key == Key::Char) {
      const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch)));
      if (c == 'r') {
        load();
        return true;
      }
      if (key(c)) return true;
    }
    return list_.handle_key(k);
  }

 protected:
  Header header_;
  ListView list_;
  int gen_ = 0;
};

}  // namespace proxzero::ui
