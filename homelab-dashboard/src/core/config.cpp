#include "core/config.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

#include "core/services.h"

namespace labdash {

bool parse_config(const std::string& text, AppConfig& out, std::string& error) {
  json j;
  try {
    j = json::parse(text, nullptr, true, /*ignore_comments=*/true);
  } catch (const json::parse_error& e) {
    error = std::string("JSON error: ") + e.what();
    return false;
  }
  if (!j.is_object()) {
    error = "The config must be a JSON object";
    return false;
  }
  out.title = j.value("title", out.title);
  out.refresh_s = j.value("refresh_seconds", out.refresh_s);
  if (out.refresh_s < 5) out.refresh_s = 5;
  out.layout = j.value("layout", out.layout);
  out.overview = j.value("start", std::string("overview")) != "tiles";
  out.dark = j.value("theme", std::string("dark")) != "light";

  if (!j.contains("widgets") || !j["widgets"].is_array()) {
    error = "The config needs a \"widgets\" list";
    return false;
  }
  int index = 0;
  for (const json& w : j["widgets"]) add_widget(out, w, ++index);
  return true;
}

void add_widget(AppConfig& out, const json& w, int index) {
  if (!w.is_object() || !w.contains("type") || !w["type"].is_string()) {
    out.problems.push_back("widget " + std::to_string(index) + ": missing \"type\"");
    return;
  }
  if (w.value("enabled", true) == false) return;
  WidgetConfig c;
  c.type = w["type"].get<std::string>();
  c.name = w.value("name", c.type);
  c.interval_s = w.value("refresh_seconds", out.refresh_s);
  if (c.interval_s < 5) c.interval_s = 5;
  c.opts = w;
  out.widgets.push_back(std::move(c));
}

std::vector<std::string> config_search_paths() {
  std::vector<std::string> paths;
  if (const char* env = std::getenv("LABDASH_CONFIG"); env && *env) paths.push_back(env);
  if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
    paths.push_back(std::string(xdg) + "/labdash/config.json");
  } else if (const char* home = std::getenv("HOME"); home && *home) {
    paths.push_back(std::string(home) + "/.config/labdash/config.json");
  }
  paths.push_back("/etc/labdash/config.json");
  return paths;
}

bool load_config(AppConfig& out, std::string& error) {
  bool found = false;
  for (const std::string& p : config_search_paths()) {
    std::ifstream in(p);
    if (!in) continue;
    std::stringstream ss;
    ss << in.rdbuf();
    out.path = p;
    if (!parse_config(ss.str(), out, error)) return false;
    found = true;
    break;
  }
  std::vector<json> services;
  std::string serr;
  if (!load_services(services_path(), services, serr)) {
    out.problems.push_back(serr);
  }
  for (const json& w : services) {
    add_widget(out, w, static_cast<int>(out.widgets.size()) + 1);
    ++out.services;
  }
  if (!found && services.empty()) {
    error = "not found";
    return false;
  }
  return true;
}

}  // namespace labdash
