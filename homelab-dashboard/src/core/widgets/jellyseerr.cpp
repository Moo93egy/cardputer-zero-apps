// Jellyseerr / Overseerr: request counts. "api_key" from Settings > General.
#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

class Jellyseerr : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    HttpRequest r = req("GET", "/api/v1/request/count");
    r.headers.push_back({"X-Api-Key", cfg_.str("api_key")});
    json c;
    std::string err;
    if (!parse_json(http.request(r), c, err)) return error_state(err);
    HttpRequest st = req("GET", "/api/v1/status");
    json status;
    parse_json(http.request(st), status, err);

    const int pending = c.value("pending", 0);
    WidgetState s;
    s.health = Health::Ok;
    s.value = std::to_string(pending) + " pending";
    s.caption = std::to_string(c.value("processing", 0)) + " processing · " + std::to_string(c.value("available", 0)) +
                " available";
    s.metric = pending;
    s.lines = {
        {pending ? Health::Warn : Health::Ok, "Pending approval", std::to_string(pending)},
        {Health::Unknown, "Approved", std::to_string(c.value("approved", 0))},
        {Health::Unknown, "Processing", std::to_string(c.value("processing", 0))},
        {Health::Unknown, "Available", std::to_string(c.value("available", 0))},
        {Health::Unknown, "Declined", std::to_string(c.value("declined", 0))},
        {Health::Unknown, "Movies / TV", std::to_string(c.value("movie", 0)) + " / " + std::to_string(c.value("tv", 0))},
    };
    if (status.is_object()) {
      const bool update = status.value("updateAvailable", false);
      s.lines.push_back({update ? Health::Warn : Health::Ok, "Version",
                         status.value("version", std::string("-")) + (update ? " (update available)" : "")});
    }
    return s;
  }
};

}  // namespace

std::unique_ptr<Widget> make_jellyseerr(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty() || cfg.str("api_key").empty()) {
    error = cfg.type + " needs \"url\" and \"api_key\"";
    return nullptr;
  }
  return std::make_unique<Jellyseerr>(cfg);
}

}  // namespace labdash::widgets
