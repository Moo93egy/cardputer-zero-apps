#pragma once

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/http.h"

namespace labdash {

using json = nlohmann::json;

enum class Health { Unknown, Ok, Warn, Down };

// The worse of two health values (Down > Warn > Ok > Unknown).
Health worst(Health a, Health b);
const char* health_name(Health h);

// One row of the detail screen.
struct Line {
  Health health = Health::Unknown;
  std::string label;
  std::string value;
};

// A line over time on the graph screen. Points are evenly spaced, oldest first; NAN is a gap.
struct Graph {
  std::string label;  // "pve1 CPU"
  std::string unit;   // "%", "W"; put after the numbers
  std::string span;   // "24 h", the time from the first point to the last
  double top = NAN;   // fixed top of the scale (100 for percentages); NAN scales to the data
  std::vector<double> points;
};

// What a widget shows. Filled by Widget::fetch.
struct WidgetState {
  Health health = Health::Unknown;
  std::string value;    // the big text on the tile, e.g. "23.4%"
  std::string caption;  // the small text under it, e.g. "4.1k of 33k blocked"
  std::string error;    // set when the service could not be read
  std::vector<Line> lines;
  std::vector<Line> highlights;  // good news for the lab overview ("2 streams", "RAM 62%")
  std::vector<Graph> graphs;     // history the service keeps itself
  double metric = NAN;  // one number per poll for the history graph (optional)
  std::string metric_label;  // what metric counts, for its graph ("Streams")
};

// A key the user can press on the detail screen, e.g. 'p' to pause Pi-hole blocking.
struct Action {
  char key = 0;
  std::string label;
  bool confirm = false;  // the key must be pressed twice
};

struct WidgetConfig {
  std::string type;
  std::string name;
  int interval_s = 30;
  json opts;  // the whole JSON object of the widget

  std::string str(const char* key, const std::string& def = "") const;
  int num(const char* key, int def) const;
  bool flag(const char* key, bool def) const;
};

class Widget {
 public:
  explicit Widget(WidgetConfig cfg) : cfg_(std::move(cfg)) {}
  virtual ~Widget() = default;

  const WidgetConfig& config() const { return cfg_; }

  // Reads the service. Runs on the widget's own thread. Must not throw (the poller catches anyway).
  virtual WidgetState fetch(Http& http) = 0;

  // Keys offered on the detail screen for the last state.
  virtual std::vector<Action> actions(const WidgetState& /*state*/) const { return {}; }

  // Runs an action. Returns a short message for the status line.
  virtual std::string run_action(Http& /*http*/, char /*key*/) { return "Not supported"; }

 protected:
  // A request with the TLS and timeout settings of this widget.
  HttpRequest req(const std::string& method, const std::string& path) const;
  std::string base_url() const;

  WidgetConfig cfg_;
};

// Builds a widget for cfg.type. Returns nullptr and sets error for an unknown type or bad options.
std::unique_ptr<Widget> make_widget(const WidgetConfig& cfg, std::string& error);

// The widget types, for the help screen and the README.
std::vector<std::string> widget_types();

// Helpers shared by the widgets.
// How many points a graph has at most (the screen is 320 px wide).
constexpr size_t kGraphPoints = 144;
// Averages values into at most n evenly sized buckets. NAN values are skipped.
std::vector<double> downsample(const std::vector<double>& v, size_t n = kGraphPoints);
WidgetState error_state(const std::string& message);
std::string describe_failure(const HttpResponse& r);
// Parses the body as JSON. On failure sets error (with the HTTP status) and returns false.
bool parse_json(const HttpResponse& r, json& out, std::string& error);

}  // namespace labdash
