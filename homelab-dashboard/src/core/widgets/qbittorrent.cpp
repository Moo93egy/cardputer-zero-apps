// qBittorrent Web API v2. "username"/"password" are optional (skip them when the WebUI bypasses
// auth for your network).
#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

class QBittorrent : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    std::string err;
    json info, torrents;
    HttpResponse r = get(http, "/api/v2/transfer/info", err);
    if (!err.empty()) return error_state(err);
    if (!parse_json(r, info, err)) return error_state(err);
    r = get(http, "/api/v2/torrents/info?filter=active&sort=dlspeed&reverse=true&limit=15", err);
    if (err.empty()) parse_json(r, torrents, err);
    r = get(http, "/api/v2/transfer/speedLimitsMode", err);
    alt_ = r.ok() && r.body.find('1') != std::string::npos;

    const double dl = info.value("dl_info_speed", 0.0), ul = info.value("up_info_speed", 0.0);
    const std::string conn = info.value("connection_status", std::string("unknown"));
    WidgetState s;
    s.health = conn == "connected" ? Health::Ok : conn == "firewalled" ? Health::Warn : Health::Down;
    s.value = "\xE2\x86\x93 " + fmt::rate(dl);  // down arrow
    const size_t active = torrents.is_array() ? torrents.size() : 0;
    s.caption = "\xE2\x86\x91 " + fmt::rate(ul) + " · " + std::to_string(active) + " active";
    if (conn != "connected") s.caption = "Connection " + conn;
    s.metric = dl;
    s.lines.push_back({s.health, "Connection", conn + (alt_ ? " · alt speed on" : "")});
    s.lines.push_back({Health::Unknown, "Session", "\xE2\x86\x93 " + fmt::bytes(info.value("dl_info_data", 0.0)) +
                                                       "  \xE2\x86\x91 " + fmt::bytes(info.value("up_info_data", 0.0))});
    for (const json& t : torrents.is_array() ? torrents : json::array()) {
      Line l;
      l.label = t.value("name", std::string("?"));
      const double p = t.value("progress", 0.0) * 100;
      const std::string state = t.value("state", std::string());
      l.health = state == "error" || state == "missingFiles" ? Health::Down : state == "stalledDL" ? Health::Warn : Health::Ok;
      if (p >= 100) {
        l.value = "\xE2\x86\x91 " + fmt::rate(t.value("upspeed", 0.0));
      } else {
        const int64_t eta = t.value("eta", -1LL);
        l.value = fmt::percent(p, 0) + " · " + fmt::rate(t.value("dlspeed", 0.0)) +
                  (eta >= 0 && eta < 8640000 ? " · " + fmt::duration(eta) : "");
      }
      s.lines.push_back(l);
    }
    return s;
  }

  std::vector<Action> actions(const WidgetState& s) const override {
    if (!s.error.empty()) return {};
    return {{'a', alt_ ? "Alt speed limits off" : "Alt speed limits on", false}};
  }

  std::string run_action(Http& http, char key) override {
    if (key != 'a') return "Not supported";
    std::string err;
    HttpResponse r = post(http, "/api/v2/transfer/toggleSpeedLimitsMode", "", err);
    if (!err.empty()) return err;
    if (!r.ok()) return describe_failure(r);
    alt_ = !alt_;
    return alt_ ? "Alt speed limits on" : "Alt speed limits off";
  }

 private:
  HttpRequest make(const std::string& method, const std::string& path) const {
    HttpRequest r = req(method, path);
    r.headers.push_back({"Referer", base_url()});  // qBittorrent checks the Referer/Origin
    return r;
  }

  bool login(Http& http, std::string& err) {
    if (cfg_.str("username").empty()) return true;
    HttpRequest r = make("POST", "/api/v2/auth/login");
    r.headers.push_back({"Content-Type", "application/x-www-form-urlencoded"});
    r.headers.push_back({"Accept", "text/plain"});
    r.body = "username=" + url_encode(cfg_.str("username")) + "&password=" + url_encode(cfg_.str("password"));
    HttpResponse resp = http.request(r);
    if (!resp.ok()) {
      err = describe_failure(resp);
      return false;
    }
    if (resp.body.find("Ok") == std::string::npos) {
      err = "Login failed";
      return false;
    }
    logged_in_ = true;
    return true;
  }

  HttpResponse send(Http& http, HttpRequest r, std::string& err) {
    err.clear();
    if (!logged_in_ && !login(http, err)) return {};
    HttpResponse resp = http.request(r);
    if (resp.status == 403 && !cfg_.str("username").empty()) {  // session expired
      logged_in_ = false;
      if (!login(http, err)) return {};
      resp = http.request(r);
    }
    return resp;
  }

  HttpResponse get(Http& http, const std::string& path, std::string& err) { return send(http, make("GET", path), err); }

  HttpResponse post(Http& http, const std::string& path, const std::string& body, std::string& err) {
    HttpRequest r = make("POST", path);
    r.headers.push_back({"Content-Type", "application/x-www-form-urlencoded"});
    r.body = body;
    return send(http, r, err);
  }

  bool logged_in_ = false;
  bool alt_ = false;
};

}  // namespace

std::unique_ptr<Widget> make_qbittorrent(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty()) {
    error = "qbittorrent needs \"url\"";
    return nullptr;
  }
  return std::make_unique<QBittorrent>(cfg);
}

}  // namespace labdash::widgets
