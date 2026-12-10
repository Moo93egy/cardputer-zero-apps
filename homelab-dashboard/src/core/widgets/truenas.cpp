// TrueNAS (25.04 and later): apps, pools and alerts over the JSON-RPC websocket API.
// "url": "https://nas.lan", "username": "truenas_admin", "api_key": "1-abc...".
// The connection stays open between polls, so TrueNAS logs one sign-in, not one per poll.
#include <algorithm>

#include "core/format.h"
#include "core/truenas_api.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

Health app_health(const std::string& state) {
  if (state == "RUNNING") return Health::Ok;
  if (state == "CRASHED") return Health::Down;
  if (state == "DEPLOYING" || state == "STOPPING") return Health::Warn;
  return Health::Unknown;  // STOPPED
}

std::string app_state_text(const std::string& state) {
  std::string s = state;
  for (size_t i = 1; i < s.size(); ++i) s[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
  return s;
}

class TrueNas : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    // A connection kept from the last poll may have been closed by the server meanwhile: then
    // sign in again once before showing an error.
    const bool reused = api_ && api_->connected();
    WidgetState s = poll(http);
    if (reused && !s.error.empty() && !api_->connected()) s = poll(http);
    return s;
  }

 private:
  WidgetState poll(Http& http) {
    std::string err;
    if (!api_ || !api_->connected()) {
      api_ = std::make_unique<TrueNasApi>(http.websocket());
      if (!api_->connect(base_url(), cfg_.flag("verify_tls", true), err)) return error_state(err);
      const auto login = api_->login_api_key(cfg_.str("username"), cfg_.str("api_key"), err);
      if (login != TrueNasApi::Login::Ok) {
        api_->close();
        return error_state(login == TrueNasApi::Login::NeedOtp ? "API key needs a 2FA code" : err);
      }
    }
    using json = nlohmann::json;
    json info, apps, pools, alerts;
    if (!api_->call("system.info", json::array(), info, err)) return fail(err);
    const json app_opts = json::array({json::array(), {{"select", {"name", "state", "upgrade_available", "human_version"}}}});
    const bool have_apps = api_->call("app.query", app_opts, apps, err);
    if (!have_apps && !api_->connected()) return fail(err);
    const json pool_opts = json::array({json::array(), {{"select", {"name", "status", "healthy", "size", "allocated"}}}});
    if (!api_->call("pool.query", pool_opts, pools, err) && !api_->connected()) return fail(err);
    if (!api_->call("alert.list", json::array(), alerts, err) && !api_->connected()) return fail(err);

    WidgetState s;
    s.health = Health::Ok;
    std::vector<Line> pool_lines, app_lines, alert_lines, sys_lines;

    // Pools first: a degraded pool is the thing to see.
    std::string first_pool;
    if (pools.is_array()) {
      for (const json& p : pools) {
        Line l;
        l.label = "pool " + p.value("name", std::string("?"));
        const std::string status = p.value("status", std::string("?"));
        const double size = p.value("size", 0.0), used = p.value("allocated", 0.0);
        const double pct = size > 0 ? used * 100 / size : 0;
        const bool healthy = p.value("healthy", status == "ONLINE");
        l.health = !healthy ? Health::Down : pct > 90 ? Health::Warn : Health::Ok;
        l.value = status + (size > 0 ? " · " + fmt::percent(pct, 0) + " of " + fmt::bytes(size) : "");
        s.health = worst(s.health, l.health == Health::Down ? Health::Warn : l.health);
        if (first_pool.empty()) {
          first_pool = p.value("name", std::string("?")) + " " + (healthy ? fmt::percent(pct, 0) : status);
          if (size > 0) s.metric = pct;
        }
        pool_lines.push_back(l);
      }
    }

    int running = 0, total = 0, updates = 0;
    if (apps.is_array()) {
      for (const json& a : apps) {
        ++total;
        const std::string state = a.value("state", std::string("?"));
        Line l;
        l.label = a.value("name", std::string("?"));
        l.health = app_health(state);
        if (state == "RUNNING") ++running;
        if (l.health == Health::Down) s.health = worst(s.health, Health::Warn);
        l.value = app_state_text(state);
        const std::string ver = a.value("human_version", std::string());
        if (!ver.empty()) l.value += " · " + ver;
        if (a.value("upgrade_available", false)) {
          ++updates;
          l.value += " · update";
        }
        app_lines.push_back(l);
      }
      std::sort(app_lines.begin(), app_lines.end(), [](const Line& x, const Line& y) {
        auto rank = [](Health h) { return h == Health::Down ? 0 : h == Health::Warn ? 1 : h == Health::Ok ? 2 : 3; };
        if (rank(x.health) != rank(y.health)) return rank(x.health) < rank(y.health);
        return x.label < y.label;
      });
    }

    int alert_n = 0;
    if (alerts.is_array()) {
      for (const json& a : alerts) {
        if (a.value("dismissed", false)) continue;
        const std::string level = a.value("level", std::string("INFO"));
        if (level == "INFO" || level == "NOTICE") continue;
        ++alert_n;
        Line l;
        l.health = level == "WARNING" ? Health::Warn : Health::Down;
        l.label = "alert";
        std::string text = a.value("formatted", a.value("text", std::string()));
        const auto nl = text.find('\n');
        if (nl != std::string::npos) text = text.substr(0, nl);
        l.value = text;
        s.health = worst(s.health, Health::Warn);
        alert_lines.push_back(l);
      }
    }

    if (info.is_object()) {
      sys_lines.push_back({Health::Ok, info.value("hostname", std::string("TrueNAS")), info.value("version", std::string())});
      std::string load;
      if (info.contains("loadavg") && info["loadavg"].is_array() && !info["loadavg"].empty()) {
        load = "load " + fmt::text(info["loadavg"][0]) + " · ";
      }
      sys_lines.push_back({Health::Ok, "uptime", load + fmt::duration(static_cast<int64_t>(info.value("uptime_seconds", 0.0)))});
    }

    s.value = have_apps ? std::to_string(running) + "/" + std::to_string(total) + " apps" : "online";
    s.caption = first_pool.empty() ? info.value("version", std::string()) : first_pool;
    if (updates) s.caption += " · " + std::to_string(updates) + " upd";
    if (alert_n) s.caption = std::to_string(alert_n) + " alert" + (alert_n > 1 ? "s" : "") + " · " + s.caption;
    s.lines = alert_lines;
    s.lines.insert(s.lines.end(), pool_lines.begin(), pool_lines.end());
    s.lines.insert(s.lines.end(), app_lines.begin(), app_lines.end());
    s.lines.insert(s.lines.end(), sys_lines.begin(), sys_lines.end());
    return s;
  }

  WidgetState fail(const std::string& err) {
    if (api_) api_->close();
    return error_state(err);
  }

  std::unique_ptr<TrueNasApi> api_;
};

}  // namespace

std::unique_ptr<Widget> make_truenas(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty() || cfg.str("api_key").empty()) {
    error = "truenas needs \"url\", \"api_key\" (and \"username\")";
    return nullptr;
  }
  return std::make_unique<TrueNas>(cfg);
}

}  // namespace labdash::widgets
