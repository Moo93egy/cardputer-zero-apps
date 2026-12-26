#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ui/app.h"

namespace fieldrack::ui {

// One row of a form.
struct Field {
  enum class Type { Text, Password, Choice, Toggle, Button, Note };
  std::string id;
  std::string label;
  Type type = Type::Text;
  std::string value;                 // Text, Password
  std::vector<std::string> options;  // Choice
  int choice = 0;
  bool on = false;                   // Toggle
  std::string on_text = LV_SYMBOL_OK "  Yes", off_text = LV_SYMBOL_CLOSE "  No";
  std::string hint;                  // shown in the status line while the row is selected
  std::function<bool()> visible;     // optional: hide the row when it returns false
  bool digits_only = false;
  bool preset = false;               // Text: the first letter typed replaces the value
  std::string submit;                // Text, Password: Enter presses this button (sign-in forms)
};

Field text_field(const std::string& id, const std::string& label, const std::string& value = "", const std::string& hint = "");
Field password_field(const std::string& id, const std::string& label, const std::string& hint = "");
Field choice_field(const std::string& id, const std::string& label, std::vector<std::string> options, int choice = 0,
                   const std::string& hint = "");
Field toggle_field(const std::string& id, const std::string& label, bool on, const std::string& hint = "");
Field button_field(const std::string& id, const std::string& label);
Field note_field(const std::string& text);

// A list of fields with a submit button. Up/Down (or Tab) move, Left/Right change a choice or a switch,
// typing edits text, Enter on a button submits (Enter in a text row moves on). Esc goes back.
class FormScreen : public Screen {
 public:
  using Submit = std::function<void(FormScreen&, const std::string& button)>;
  FormScreen(App& app, const std::string& title, std::vector<Field> fields, Submit on_submit);

  // Replaces the rows. For rows whose `visible` needs the finished form.
  void set_fields(std::vector<Field> fields, Submit on_submit);

  bool on_key(const KeyEvent& k) override;
  bool wants_text() const override { return true; }
  void on_show() override;

  std::string value(const std::string& id) const;
  int choice(const std::string& id) const;
  std::string choice_text(const std::string& id) const;
  bool on(const std::string& id) const;
  Field* field(const std::string& id);
  void set_status(const std::string& text, bool error = false);
  void set_busy(bool busy, const std::string& text = "");
  bool busy() const { return busy_; }
  void focus(const std::string& id);
  void redraw();
  Worker::Alive alive() const { return alive_; }
  std::function<void()> on_back;  // Esc; default: pop

 private:
  std::vector<int> visible_rows() const;
  void move(int delta);

  struct Row {
    lv_obj_t* box;
    lv_obj_t* label;
    lv_obj_t* value;
  };
  Header header_;
  KeyBar keys_;
  std::vector<Field> fields_;
  Submit on_submit_;
  std::vector<Row> rows_;
  lv_obj_t* status_;
  int sel_ = 0;  // index into fields_
  int top_ = 0;  // first visible row (index into visible_rows())
  bool busy_ = false;
};

std::unique_ptr<Screen> make_confirm_screen(App& app, const std::string& question, const std::string& detail,
                                            std::function<void()> yes, bool danger);
std::unique_ptr<Screen> make_picker_screen(App& app, const std::string& title, std::vector<std::string> options,
                                           std::function<void(int)> chosen, int selected);
std::unique_ptr<Screen> make_text_screen(App& app, const std::string& title, std::vector<std::string> lines, bool mono);

}  // namespace fieldrack::ui
