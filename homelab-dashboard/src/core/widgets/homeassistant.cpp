// Home Assistant. "token" is a long-lived access token.
// With "entities": ["sensor.power", {"id": "climate.living", "name": "Living room"}] it shows those.
// Without, it shows an overview of the whole home: open doors and windows, unlocked locks, updates,
// who is home, thermostats and lights that are on.
#include <algorithm>
#include <set>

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
    if (entities_.empty()) return overview(http);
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

  WidgetState overview(Http& http) {
    HttpRequest r = req("GET", "/api/states");
    r.headers.push_back({"Authorization", "Bearer " + cfg_.str("token")});
    r.timeout_ms = std::max<long>(r.timeout_ms, 15000);
    json all;
    std::string err;
    if (!parse_json(http.request(r), all, err)) return error_state(err);
    if (!all.is_array()) return error_state("Unexpected answer from /api/states");

    static const std::set<std::string> kOpenClasses = {"door", "window", "garage_door", "opening", "garage"};
    std::vector<Line> alerts, people, climate, lights;
    int lights_on = 0, open = 0, unlocked = 0, updates = 0, unavailable = 0;
    double first_temp = NAN;
    for (const json& e : all) {
      const std::string id = e.value("entity_id", std::string());
      const std::string state = e.value("state", std::string());
      const json attrs = e.value("attributes", json::object());
      const std::string name = attrs.value("friendly_name", id);
      const std::string domain = id.substr(0, id.find('.'));
      if (state == "unavailable") {
        ++unavailable;
        continue;
      }
      if (domain == "light" && state == "on") {
        ++lights_on;
        std::string v = "on";
        if (attrs.contains("brightness") && attrs["brightness"].is_number()) {
          v += " · " + fmt::percent(attrs["brightness"].get<double>() * 100 / 255, 0);
        }
        lights.push_back({Health::Ok, name, v});
      } else if (domain == "binary_sensor" && state == "on" &&
                 kOpenClasses.count(attrs.value("device_class", std::string()))) {
        ++open;
        alerts.push_back({Health::Warn, name, "open"});
      } else if (domain == "cover" && attrs.value("device_class", std::string()) == "garage" && state == "open") {
        ++open;
        alerts.push_back({Health::Warn, name, "open"});
      } else if (domain == "lock" && (state == "unlocked" || state == "open" || state == "jammed")) {
        ++unlocked;
        alerts.push_back({state == "jammed" ? Health::Down : Health::Warn, name, state});
      } else if (domain == "update" && state == "on") {
        ++updates;
        alerts.push_back({Health::Warn, name, "update " + fmt::text(attrs.value("latest_version", json(""))) });
      } else if (domain == "alarm_control_panel") {
        alerts.push_back({state == "triggered" ? Health::Down : Health::Ok, name, state});
      } else if (domain == "person") {
        people.push_back({state == "home" ? Health::Ok : Health::Unknown, name, state == "not_home" ? "away" : state});
      } else if (domain == "climate") {
        std::string v;
        if (attrs.contains("current_temperature") && attrs["current_temperature"].is_number()) {
          const double t = attrs["current_temperature"].get<double>();
          if (std::isnan(first_temp)) first_temp = t;
          v = fmt::text(json(t)) + "\u00b0";
        }
        v += (v.empty() ? "" : " · ") + state;
        climate.push_back({state == "off" ? Health::Unknown : Health::Ok, name, v});
      }
    }
    WidgetState s;
    s.health = open || unlocked ? Health::Warn : Health::Ok;
    if (open || unlocked) {
      s.value = open && unlocked ? std::to_string(open + unlocked) + " open/unlocked"
                : open           ? std::to_string(open) + " open"
                                 : std::to_string(unlocked) + " unlocked";
    } else {
      s.value = std::to_string(lights_on) + (lights_on == 1 ? " light on" : " lights on");
    }
    s.caption = std::to_string(all.size()) + " entities";
    if (open || unlocked) s.caption = std::to_string(lights_on) + " lights on";
    if (!std::isnan(first_temp)) s.caption += " · " + fmt::text(json(first_temp)) + "\u00b0";
    if (updates) s.caption += " · " + std::to_string(updates) + " upd";
    s.metric = lights_on;
    s.lines = alerts;
    for (auto* v : {&people, &climate, &lights}) s.lines.insert(s.lines.end(), v->begin(), v->end());
    s.lines.push_back({unavailable ? Health::Warn : Health::Ok, "entities",
                       std::to_string(all.size()) + (unavailable ? " · " + std::to_string(unavailable) + " unavailable" : "")});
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
  if (cfg.str("url").empty() || cfg.str("token").empty()) {
    error = "homeassistant needs \"url\" and \"token\"";
    return nullptr;
  }
  return std::make_unique<HomeAssistant>(cfg, std::move(entities));
}

}  // namespace labdash::widgets
