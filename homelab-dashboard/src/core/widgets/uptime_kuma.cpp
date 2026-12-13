// Uptime Kuma, through a public status page (no login needed): "url" + "slug".
#include <algorithm>

#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

class UptimeKuma : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    const std::string slug = cfg_.str("slug", "default");
    json page, beats;
    std::string err;
    if (!parse_json(http.request(req("GET", "/api/status-page/" + slug)), page, err)) return error_state(err);
    if (!parse_json(http.request(req("GET", "/api/status-page/heartbeat/" + slug)), beats, err)) return error_state(err);

    const json hb = beats.value("heartbeatList", json::object());
    const json up = beats.value("uptimeList", json::object());
    int n_up = 0, n_down = 0, n_pending = 0, n_maint = 0, n = 0;
    double ping_sum = 0;
    int ping_n = 0;
    WidgetState s;
    std::vector<Line> down_lines, other_lines;

    for (const json& group : page.value("publicGroupList", json::array())) {
      for (const json& m : group.value("monitorList", json::array())) {
        const std::string id = std::to_string(m.value("id", 0));
        const std::string name = m.value("name", std::string("monitor ") + id);
        ++n;
        int status = -1;
        double ping = -1;
        std::string msg;
        auto it = hb.find(id);
        if (it != hb.end() && it->is_array() && !it->empty()) {
          const json& last = it->back();
          status = last.value("status", -1);
          if (last.contains("ping") && last["ping"].is_number()) ping = last["ping"].get<double>();
          msg = last.value("msg", std::string());
        }
        double uptime = -1;
        auto u = up.find(id + "_24");
        if (u != up.end() && u->is_number()) uptime = u->get<double>() * 100.0;

        Line line;
        line.label = name;
        switch (status) {
          case 1: line.health = Health::Ok; ++n_up; break;
          case 0: line.health = Health::Down; ++n_down; break;
          case 2: line.health = Health::Warn; ++n_pending; break;
          case 3: line.health = Health::Unknown; ++n_maint; break;
          default: line.health = Health::Unknown; break;
        }
        if (status == 0) {
          line.value = msg.empty() ? "down" : msg;
        } else {
          if (ping >= 0) {
            line.value = fmt::ms(ping);
            ping_sum += ping;
            ++ping_n;
          }
          if (uptime >= 0) line.value += (line.value.empty() ? "" : " · ") + fmt::percent(uptime, uptime >= 99.95 ? 0 : 1);
          if (status == 3) line.value = "maintenance";
        }
        (line.health == Health::Down ? down_lines : other_lines).push_back(line);
      }
    }
    // Down monitors first.
    s.lines = down_lines;
    s.lines.insert(s.lines.end(), other_lines.begin(), other_lines.end());

    s.value = std::to_string(n_up) + "/" + std::to_string(n) + " up";
    if (n_down) {
      s.health = Health::Down;
      s.caption = std::to_string(n_down) + " down: " + down_lines.front().label;
    } else if (n_pending) {
      s.health = Health::Warn;
      s.caption = std::to_string(n_pending) + " pending";
    } else {
      s.health = n ? Health::Ok : Health::Unknown;
      s.caption = ping_n ? "avg " + fmt::ms(ping_sum / ping_n) : "all good";
      if (n_maint) s.caption += " · " + std::to_string(n_maint) + " maint.";
    }
    if (ping_n) s.metric = ping_sum / ping_n;
    return s;
  }
};

}  // namespace

std::unique_ptr<Widget> make_uptime_kuma(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty()) {
    error = "uptime_kuma needs \"url\" and \"slug\"";
    return nullptr;
  }
  return std::make_unique<UptimeKuma>(cfg);
}

}  // namespace labdash::widgets
