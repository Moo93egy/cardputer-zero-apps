// Unit tests for the core: formatting, config, and every widget against the sample answers in
// assets/demo (the same data the demo mode shows).
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

#include "core/config.h"
#include "core/format.h"
#include "core/http.h"
#include "core/widget.h"

using namespace labdash;

static int g_failed = 0, g_passed = 0;

#define CHECK(cond)                                                      \
  do {                                                                   \
    if (cond) {                                                          \
      ++g_passed;                                                        \
    } else {                                                             \
      ++g_failed;                                                        \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                    \
  } while (0)

#define CHECK_EQ(a, b)                                                                     \
  do {                                                                                     \
    const auto _a = (a);                                                                   \
    const auto _b = (b);                                                                   \
    if (_a == _b) {                                                                        \
      ++g_passed;                                                                          \
    } else {                                                                               \
      ++g_failed;                                                                          \
      std::ostringstream _ss;                                                              \
      _ss << _a << " != " << _b;                                                           \
      std::fprintf(stderr, "%s:%d: %s == %s: %s\n", __FILE__, __LINE__, #a, #b, _ss.str().c_str()); \
    }                                                                                      \
  } while (0)

// Answers from a map instead of the network; records the requests.
class MapHttp : public Http {
 public:
  std::map<std::string, HttpResponse> answers;  // "METHOD url"
  std::vector<HttpRequest> seen;
  HttpResponse request(const HttpRequest& r) override {
    seen.push_back(r);
    auto it = answers.find(r.method + " " + r.url);
    if (it != answers.end()) return it->second;
    HttpResponse resp;
    resp.status = 404;
    return resp;
  }
};

static HttpResponse ok(const std::string& body) {
  HttpResponse r;
  r.status = 200;
  r.body = body;
  return r;
}

static AppConfig demo_config() {
  std::ifstream in(std::string(LABDASH_DEMO_DIR) + "/config.json");
  std::stringstream ss;
  ss << in.rdbuf();
  AppConfig cfg;
  std::string err;
  if (!parse_config(ss.str(), cfg, err)) std::fprintf(stderr, "demo config: %s\n", err.c_str());
  return cfg;
}

static WidgetState fetch_demo(const std::string& name, std::unique_ptr<Widget>* keep = nullptr) {
  for (const WidgetConfig& wc : demo_config().widgets) {
    if (wc.name != name) continue;
    std::string err;
    auto w = make_widget(wc, err);
    if (!w) {
      std::fprintf(stderr, "make_widget %s: %s\n", name.c_str(), err.c_str());
      return error_state(err);
    }
    auto http = make_fixture_http(LABDASH_DEMO_DIR);
    WidgetState s = w->fetch(*http);
    if (keep) *keep = std::move(w);
    return s;
  }
  return error_state("no widget " + name);
}

static bool has_line(const WidgetState& s, const std::string& label, Health h) {
  for (const Line& l : s.lines)
    if (l.label == label && l.health == h) return true;
  return false;
}

static void test_format() {
  CHECK_EQ(fmt::count(950), "950");
  CHECK_EQ(fmt::count(1234), "1.2k");
  CHECK_EQ(fmt::count(48213), "48k");
  CHECK_EQ(fmt::count(1243871), "1.2M");
  CHECK_EQ(fmt::percent(20.19), "20.2%");
  CHECK_EQ(fmt::percent(99.5, 0), "100%");
  CHECK_EQ(fmt::bytes(512), "512 B");
  CHECK_EQ(fmt::bytes(3.1e9), "3.1 GB");
  CHECK_EQ(fmt::rate(11534336), "12 MB/s");
  CHECK_EQ(fmt::duration(45), "45s");
  CHECK_EQ(fmt::duration(432), "7m");
  CHECK_EQ(fmt::duration(3 * 3600 + 5 * 60), "3h 5m");
  CHECK_EQ(fmt::duration(1912345), "22d 3h");
  CHECK_EQ(fmt::ms(23.4), "23ms");
  CHECK_EQ(fmt::ms(1234), "1.2s");
  CHECK_EQ(fmt::ago(1), "now");
  CHECK_EQ(fmt::ago(75), "1m ago");

  const json j = json::parse(R"({"data":{"items":[{"name":"a"},{"name":"b","v":2.50}]}})");
  CHECK_EQ(fmt::text(fmt::at_path(j, "data.items.1.name")), "b");
  CHECK_EQ(fmt::text(fmt::at_path(j, "data.items.1.v")), "2.5");
  CHECK(fmt::at_path(j, "data.items.5").is_null());
  CHECK(fmt::at_path(j, "data.nope.x").is_null());
}

static void test_http_helpers() {
  CHECK_EQ(join_url("http://a:1/", "/api"), "http://a:1/api");
  CHECK_EQ(join_url("http://a:1", "api"), "http://a:1/api");
  CHECK_EQ(join_url("http://a:1/x", "/api"), "http://a:1/x/api");
  CHECK_EQ(fixture_name_for_path("/api/v3/queue?page=1"), "api_v3_queue");
  CHECK_EQ(fixture_name_for_path("/"), "index");
  CHECK_EQ(url_encode("a b&c=d/é"), "a%20b%26c%3Dd%2F%C3%A9");
}

static void test_config() {
  AppConfig cfg;
  std::string err;
  const char* text = R"({
    // comments are allowed
    "title": "Lab", "refresh_seconds": 2, "layout": "list", "theme": "light",
    "widgets": [
      {"type": "tcp", "name": "SSH", "host": "10.0.0.2", "port": 22, "refresh_seconds": 60},
      {"name": "no type"},
      {"type": "http", "url": "http://x", "enabled": false}
    ]})";
  CHECK(parse_config(text, cfg, err));
  CHECK_EQ(cfg.title, "Lab");
  CHECK_EQ(cfg.refresh_s, 5);  // clamped
  CHECK_EQ(cfg.layout, "list");
  CHECK(!cfg.dark);
  CHECK_EQ(cfg.widgets.size(), 1u);
  CHECK_EQ(cfg.widgets[0].interval_s, 60);
  CHECK_EQ(cfg.widgets[0].num("port", 0), 22);
  CHECK_EQ(cfg.problems.size(), 1u);

  AppConfig bad;
  CHECK(!parse_config("{\"widgets\": [", bad, err));
  CHECK(!parse_config("{\"title\": \"x\"}", bad, err));

  // Unknown types and missing options are reported, not crashing.
  WidgetConfig wc;
  wc.type = "nope";
  CHECK(make_widget(wc, err) == nullptr);
  wc.type = "proxmox";
  wc.opts = json{{"url", "https://pve:8006"}};
  CHECK(make_widget(wc, err) == nullptr);
  CHECK(err.find("token_id") != std::string::npos);

  // The demo config loads every widget.
  const AppConfig demo = demo_config();
  CHECK_EQ(demo.widgets.size(), 12u);
  for (const WidgetConfig& w : demo.widgets) {
    std::string e;
    CHECK(make_widget(w, e) != nullptr);
  }
}

