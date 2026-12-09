// AdGuard Home (/control/... with HTTP basic auth).
#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

class AdGuard : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    json stats, status;
    std::string err;
    if (!parse_json(http.request(authed("GET", "/control/stats")), stats, err)) return error_state(err);
    if (!parse_json(http.request(authed("GET", "/control/status")), status, err)) return error_state(err);

    const double total = stats.value("num_dns_queries", 0.0);
    const double blocked = stats.value("num_blocked_filtering", 0.0) + stats.value("num_replaced_safebrowsing", 0.0) +
                           stats.value("num_replaced_parental", 0.0);
    const double pct = total > 0 ? blocked * 100.0 / total : 0.0;
    const double avg_ms = stats.value("avg_processing_time", 0.0) * 1000.0;
    protection_ = status.value("protection_enabled", false);

    WidgetState s;
    s.health = !status.value("running", true) ? Health::Down : protection_ ? Health::Ok : Health::Warn;
    s.value = fmt::percent(pct);
    s.caption = protection_ ? fmt::count(blocked) + " of " + fmt::count(total) + " blocked" : "Protection off";
    s.metric = pct;
    s.lines = {
        {protection_ ? Health::Ok : Health::Warn, "Protection", protection_ ? "enabled" : "disabled"},
        {Health::Unknown, "Queries", fmt::count(total)},
        {Health::Unknown, "Blocked", fmt::count(blocked) + " (" + fmt::percent(pct) + ")"},
        {Health::Unknown, "Avg. response", fmt::ms(avg_ms)},
        {Health::Unknown, "Version", status.value("version", std::string("-"))},
    };
    return s;
  }

  std::vector<Action> actions(const WidgetState& s) const override {
    if (!s.error.empty()) return {};
    if (protection_) return {{'p', "Pause protection 5 min", true}, {'o', "Pause protection 1 h", true}};
    return {{'e', "Enable protection", false}};
  }

  std::string run_action(Http& http, char key) override {
    if (key != 'e' && key != 'p' && key != 'o') return "Not supported";
    const bool enable = key == 'e';
    HttpRequest r = authed("POST", "/control/protection");
    r.headers.push_back({"Content-Type", "application/json"});
    json body = {{"enabled", enable}};
    if (!enable) body["duration"] = (key == 'o' ? 3600 : 300) * 1000;
    r.body = body.dump();
    HttpResponse resp = http.request(r);
    if (!resp.ok()) return describe_failure(resp);
    return enable ? "Protection enabled" : "Protection paused";
  }

 private:
  HttpRequest authed(const std::string& method, const std::string& path) const {
    HttpRequest r = req(method, path);
    r.basic_user = cfg_.str("username");
    r.basic_pass = cfg_.str("password");
    return r;
  }

  bool protection_ = true;
};

}  // namespace

std::unique_ptr<Widget> make_adguard(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty()) {
    error = "adguard needs \"url\"";
    return nullptr;
  }
  return std::make_unique<AdGuard>(cfg);
}

}  // namespace labdash::widgets
