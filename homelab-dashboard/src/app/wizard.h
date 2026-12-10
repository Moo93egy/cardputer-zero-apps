#pragma once

// The Services screens: add Proxmox, Home Assistant or TrueNAS by signing in on the device, edit
// or delete what was added. Everything is saved to services.json (see core/services.h).
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "app/keys.h"
#include "app/theme.h"
#include "core/services.h"

namespace labdash::app {

class Wizard {
 public:
  // other_widgets: how many widgets come from config.json (shown as a note).
  Wizard(const Fonts& fonts, bool dark, int other_widgets, bool start_with_add);
  ~Wizard();

  void handle(const KeyEvent& key);
  // True when the screen must be drawn again (work finished, cursor blink).
  bool tick();
  void render(lv_obj_t* scr);

  bool closed() const { return closed_; }
  bool changed() const { return changed_; }

  // For screenshots.
  enum class View { List, Pick, Form, Working, Code, Result, Entities };
  void demo_view(View v, const std::string& type);

 private:
  struct Job;  // a sign-in running on its own thread

  void open_form(const std::string& type, int edit_index);
  void connect();
  void send_code();
  void finish_job();
  void save(const json& widget);
  void delete_selected();

  void handle_list(const KeyEvent& k);
  void handle_pick(const KeyEvent& k);
  void handle_form(const KeyEvent& k);
  void handle_code(const KeyEvent& k);
  void handle_result(const KeyEvent& k);
  void handle_entities(const KeyEvent& k);

  void render_list(lv_obj_t* scr);
  void render_pick(lv_obj_t* scr);
  void render_form(lv_obj_t* scr);
  void render_working(lv_obj_t* scr);
  void render_code(lv_obj_t* scr);
  void render_result(lv_obj_t* scr);
  void render_entities(lv_obj_t* scr);
  void header(lv_obj_t* scr, const std::string& title, const std::string& right = "");
  void footer(lv_obj_t* scr, const std::string& text, bool warn = false);
  lv_obj_t* label(lv_obj_t* parent, const std::string& text, const lv_font_t* font, lv_color_t color);
  // The end of text that fits in width, with "…" in front when cut.
  std::string tail_fit(const std::string& text, const lv_font_t* font, int width) const;

  std::vector<size_t> visible_fields() const;
  std::vector<size_t> filtered_entities() const;
  std::string kind_title(const std::string& type) const;

  Fonts fonts_;
  bool dark_;
  int other_widgets_;
  View view_ = View::List;
  bool closed_ = false, changed_ = false;

  std::vector<json> services_;
  std::string load_error_;
  size_t list_sel_ = 0;
  bool confirm_delete_ = false;
  std::string flash_;  // "Saved ..." on the list
  uint32_t flash_until_ = 0;

  size_t pick_sel_ = 0;

  // The form being filled.
  std::string type_;
  int edit_index_ = -1;  // -1: a new service
  std::vector<FormField> form_;
  size_t field_sel_ = 0;  // index into visible_fields(); == size() is the Connect button
  uint32_t last_typed_ = 0;

  std::shared_ptr<Job> job_;
  std::string code_;
  std::string code_prompt_;
  SetupResult result_;

  std::string filter_;
  std::vector<bool> picked_;
  size_t entity_sel_ = 0;

  uint32_t last_blink_ = 0;
  bool blink_ = true;
};

}  // namespace labdash::app