static void test_pihole() {
  std::unique_ptr<Widget> w;
  WidgetState s = fetch_demo("Pi-hole", &w);
  CHECK(s.error.empty());
  CHECK(s.health == Health::Ok);
  CHECK_EQ(s.value, "20.2%");
  CHECK_EQ(s.caption, "9.7k of 48k blocked");
  CHECK(has_line(s, "Blocking", Health::Ok));
  CHECK_EQ(w->actions(s).size(), 2u);

  // The session id from /api/auth goes into X-FTL-SID, and a 401 logs in again.
  MapHttp http;
  http.answers["POST http://p/api/auth"] = ok(R"({"session":{"valid":true,"sid":"S1"}})");
  HttpResponse unauthorized;
  unauthorized.status = 401;
  http.answers["GET http://p/api/stats/summary"] = unauthorized;
  WidgetConfig wc;
  wc.type = "pihole";
  wc.opts = json{{"url", "http://p"}, {"password", "pw"}};
  std::string err;
  auto p = make_widget(wc, err);
  WidgetState s2 = p->fetch(http);
  CHECK(s2.health == Health::Down);
  int auths = 0;
  bool sid_sent = false;
  for (const auto& r : http.seen) {
    if (r.url == "http://p/api/auth") ++auths;
    for (const auto& h : r.headers)
      if (h.first == "X-FTL-SID" && h.second == "S1") sid_sent = true;
  }
  CHECK_EQ(auths, 2);
  CHECK(sid_sent);

  // Wrong password.
  MapHttp bad;
  bad.answers["POST http://p/api/auth"] = ok(R"({"session":{"valid":false,"message":"password incorrect"}})");
  auto p2 = make_widget(wc, err);
  WidgetState s3 = p2->fetch(bad);
  CHECK(s3.health == Health::Down);
  CHECK(s3.error.find("password incorrect") != std::string::npos);

  // v5 API
  MapHttp v5;
  v5.answers["GET http://p/admin/api.php?summaryRaw&auth=tok"] =
      ok(R"({"domains_being_blocked":100,"dns_queries_today":2000,"ads_blocked_today":500,"ads_percentage_today":25.0,"unique_clients":4,"status":"disabled"})");
  wc.opts = json{{"url", "http://p"}, {"password", "tok"}, {"api_version", 5}};
  auto p3 = make_widget(wc, err);
  WidgetState s4 = p3->fetch(v5);
  CHECK(s4.health == Health::Warn);
  CHECK_EQ(s4.value, "25.0%");
  CHECK_EQ(p3->actions(s4).size(), 1u);
}

static void test_uptime_kuma() {
  WidgetState s = fetch_demo("Uptime Kuma");
  CHECK(s.error.empty());
  CHECK(s.health == Health::Down);
  CHECK_EQ(s.value, "7/8 up");
  CHECK_EQ(s.caption, "1 down: Immich");
  CHECK(!s.lines.empty() && s.lines[0].label == "Immich");
  CHECK(has_line(s, "Router", Health::Ok));
}

