#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "app/keys.h"
#include "core/config.h"
#include "core/poller.h"
#include "app/theme.h"
#include "app/wizard.h"
#include "lvgl.h"

namespace labdash::app {

Fonts load_fonts(const std::string& assets_dir);

// What the app shows when there is no dashboard to run.
struct SetupInfo {
  std::string problem;           // "not found" or the parse error
  std::vector<std::string> paths;  // where the config is looked for
  std::string example_path;
};

class Ui {
 public:
  // Dashboard mode.
  Ui(const Fonts& fonts, const AppConfig& cfg, Poller* poller, bool demo);
  // Setup mode (no usable config). Pressing D asks for the demo through wants_demo().
  Ui(const Fonts& fonts, SetupInfo setup);

  // Handles one key. Returns false when the app should quit.
  bool handle(const KeyEvent& key);
  // Called often; rebuilds the screen when something changed.
  void tick();

  bool wants_demo() const { return wants_demo_; }
  // Services were added, changed or deleted: the app should load the config again.
  bool wants_reload() const { return wants_reload_; }

  // Opens the Services screens (S on the dashboard, Enter on the first-run screen).
  void open_services(bool add);
  // For screenshots.
  void show_services(Wizard::View v, const std::string& type);

  // For screenshots and tests.
  enum class View { Overview, Dashboard, Detail, Graphs, Help, Setup };
  void show(View v, size_t selected = 0);

 private:
  void render();
  void render_header(lv_obj_t* parent);
  void render_overview(lv_obj_t* parent);
  void render_graphs(lv_obj_t* parent);
  void render_service_bar(lv_obj_t* parent, const Snapshot& s);
  // Draws points (NAN is a gap) scaled between lo and hi.
  void plot(lv_obj_t* parent, int x, int y, int w, int h, const std::vector<double>& points, double lo, double hi, lv_color_t color);
  void render_grid(lv_obj_t* parent);
  void render_list(lv_obj_t* parent);
  void render_detail(lv_obj_t* parent);
  void render_help(lv_obj_t* parent);
  void render_setup(lv_obj_t* parent);

  bool handle_overview(const KeyEvent& k);
  bool handle_graphs(const KeyEvent& k);
  void open_detail(size_t widget, size_t line);
  // The graphs of a service: its own history, else what LabDash saw since it started.
  std::vector<Graph> graphs_of(size_t widget) const;
  size_t overview_cells() const;
  size_t overview_cols() const { return snaps_.size() > 6 ? 4 : 3; }
  bool handle_dashboard(const KeyEvent& k);
  bool handle_detail(const KeyEvent& k);

  size_t per_page() const;
  size_t page() const { return per_page() ? selected_ / per_page() : 0; }
  size_t pages() const;

  lv_obj_t* label(lv_obj_t* parent, const std::string& text, const lv_font_t* font, lv_color_t color);
  lv_color_t health_color(Health h) const;

  Fonts fonts_;
  AppConfig cfg_;
  Poller* poller_ = nullptr;
  bool demo_ = false;
  SetupInfo setup_;
  bool wants_demo_ = false;
  bool wants_reload_ = false;
  std::unique_ptr<Wizard> wizard_;

  View view_ = View::Dashboard;
  bool list_layout_ = false;
  bool dark_ = true;
  size_t selected_ = 0;
  size_t over_sel_ = 0;     // on the overview: the cells first, then the rows
  size_t graph_row_ = 0;
  View home_ = View::Overview;  // where Esc leads from a service
  std::vector<OverviewRow> rows_;
  size_t detail_row_ = 0;
  char confirm_key_ = 0;
  uint32_t confirm_until_ = 0;
  std::vector<Snapshot> snaps_;  // copy of every widget, refreshed when the poller changes

  bool dirty_ = true;
  uint64_t seen_version_ = 0;
  int64_t last_second_ = 0;
};

}  // namespace labdash::app
