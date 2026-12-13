// Sonarr, Radarr, Lidarr, Readarr (download queue + health) and Prowlarr (indexers + health).
#include <cstdlib>

#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

// "01:02:03" or "1.02:03:04" -> seconds. -1 when empty.
int64_t parse_timeleft(const std::string& s) {
  if (s.empty()) return -1;
  int64_t days = 0;
  std::string rest = s;
  const auto dot = rest.find('.');
  const auto colon = rest.find(':');
  if (dot != std::string::npos && (colon == std::string::npos || dot < colon)) {
    days = std::atoll(rest.substr(0, dot).c_str());
    rest = rest.substr(dot + 1);
  }
  int h = 0, m = 0, sec = 0;
  if (std::sscanf(rest.c_str(), "%d:%d:%d", &h, &m, &sec) < 2) return -1;
  return days * 86400 + h * 3600 + m * 60 + sec;
}

class Arr : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    const std::string api = api_prefix();
    std::string err;
    json health;
    if (!parse_json(http.request(authed(api + "/health")), health, err)) return error_state(err);

    WidgetState s;
    std::vector<Line> health_lines;
    int warnings = 0, errors = 0;
    for (const json& h : health.is_array() ? health : json::array()) {
      const std::string type = h.value("type", std::string());
      Line l;
      if (type == "error") {
        ++errors;
        l.health = Health::Down;
      } else if (type == "warning") {
        ++warnings;
        l.health = Health::Warn;
      } else {
        continue;
      }
      l.label = h.value("source", std::string("health"));
      l.value = h.value("message", std::string());
      health_lines.push_back(l);
    }

    if (cfg_.type == "prowlarr") {
      json indexers, status;
      if (!parse_json(http.request(authed(api + "/indexer")), indexers, err)) return error_state(err);
      parse_json(http.request(authed(api + "/indexerstatus")), status, err);
      int enabled = 0, failing = 0;
      for (const json& i : indexers.is_array() ? indexers : json::array()) {
        if (!i.value("enable", false)) continue;
        ++enabled;
        Line l;
        l.label = i.value("name", std::string("?"));
        l.health = Health::Ok;
        l.value = i.value("protocol", std::string());
        for (const json& st : status.is_array() ? status : json::array()) {
          if (st.value("indexerId", -1) == i.value("id", -2)) {
            l.health = Health::Warn;
            l.value = "failing, disabled until " + st.value("disabledTill", std::string("?")).substr(0, 16);
            ++failing;
          }
        }
        s.lines.push_back(l);
      }
      s.value = std::to_string(enabled - failing) + "/" + std::to_string(enabled) + " indexers";
      s.caption = failing ? std::to_string(failing) + " failing" : "all indexers ok";
      s.health = failing ? Health::Warn : Health::Ok;
      s.metric = enabled - failing;
    } else {
      json q;
      if (!parse_json(http.request(authed(api + "/queue?page=1&pageSize=20&sortKey=timeleft&sortDirection=ascending")), q,
                      err))
        return error_state(err);
      const json records = q.value("records", json::array());
      const int total = q.value("totalRecords", static_cast<int>(records.size()));
      double size = 0, left = 0;
      int64_t eta_max = 0;
      int stuck = 0;
      for (const json& r : records) {
        const double sz = r.value("size", 0.0), sl = r.value("sizeleft", 0.0);
        size += sz;
        left += sl;
        const int64_t t = parse_timeleft(r.value("timeleft", std::string()));
        if (t > eta_max) eta_max = t;
        Line l;
        l.label = r.value("title", std::string("?"));
        const std::string tstate = r.value("trackedDownloadState", std::string());
        const std::string tstatus = r.value("trackedDownloadStatus", std::string("ok"));
        const std::string status = r.value("status", std::string());
        const double pct = sz > 0 ? (sz - sl) * 100 / sz : 0;
        l.health = tstatus == "error" ? Health::Down : tstatus == "warning" ? Health::Warn : Health::Ok;
        if (l.health != Health::Ok) ++stuck;
        if (tstate == "importPending" || tstate == "importing") {
          l.value = "importing";
        } else if (status == "queued" || status == "paused" || status == "delay") {
          l.value = status;
        } else {
          l.value = fmt::percent(pct, 0) + (t >= 0 ? " · " + fmt::duration(t) : "");
        }
        s.lines.push_back(l);
      }
      s.value = total == 0 ? "idle" : std::to_string(total) + " in queue";
      if (total == 0) {
        s.caption = "nothing downloading";
      } else if (stuck) {
        s.caption = std::to_string(stuck) + " need attention";
      } else {
        s.caption = fmt::bytes(left) + " left" + (eta_max > 0 ? " · " + fmt::duration(eta_max) : "");
      }
      s.health = stuck ? Health::Warn : Health::Ok;
      s.metric = total;
    }

    if (errors) {
      s.health = worst(s.health, Health::Warn);
      s.caption = std::to_string(errors) + " health error(s)";
    } else if (warnings && s.health == Health::Ok) {
      s.caption += " · " + std::to_string(warnings) + " warn";
    }
    s.lines.insert(s.lines.begin(), health_lines.begin(), health_lines.end());
    return s;
  }

 private:
  std::string api_prefix() const {
    const std::string v = cfg_.str("api_version");
    if (!v.empty()) return "/api/" + v;
    return (cfg_.type == "sonarr" || cfg_.type == "radarr") ? "/api/v3" : "/api/v1";
  }

  HttpRequest authed(const std::string& path) const {
    HttpRequest r = req("GET", path);
    r.headers.push_back({"X-Api-Key", cfg_.str("api_key")});
    return r;
  }
};

}  // namespace

std::unique_ptr<Widget> make_arr(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty() || cfg.str("api_key").empty()) {
    error = cfg.type + " needs \"url\" and \"api_key\"";
    return nullptr;
  }
  return std::make_unique<Arr>(cfg);
}

}  // namespace labdash::widgets