static void test_proxmox() {
  WidgetState s = fetch_demo("Proxmox");
  CHECK(s.error.empty());
  CHECK(s.health == Health::Warn);  // pve2 local storage is above 90%
  CHECK_EQ(s.caption, "4/5 guests · RAM 62%");
  CHECK(has_line(s, "pve1", Health::Ok));
  CHECK(has_line(s, "102 win11", Health::Unknown));
  bool has_template = false;
  for (const Line& l : s.lines) has_template |= l.label.find("tmpl") != std::string::npos;
  CHECK(!has_template);
}

static void test_docker() {
  WidgetState s = fetch_demo("Docker (nas)");
  CHECK(s.error.empty());
  CHECK(s.health == Health::Warn);
  CHECK_EQ(s.value, "10/11 running");
  CHECK_EQ(s.caption, "1 unhealthy");
  CHECK(!s.lines.empty() && s.lines[0].label == "immich-server");
  CHECK(has_line(s, "watchtower", Health::Unknown));  // exited (0) is not a failure

  // Unix socket URLs go through CURLOPT_UNIX_SOCKET_PATH.
  MapHttp http;
  http.answers["GET http://localhost/containers/json?all=1"] =
      ok(R"([{"Names":["/web"],"State":"exited","Status":"Exited (137) 1 minute ago"}])");
  WidgetConfig wc;
  wc.type = "docker";
  wc.opts = json{{"url", "unix:///var/run/docker.sock"}};
  std::string err;
  auto d = make_widget(wc, err);
  WidgetState s2 = d->fetch(http);
  CHECK_EQ(http.seen.at(0).unix_socket, "/var/run/docker.sock");
  CHECK(s2.health == Health::Down);
  CHECK_EQ(s2.caption, "1 failed: web");
}

static void test_arr() {
  WidgetState s = fetch_demo("Sonarr");
  CHECK(s.error.empty());
  CHECK_EQ(s.value, "3 in queue");
  CHECK(s.health == Health::Ok);
  CHECK(s.caption.find("left") != std::string::npos);
  CHECK(s.caption.find("1 warn") != std::string::npos);
  CHECK(has_line(s, "IndexerSearchCheck", Health::Warn));

  WidgetState r = fetch_demo("Radarr");
  CHECK_EQ(r.value, "idle");

  WidgetState p = fetch_demo("Prowlarr");
  CHECK_EQ(p.value, "3/4 indexers");
  CHECK(p.health == Health::Warn);
  CHECK(has_line(p, "NZBgeek", Health::Warn));
}

static void test_qbittorrent() {
  WidgetState s = fetch_demo("qBittorrent");
  CHECK(s.error.empty());
  CHECK(s.health == Health::Ok);
  CHECK(s.value.find("12 MB/s") != std::string::npos);
  CHECK(s.caption.find("4 active") != std::string::npos);
  CHECK_EQ(s.lines.size(), 6u);
}

static void test_others() {
  WidgetState j = fetch_demo("Jellyseerr");
  CHECK_EQ(j.value, "2 pending");
  CHECK(has_line(j, "Pending approval", Health::Warn));

  WidgetState h = fetch_demo("Home Assistant");
  CHECK(h.error.empty());
  CHECK_EQ(h.value, "1342.7 W");
  CHECK_EQ(h.lines.size(), 4u);
  CHECK_EQ(h.lines[1].value, "21.43 °C");
  CHECK_EQ(h.lines[3].value, "locked");

  WidgetState a = fetch_demo("AdGuard Home");
  CHECK(a.health == Health::Ok);
  CHECK_EQ(a.value, "13.9%");

  WidgetState n = fetch_demo("Nextcloud");
  CHECK(n.health == Health::Ok);
  CHECK_EQ(n.value, "31.0.4");

  // An unreachable service is Down with the transport error.
  MapHttp none;
  HttpResponse refused;
  refused.error = "Couldn't connect to server";
  none.answers["GET http://down"] = refused;
  WidgetConfig wc;
  wc.type = "http";
  wc.opts = json{{"url", "http://down"}};
  std::string err;
  auto w = make_widget(wc, err);
  WidgetState d = w->fetch(none);
  CHECK(d.health == Health::Down);
  CHECK_EQ(d.error, "Couldn't connect to server");

  // tcp check against a closed local port.
  wc.type = "tcp";
  wc.opts = json{{"host", "127.0.0.1"}, {"port", 1}, {"timeout_ms", 500}};
  auto t = make_widget(wc, err);
  CHECK(t->fetch(none).health == Health::Down);
}

int main() {
  test_format();
  test_http_helpers();
  test_config();
  test_pihole();
  test_uptime_kuma();
  test_proxmox();
  test_docker();
  test_arr();
  test_qbittorrent();
  test_others();
  std::printf("%d passed, %d failed\n", g_passed, g_failed);
  return g_failed ? 1 : 0;
}
