// Wazuh 4.x and 5.x. Agents come from the server API ("url": "https://wazuh.lan:55000", "username",
// "password"). Alerts and vulnerabilities are not in that API: they live in the Wazuh indexer
// ("indexer_url": "https://wazuh.lan:9200", "indexer_username", "indexer_password"), which is optional.
#include <algorithm>
#include <ctime>

#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

class Wazuh : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    json info, summary, agents;
    std::string err;
    if (!api(http, "/", info, err)) return error_state(err);
    if (!api(http, "/agents/summary/status", summary, err)) return error_state(err);
    if (!api(http, "/agents?limit=100&sort=name&select=id,name,status,os.name,lastKeepAlive", agents, err)) return error_state(err);
    const std::string version = fmt::str(info.value("data", json::object()), "api_version", "?");
    const bool v5 = std::atoi(version.c_str() + (version.rfind('v', 0) == 0 ? 1 : 0)) >= 5;

    WidgetState s;
    s.health = Health::Ok;
    std::vector<Line> gone, active;
    int up = 0, total = 0, lost = 0;
    // The manager of 4.x lists itself as agent 000: it is not an agent, so count without it.
    const json conn = fmt::at_path(summary, "data.connection");
    total = static_cast<int>(fmt::num(conn, "total"));
    up = static_cast<int>(fmt::num(conn, "active"));
    lost = static_cast<int>(fmt::num(conn, "disconnected"));
    const json items = fmt::at_path(agents, "data.affected_items");
    for (const json& a : items.is_array() ? items : json::array()) {
      if (fmt::str(a, "id") == "000") {
        --total;
        if (fmt::str(a, "status") == "active") --up;
        continue;
      }
      const std::string status = fmt::str(a, "status", "?");
      const std::string name = fmt::str(a, "name", "?");
      if (status == "active") {
        active.push_back({Health::Ok, name, fmt::str(a.value("os", json::object()), "name", "active")});
      } else {
        const int64_t seen = fmt::parse_iso(fmt::str(a, "lastKeepAlive"));
        const bool off = status == "disconnected";
        std::string text = status == "never_connected" ? "never connected" : status;
        if (seen > 0 && off) text = "agent silent for " + fmt::duration(std::time(nullptr) - seen);
        gone.push_back({off ? Health::Warn : Health::Unknown, name, text});
      }
    }
    if (lost) s.health = Health::Warn;
    s.value = std::to_string(up) + "/" + std::to_string(total) + " up";
    s.caption = "version " + version;
    s.highlights.push_back({Health::Ok, std::to_string(up) + "/" + std::to_string(total) + " agents active", ""});

    if (!cfg_.str("indexer_url").empty()) alerts(http, v5, s);

    s.lines.insert(s.lines.end(), gone.begin(), gone.end());
    s.lines.insert(s.lines.end(), active.begin(), active.end());
    s.lines.push_back({Health::Ok, "Wazuh server", version});
    return s;
  }

 private:
  // A GET on the server API. The sign-in gives a token for 15 minutes; a 401 means it is time for a new one.
  bool api(Http& http, const std::string& path, json& out, std::string& err) {
    for (int attempt = 0; attempt < 2; ++attempt) {
      if (jwt_.empty()) {
        HttpRequest a = req("POST", "/security/user/authenticate?raw=true");
        a.basic_user = cfg_.str("username");
        a.basic_pass = cfg_.str("password");
        const HttpResponse r = http.request(a);
        if (!r.ok()) {
          err = describe_failure(r);
          return false;
        }
        jwt_ = r.body;
        while (!jwt_.empty() && std::isspace(static_cast<unsigned char>(jwt_.back()))) jwt_.pop_back();
      }
      HttpRequest q = req("GET", path);
      q.headers.push_back({"Authorization", "Bearer " + jwt_});
      const HttpResponse r = http.request(q);
      if (r.status == 401 && attempt == 0) {
        jwt_.clear();
        continue;
      }
      return parse_json(r, out, err);
    }
    return false;
  }

  bool search(Http& http, const std::string& index, const json& body, json& out, std::string& err) {
    HttpRequest q = req("POST", "");
    q.url = join_url(cfg_.str("indexer_url"), "/" + index + "/_search?ignore_unavailable=true&allow_no_indices=true");
    q.basic_user = cfg_.str("indexer_username");
    q.basic_pass = cfg_.str("indexer_password");
    q.headers.push_back({"Content-Type", "application/json"});
    q.body = body.dump();
    return parse_json(http.request(q), out, err);
  }

  // The last 24 hours. Wazuh 4 has numbered rule levels (12 and up is high, 15 and up critical) in
  // wazuh-alerts-*; Wazuh 5 has named levels in wazuh-findings-v5-*.
  void alerts(Http& http, bool v5, WidgetState& s) {
    const std::string time = v5 ? "@timestamp" : "timestamp";
    const std::string rule = v5 ? "wazuh.rule.title" : "rule.description";
    const std::string level = v5 ? "wazuh.rule.level" : "rule.level";
    const std::string agent = v5 ? "wazuh.agent.name" : "agent.name";
    const json high = v5 ? json{{"terms", {{level, {"high", "critical"}}}}} : json{{"range", {{level, {{"gte", 12}}}}}};
    const json critical = v5 ? json{{"term", {{level, "critical"}}}} : json{{"range", {{level, {{"gte", 15}}}}}};
    const json body = {
        {"size", 0},
        {"track_total_hits", true},
        {"query", {{"range", {{time, {{"gte", "now-24h"}, {"lte", "now"}}}}}}},
        {"aggs",
         {{"hours",
           {{"date_histogram", {{"field", time}, {"fixed_interval", "30m"}, {"min_doc_count", 0},
                                {"extended_bounds", {{"min", "now-24h"}, {"max", "now"}}}}}}},
          {"high",
           {{"filter", high},
            {"aggs",
             {{"rules",
               {{"terms", {{"field", rule}, {"size", 6}}},
                {"aggs", {{"last", {{"max", {{"field", time}}}}},
                          {"critical", {{"filter", critical}}},
                          {"agents", {{"terms", {{"field", agent}, {"size", 1}}}}}}}}}}}}}}}};
    json j;
    std::string err;
    if (!search(http, v5 ? "wazuh-findings-v5-*" : "wazuh-alerts-*", body, j, err)) {
      s.health = worst(s.health, Health::Warn);
      s.lines.push_back({Health::Warn, "indexer", err});
      return;
    }
    const long long total = static_cast<long long>(fmt::num(fmt::at_path(j, "hits.total"), "value"));
    const json agg = j.value("aggregations", json::object());
    const json high_agg = agg.value("high", json::object());
    const long long n_high = static_cast<long long>(fmt::num(high_agg, "doc_count"));
    const json rules = fmt::at_path(high_agg, "rules.buckets");
    for (const json& b : rules.is_array() ? rules : json::array()) {
      const bool crit = fmt::num(b.value("critical", json::object()), "doc_count") > 0;
      const json who = fmt::at_path(b, "agents.buckets.0.key");
      const int64_t last = static_cast<int64_t>(fmt::num(b.value("last", json::object()), "value") / 1000);
      std::string v = who.is_string() ? who.get<std::string>() : "";
      const long long n = static_cast<long long>(fmt::num(b, "doc_count"));
      if (n > 1) v += (v.empty() ? "" : " · ") + std::to_string(n) + "x";
      if (last > 0) v += (v.empty() ? "" : " · ") + fmt::ago(std::time(nullptr) - last);
      s.lines.push_back({crit ? Health::Down : Health::Warn, fmt::str(b, "key", "alert"), v});
    }
    if (n_high) s.health = worst(s.health, Health::Warn);
    s.lines.push_back({Health::Ok, "alerts in 24 h", fmt::count(static_cast<double>(total)) + (n_high ? " · " + std::to_string(n_high) + " high" : "")});
    s.caption = fmt::count(static_cast<double>(total)) + " alerts · " + std::to_string(n_high) + " high";
    s.highlights.push_back({Health::Ok, "alerts in 24 h", fmt::count(static_cast<double>(total))});

    const json hours = fmt::at_path(agg, "hours.buckets");
    if (hours.is_array() && hours.size() > 1) {
      Graph g{"Alerts per 30 min", "", "24 h", NAN, {}};
      for (const json& b : hours) g.points.push_back(fmt::num(b, "doc_count"));
      s.metric = g.points.back();
      s.metric_label = "Alerts";
      s.graphs.push_back(std::move(g));
    }

    // Open vulnerabilities. Nearly every machine has some, so they inform and do not alarm.
    if (std::time(nullptr) - vulns_at_ >= 600) {
      vulns_at_ = std::time(nullptr);
      const json q = {{"size", 0}, {"aggs", {{"severity", {{"terms", {{"field", "vulnerability.severity"}, {"size", 10}}}}}}}};
      if (search(http, "wazuh-states-vulnerabilities*", q, j, err)) {
        vulns_.clear();
        const json sev = fmt::at_path(j, "aggregations.severity.buckets");
        for (const char* name : {"Critical", "High", "Medium"}) {
          for (const json& b : sev.is_array() ? sev : json::array()) {
            if (fmt::str(b, "key") != name || fmt::num(b, "doc_count") <= 0) continue;
            std::string l = name;
            l[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(l[0])));
            vulns_ += (vulns_.empty() ? "" : " · ") + fmt::count(fmt::num(b, "doc_count")) + " " + l;
          }
        }
      }
    }
    if (!vulns_.empty()) s.lines.push_back({Health::Ok, "vulnerabilities", vulns_});
  }

  std::string jwt_, vulns_;
  int64_t vulns_at_ = 0;
};

}  // namespace

std::unique_ptr<Widget> make_wazuh(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty() || cfg.str("username").empty() || cfg.str("password").empty()) {
    error = "wazuh needs \"url\", \"username\" and \"password\"";
    return nullptr;
  }
  return std::make_unique<Wazuh>(cfg);
}

}  // namespace labdash::widgets
