#pragma once

#include <string>
#include <vector>

#include "core/widget.h"

namespace labdash {

struct AppConfig {
  std::string title = "Homelab";
  int refresh_s = 30;          // default poll interval for every widget
  std::string layout = "grid"; // "grid" (2x3 tiles) or "list" (one row per widget)
  bool dark = true;
  std::vector<WidgetConfig> widgets;
  std::vector<std::string> problems;  // widgets that were skipped and why
  std::string path;                   // where it was read from
};

// Parses the JSON text (comments allowed). Returns false and sets error when the file is not usable.
bool parse_config(const std::string& text, AppConfig& out, std::string& error);

// $LABDASH_CONFIG, then ~/.config/labdash/config.json, then /etc/labdash/config.json.
std::vector<std::string> config_search_paths();

// Reads the first config file that exists. Returns false with error "not found" when none does.
bool load_config(AppConfig& out, std::string& error);

}  // namespace labdash
