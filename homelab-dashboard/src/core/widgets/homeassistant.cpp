// Home Assistant: the states of a list of entities. "token" is a long-lived access token.
// "entities": ["sensor.power", {"id": "climate.living", "name": "Living room"}]
#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

struct Entity {
  std::string id;
  std::string name;  // empty: use friendly_name
};

class HomeAssistant : public Widget {
 public:
  HomeAssistant(WidgetConfig cfg, std::vector<Entity> entities) : Widget(std::move(cfg)), entities_(std::move(entities)) {}

  WidgetState fetch(Http& http) override {
    WidgetState s;
    s.health = Health::Ok;
    int unavailable = 0;
    for (size_t i = 0; i < entities_.size(); ++i) {
      HttpRequest r = req("GET", "/api/states/" + entities_[i].id);
      r.headers.push_back({"Authorization", "Bearer " + cfg_.str("token")});
      json e;
      std::string err;
      HttpResponse resp = http.request(r);
      if (i == 0 && (resp.status == 0 || resp.status == 401 || resp.status == 403)) {
        return error_state(describe_failure(resp));
      }
      Line l;
      l.label = entities_[i].name;
      if (!parse_json(resp, e, err)) {
        if (l.label.empty()) l.label = entities_[i].id;
        l.health = Health::Warn;
        l.value = err;
        ++unavailable;
      } else {
        const json attrs = e.value("attributes", json::object());
        if (l.label.empty()) l.label = attrs.value("friendly_name", entities_[i].id);
        std::string state = e.value("state", std::string("?"));
        const std::string unit = attrs.value("unit_of_measurement", std::string());
        if (state == "unavailable" || state == "unknown") {
          l.health = Health::Warn;
          ++unavailable;
        } else {
          l.health = Health::Ok;
          // Trim long decimals: 21.456789 -> 21.5
          char* end = nullptr;
          const double v = std::strtod(state.c_str(), &end);
          if (end && *end == '\0' && end != state.c_str()) {
            state = fmt::text(json(v));
            if (i == 0) s.metric = v;
          }
        }
        l.value = state + (unit.empty() ? "" : " " + unit);
      }
      s.lines.push_back(l);
    }
    if (!s.lines.empty()) {
      s.value = s.lines[0].value;
      s.caption = s.lines[0].label;
      if (s.lines.size() > 1) s.caption += " · +" + std::to_string(s.lines.size() - 1) + " more";
    }
    if (unavailable) {
      s.health = Health::Warn;
      s.caption = std::to_string(unavailable) + " unavailable";
    }
    return s;
  }

 private:
  std::vector<Entity> entities_;
};

}  // namespace

std::unique_ptr<Widget> make_homeassistant(const WidgetConfig& cfg, std::string& error) {
  std::vector<Entity> entities;
  if (cfg.opts.contains("entities") && cfg.opts["entities"].is_array()) {
    for (const json& e : cfg.opts["entities"]) {
      if (e.is_string()) entities.push_back({e.get<std::string>(), ""});
      else if (e.is_object() && e.contains("id")) entities.push_back({e.value("id", std::string()), e.value("name", std::string())});
    }
  }
  if (cfg.str("url").empty() || cfg.str("token").empty() || entities.empty()) {
    error = "homeassistant needs \"url\", \"token\" and \"entities\"";
    return nullptr;
  }
  return std::make_unique<HomeAssistant>(cfg, std::move(entities));
}

}  // namespace labdash::widgets
