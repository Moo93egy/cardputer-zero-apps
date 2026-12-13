// Pi-hole. v6 (REST API, /api/...) by default; "api_version": 5 for the old /admin/api.php.
#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

class PiHole : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override { return v5() ? fetch_v5(http) : fetch_v6(http); }

  std::vector<Action> actions(const WidgetState& s) const override {
    if (!s.error.empty()) return {};
    if (blocking_) return {{'p', "Pause blocking 5 min", true}, {'o', "Pause blocking 1 h", true}};
    return {{'e', "Enable blocking", false}};
  }

  std::string run_action(Http& http, char key) override {
    const bool enable = key == 'e';
    const int seconds = key == 'o' ? 3600 : 300;
    if (key != 'e' && key != 'p' && key != 'o') return "Not supported";
    if (v5()) {
      const std::string q = enable ? "enable" : "disable=" + std::to_string(seconds);
      HttpResponse r = http.request(req("GET", "/admin/api.php?" + q + "&auth=" + url_encode(cfg_.str("password"))));
      return r.ok() ? (enable ? "Blocking enabled" : "Blocking paused") : describe_failure(r);
    }
    if (!ensure_session(http)) return last_error_;
    HttpRequest rq = authed("POST", "/api/dns/blocking");
    json body = {{"blocking", enable}};
    if (!enable) body["timer"] = seconds;
    rq.body = body.dump();
    HttpResponse r = http.request(rq);
    if (r.status == 401) {
      sid_.clear();
      if (!ensure_session(http)) return last_error_;
      rq = authed("POST", "/api/dns/blocking");
      rq.body = body.dump();
      r = http.request(rq);
    }
    if (!r.ok()) return describe_failure(r);
    return enable ? "Blocking enabled" : "Blocking paused for " + fmt::duration(seconds);
  }

 private:
  bool v5() const { return cfg_.num("api_version", 6) == 5; }

  HttpRequest authed(const std::string& method, const std::string& path) const {
    HttpRequest r = req(method, path);
    if (!sid_.empty()) r.headers.push_back({"X-FTL-SID", sid_});
    if (method != "GET") r.headers.push_back({"Content-Type", "application/json"});
    return r;
  }

  // Pi-hole v6 limits the number of sessions, so the session id is kept and reused.
  bool ensure_session(Http& http) {
    if (!sid_.empty() || no_auth_) return true;
    const std::string password = cfg_.str("password");
    HttpRequest r = req("POST", "/api/auth");
    r.headers.push_back({"Content-Type", "application/json"});
    r.body = json{{"password", password}}.dump();
    json j;
    if (!parse_json(http.request(r), j, last_error_)) return false;
    const json session = j.value("session", json::object());
    if (!session.value("valid", false)) {
      last_error_ = "Login failed: " + session.value("message", std::string("wrong password"));
      return false;
    }
    if (session.contains("sid") && session["sid"].is_string()) {
      sid_ = session["sid"].get<std::string>();
    } else {
      no_auth_ = true;  // Pi-hole without a password
    }
    return true;
  }

  json get_json(Http& http, const std::string& path, std::string& err) {
    HttpResponse r = http.request(authed("GET", path));
    if (r.status == 401) {
      sid_.clear();
      no_auth_ = false;
      if (!ensure_session(http)) {
        err = last_error_;
        return nullptr;
      }
      r = http.request(authed("GET", path));
    }
    json j;
    if (!parse_json(r, j, err)) return nullptr;
    return j;
  }

  WidgetState fetch_v6(Http& http) {
    if (!ensure_session(http)) return error_state(last_error_);
    std::string err;
    const json sum = get_json(http, "/api/stats/summary", err);
    if (sum.is_null()) return error_state(err);
    const json blk = get_json(http, "/api/dns/blocking", err);

    const json q = sum.value("queries", json::object());
    const double total = q.value("total", 0.0);
    const double blocked = q.value("blocked", 0.0);
    const double pct = q.value("percent_blocked", total > 0 ? blocked * 100.0 / total : 0.0);
    const double gravity = sum.value("gravity", json::object()).value("domains_being_blocked", 0.0);
    const double clients = sum.value("clients", json::object()).value("active", 0.0);
    std::string status = blk.is_object() ? blk.value("blocking", std::string("unknown")) : "unknown";
    blocking_ = status == "enabled";
    return build(total, blocked, pct, gravity, clients, status,
                 blk.is_object() && blk.contains("timer") && blk["timer"].is_number() ? blk["timer"].get<double>() : -1);
  }

  WidgetState fetch_v5(Http& http) {
    std::string path = "/admin/api.php?summaryRaw";
    const std::string token = cfg_.str("password");
    if (!token.empty()) path += "&auth=" + url_encode(token);
    json j;
    std::string err;
    if (!parse_json(http.request(req("GET", path)), j, err)) return error_state(err);
    if (!j.is_object() || !j.contains("dns_queries_today")) return error_state("Unexpected answer (API token?)");
    const std::string status = j.value("status", std::string("unknown"));
    blocking_ = status == "enabled";
    return build(j.value("dns_queries_today", 0.0), j.value("ads_blocked_today", 0.0),
                 j.value("ads_percentage_today", 0.0), j.value("domains_being_blocked", 0.0),
                 j.value("unique_clients", 0.0), status, -1);
  }

  WidgetState build(double total, double blocked, double pct, double gravity, double clients,
                    const std::string& status, double timer) {
    WidgetState s;
    s.health = status == "enabled" ? Health::Ok : Health::Warn;
    s.value = fmt::percent(pct);
    s.caption = fmt::count(blocked) + " of " + fmt::count(total) + " blocked";
    if (status != "enabled") s.caption = "Blocking " + status;
    s.metric = pct;
    std::string st = status;
    if (timer > 0) st += " (" + fmt::duration(static_cast<int64_t>(timer)) + " left)";
    s.lines = {
        {status == "enabled" ? Health::Ok : Health::Warn, "Blocking", st},
        {Health::Unknown, "Queries today", fmt::count(total)},
        {Health::Unknown, "Blocked", fmt::count(blocked) + " (" + fmt::percent(pct) + ")"},
        {Health::Unknown, "Blocklist", fmt::count(gravity) + " domains"},
        {Health::Unknown, "Active clients", fmt::count(clients)},
    };
    return s;
  }

  std::string sid_;
  bool no_auth_ = false;
  bool blocking_ = true;
  std::string last_error_;
};

}  // namespace

std::unique_ptr<Widget> make_pihole(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty()) {
    error = "pihole needs \"url\"";
    return nullptr;
  }
  return std::make_unique<PiHole>(cfg);
}

}  // namespace labdash::widgets
