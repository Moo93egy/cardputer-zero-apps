// Hermes Agent (Nous Research): the gateway's health, its chat platforms, scheduled jobs and today's
// use, from its API server. "url": "http://hermes.lan:8642", "api_key": the API_SERVER_KEY.
#include <algorithm>
#include <ctime>

#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

class Hermes : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    json h, jobs, sessions;
    std::string err;
    if (!get(http, "/health/detailed", h, err)) return error_state(err);
    const int64_t now = std::time(nullptr);

    WidgetState s;
    s.health = Health::Ok;
    std::vector<Line> problems, fine;
    const auto add = [&](Health health, const std::string& label, const std::string& value) {
      s.health = worst(s.health, health == Health::Down ? Health::Warn : health);
      (health == Health::Ok || health == Health::Unknown ? fine : problems).push_back({health, label, value});
    };

    // Its own checks: config, database, disk, model, gateway...
    const json checks = fmt::at_path(h, "readiness.checks"), platforms = fmt::at_path(h, "platforms");
    for (const auto& [name, c] : checks.items()) {
      const std::string st = fmt::str(c, "status", "ok");
      if (st == "ok") continue;
      const std::string detail = fmt::str(c, "detail");
      add(st == "unavailable" ? Health::Down : Health::Warn, name, st + (detail.empty() ? "" : ": " + detail));
    }
    int connected = 0;
    for (const auto& [name, p] : platforms.items()) {
      const std::string st = fmt::str(p, "state", "?");
      const bool ok = st == "connected" || st == "running";
      const std::string why = fmt::str(p, "error_message");
      if (ok) ++connected;
      add(ok ? Health::Ok : st == "disabled" ? Health::Unknown : Health::Warn, name == "api_server" ? "API server" : name,
          st + (why.empty() ? "" : ": " + why));
    }

    int active_jobs = 0, failed = 0;
    int64_t next = 0;
    std::string next_name;
    if (get(http, "/api/jobs", jobs, err) && jobs.contains("jobs") && jobs["jobs"].is_array()) {
      for (const json& j : jobs["jobs"]) {
        const std::string name = fmt::str(j, "name", fmt::str(j, "id", "job"));
        const std::string last = fmt::str(j, "last_status");
        const int64_t at = fmt::parse_iso(fmt::str(j, "next_run_at"));
        ++active_jobs;
        if (at > now && (next == 0 || at < next)) next = at, next_name = name;
        if (last == "error" || last == "delivery_failed") {
          ++failed;
          const std::string why = fmt::str(j, last == "error" ? "last_error" : "last_delivery_error");
          add(Health::Warn, "job " + name, (last == "error" ? "failed" : "not delivered") + (why.empty() ? "" : ": " + why));
        } else {
          add(fmt::str(j, "state") == "paused" ? Health::Unknown : Health::Ok, "job " + name,
              at > now ? "in " + fmt::duration(at - now) : fmt::str(j, "state", "-"));
        }
      }
    }

    const int busy = static_cast<int>(fmt::num(h, "active_agents"));
    const json today = h.value("metrics_today", json::object());
    s.value = busy ? std::to_string(busy) + " working" : "ready";
    s.caption = std::to_string(connected) + " connected · " + std::to_string(active_jobs) + " jobs";
    if (failed) s.caption = std::to_string(failed) + " failed job" + (failed > 1 ? "s" : "");
    s.metric = busy;
    s.metric_label = "Active agents";
    if (busy) s.highlights.push_back({Health::Ok, std::to_string(busy) + (busy == 1 ? " agent working" : " agents working"), ""});
    if (next) s.highlights.push_back({Health::Ok, "next job", next_name + " in " + fmt::duration(next - now)});

    if (get(http, "/api/sessions?limit=5", sessions, err) && sessions.contains("data") && sessions["data"].is_array()) {
      for (const json& x : sessions["data"]) {
        std::string title = fmt::str(x, "title");
        if (title.empty()) title = fmt::str(x, "preview", "untitled");
        fine.push_back({Health::Ok, title, fmt::str(x, "source", "-") + " · " +
                                               std::to_string(static_cast<int>(fmt::num(x, "message_count"))) + " messages"});
      }
    }
    if (today.is_object() && fmt::num(today, "requests") > 0) {
      fine.push_back({Health::Ok, "API today", fmt::count(fmt::num(today, "requests")) + " requests · " +
                                                   fmt::count(fmt::num(today, "tokens")) + " tokens"});
    }
    fine.push_back({Health::Ok, "Hermes Agent", fmt::str(h, "version", "?")});
    s.lines = std::move(problems);
    s.lines.insert(s.lines.end(), fine.begin(), fine.end());
    return s;
  }

 private:
  bool get(Http& http, const std::string& path, json& out, std::string& err) {
    HttpRequest r = req("GET", path);
    r.headers.push_back({"Authorization", "Bearer " + cfg_.str("api_key")});
    return parse_json(http.request(r), out, err) && out.is_object();
  }
};

}  // namespace

std::unique_ptr<Widget> make_hermes(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty() || cfg.str("api_key").empty()) {
    error = "hermes needs \"url\" and \"api_key\" (API_SERVER_KEY)";
    return nullptr;
  }
  return std::make_unique<Hermes>(cfg);
}

}  // namespace labdash::widgets
