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
#include "core/poller.h"
#include "core/services.h"
#include "core/truenas_api.h"
#include "core/websocket.h"
#include "core/widget.h"

#include <sys/stat.h>
#include <cstdlib>
#include <deque>
#include <functional>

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
  CHECK_EQ(demo.widgets.size(), 17u);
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

  WidgetState h = fetch_demo("Energy");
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

// Answers with a function; records the requests.
class FnHttp : public Http {
 public:
  std::function<HttpResponse(const HttpRequest&)> fn;
  std::vector<HttpRequest> seen;
  HttpResponse request(const HttpRequest& r) override {
    seen.push_back(r);
    return fn(r);
  }
  bool saw(const std::string& method, const std::string& url_part, const std::string& body_part = "") const {
    for (const HttpRequest& r : seen)
      if (r.method == method && r.url.find(url_part) != std::string::npos && r.body.find(body_part) != std::string::npos)
        return true;
    return false;
  }
};

static HttpResponse status(long code, const std::string& body = "") {
  HttpResponse r;
  r.status = code;
  r.body = body;
  return r;
}

static void test_websocket_frames() {
  for (size_t n : {0u, 5u, 125u, 126u, 300u, 70000u}) {
    std::string payload(n, 'x');
    for (size_t i = 0; i < n; ++i) payload[i] = static_cast<char>('a' + i % 26);
    const std::string frame = ws::encode(ws::kText, payload, 0x12345678);
    ws::Frame f;
    CHECK_EQ(ws::decode(frame, f), static_cast<long>(frame.size()));
    CHECK(f.fin);
    CHECK_EQ(static_cast<int>(f.opcode), 1);
    CHECK(f.payload == payload);
    CHECK_EQ(ws::decode(frame.substr(0, frame.size() - 1), f), 0L);  // incomplete
  }
  // An unmasked server frame.
  const std::string server = std::string("\x81\x05", 2) + "hello";
  ws::Frame f;
  CHECK_EQ(ws::decode(server, f), 7L);
  CHECK_EQ(f.payload, "hello");

  ws::Url u;
  CHECK(ws::parse_url("wss://nas.lan/api/current", u));
  CHECK(u.tls);
  CHECK_EQ(u.port, 443);
  CHECK_EQ(u.path, "/api/current");
  CHECK(ws::parse_url("ws://10.0.0.5:8123/api/websocket", u));
  CHECK_EQ(u.host, "10.0.0.5");
  CHECK_EQ(u.port, 8123);
  CHECK_EQ(u.host_header, "10.0.0.5:8123");
  CHECK(ws::parse_url("https://[fd00::1]:444", u));
  CHECK_EQ(u.host, "fd00::1");
  CHECK_EQ(u.port, 444);
  CHECK(!ws::parse_url("ftp://x", u));

  CHECK_EQ(TrueNasApi::websocket_url("nas.lan"), "wss://nas.lan/api/current");
  CHECK_EQ(TrueNasApi::websocket_url("https://10.0.0.9/"), "wss://10.0.0.9/api/current");
  CHECK_EQ(TrueNasApi::websocket_url("http://10.0.0.9:81/ui/"), "ws://10.0.0.9:81/api/current");
  CHECK_EQ(TrueNasApi::websocket_url("https://nas/ui/dashboard"), "wss://nas/api/current");
  CHECK_EQ(TrueNasApi::websocket_url("https://proxy.lan/truenas/"), "wss://proxy.lan/truenas/api/current");
}

static void test_normalize_url() {
  CHECK_EQ(normalize_url("192.168.1.10", "https", 8006), "https://192.168.1.10:8006");
  CHECK_EQ(normalize_url(" pve.lan:9000 ", "https", 8006), "https://pve.lan:9000");
  CHECK_EQ(normalize_url("http://ha.lan/", "http", 8123), "http://ha.lan");
  CHECK_EQ(normalize_url("homeassistant.local", "http", 8123), "http://homeassistant.local:8123");
  CHECK_EQ(normalize_url("HTTPS://nas", "https", 0), "https://nas");
  CHECK_EQ(normalize_url("nas", "https", 0), "https://nas");
  CHECK_EQ(normalize_url("[fd00::2]", "https", 8006), "https://[fd00::2]:8006");
  CHECK_EQ(normalize_url("", "https", 8006), "");
}

static void test_new_widgets() {
  WidgetState t = fetch_demo("TrueNAS");
  CHECK(t.error.empty());
  CHECK_EQ(t.value, "4/6 apps");
  CHECK(t.health == Health::Warn);  // a crashed app and its alert
  CHECK_EQ(t.caption, "1 alert · tank 62% · 1 upd");
  CHECK(has_line(t, "minio", Health::Down));
  CHECK(has_line(t, "pool tank", Health::Ok));
  CHECK(has_line(t, "home-assistant", Health::Unknown));
  CHECK(has_line(t, "alert", Health::Warn));

  WidgetState h = fetch_demo("Home");
  CHECK(h.error.empty());
  CHECK_EQ(h.value, "1 open");
  CHECK(h.health == Health::Warn);
  CHECK(has_line(h, "Back door", Health::Warn));
  CHECK(!has_line(h, "Hall motion", Health::Warn));  // motion is not a door
  CHECK(has_line(h, "Sam", Health::Ok));
  CHECK(has_line(h, "Desk lamp", Health::Ok));
  CHECK(has_line(h, "Home Assistant Core Update", Health::Warn));
  CHECK(has_line(h, "entities", Health::Warn));  // one unavailable
  CHECK(h.caption.find("3 lights on") == 0);

  // A wrong key: TrueNAS answers AUTH_ERR.
  class Refuse : public WebSocket {
   public:
    std::deque<std::string> q;
    bool open(const std::string&, bool, long, std::string&) override { return open_ = true; }
    bool send_text(const std::string& t, std::string&) override {
      const json m = json::parse(t);
      q.push_back(json({{"jsonrpc", "2.0"}, {"id", m["id"]}, {"result", {{"response_type", "AUTH_ERR"}}}}).dump());
      return true;
    }
    bool recv_text(std::string& out, long, std::string& e) override {
      if (q.empty()) return e = "Timed out", false;
      out = q.front();
      q.pop_front();
      return true;
    }
    bool is_open() const override { return open_; }
    void close() override { open_ = false; }
    bool open_ = false;
  };
  class RefuseHttp : public Http {
   public:
    HttpResponse request(const HttpRequest&) override { return status(500); }
    std::unique_ptr<WebSocket> websocket() override { return std::make_unique<Refuse>(); }
  } refuse;
  WidgetConfig wc;
  wc.type = "truenas";
  wc.opts = json{{"url", "https://nas"}, {"username", "x"}, {"api_key", "1-bad"}};
  std::string err;
  auto w = make_widget(wc, err);
  const WidgetState bad = w->fetch(refuse);
  CHECK(bad.health == Health::Down);
  CHECK_EQ(bad.error, "Wrong user name, password or key");
}

static void test_services_store() {
  char tmpl[] = "/tmp/labdash-test-XXXXXX";
  const std::string dir = mkdtemp(tmpl);
  const std::string path = dir + "/sub/services.json";
  std::vector<json> in = {{{"type", "tcp"}, {"name", "SSH"}, {"host", "10.0.0.1"}, {"port", 22}}};
  std::string err;
  CHECK(save_services(path, in, err));
  struct stat st {};
  CHECK(stat(path.c_str(), &st) == 0);
  CHECK_EQ(st.st_mode & 0777, 0600u);
  std::vector<json> out;
  CHECK(load_services(path, out, err));
  CHECK_EQ(out.size(), 1u);
  CHECK_EQ(out[0].value("name", std::string()), "SSH");
  CHECK(load_services(dir + "/missing.json", out, err));
  CHECK(out.empty());

  // load_config: services.json alone is enough, and adds to config.json when both exist.
  setenv("XDG_CONFIG_HOME", (dir + "/xdg").c_str(), 1);
  setenv("LABDASH_SERVICES", path.c_str(), 1);
  unsetenv("LABDASH_CONFIG");
  AppConfig cfg;
  CHECK(load_config(cfg, err));
  CHECK_EQ(cfg.widgets.size(), 1u);
  CHECK_EQ(cfg.services, 1);
  CHECK(cfg.path.empty());
  {
    std::ofstream c(dir + "/config.json");
    c << R"({"title": "Lab", "widgets": [{"type": "http", "name": "Web", "url": "http://x"}]})";
  }
  setenv("LABDASH_CONFIG", (dir + "/config.json").c_str(), 1);
  AppConfig both;
  CHECK(load_config(both, err));
  CHECK_EQ(both.widgets.size(), 2u);
  CHECK_EQ(both.title, "Lab");
  CHECK_EQ(both.widgets[1].name, "SSH");
  setenv("LABDASH_SERVICES", (dir + "/none.json").c_str(), 1);
  unsetenv("LABDASH_CONFIG");
  AppConfig none;
  CHECK(!load_config(none, err));
  CHECK_EQ(err, "not found");
  unsetenv("LABDASH_SERVICES");
  unsetenv("XDG_CONFIG_HOME");
}

static std::vector<FormField> fill(SetupFlow& flow, std::map<std::string, std::string> values) {
  std::vector<FormField> f = flow.fields(json::object());
  for (FormField& x : f)
    if (values.count(x.key)) x.value = values[x.key];
  return f;
}

static void test_proxmox_setup() {
  std::ifstream res(std::string(LABDASH_DEMO_DIR) + "/pve/api2_json_cluster_resources.json");
  std::stringstream ss;
  ss << res.rdbuf();
  const std::string resources = ss.str();
  bool tfa = false, acl_ok = true;

  FnHttp http;
  http.fn = [&](const HttpRequest& r) -> HttpResponse {
    if (r.url.find("/access/ticket") != std::string::npos) {
      if (r.body.find("password=secret") != std::string::npos) {
        if (tfa) return ok(R"({"data":{"ticket":"PVE:!tfa!challenge","NeedTFA":1,"username":"root@pam"}})");
        return ok(R"({"data":{"ticket":"PVE:t1","CSRFPreventionToken":"csrf1","username":"root@pam"}})");
      }
      if (r.body.find("password=totp%3A123456") != std::string::npos &&
          r.body.find("tfa-challenge=PVE%3A%21tfa%21challenge") != std::string::npos)
        return ok(R"({"data":{"ticket":"PVE:t2","CSRFPreventionToken":"csrf2","username":"root@pam"}})");
      return status(401, R"({"data":null})");
    }
    if (r.url.find("/access/users/root%40pam/token/labdash") != std::string::npos) {
      if (r.method == "DELETE") return ok("{\"data\":null}");
      return ok(R"({"data":{"full-tokenid":"root@pam!labdash-x","value":"uuid-secret","info":{}}})");
    }
    if (r.url.find("/access/acl") != std::string::npos) return acl_ok ? ok("{\"data\":null}") : status(403, "{}");
    if (r.url.find("/cluster/status") != std::string::npos)
      return ok(R"({"data":[{"type":"cluster","name":"homelab"},{"type":"node","name":"pve1"}]})");
    if (r.url.find("/cluster/resources") != std::string::npos) return ok(resources);
    return status(404);
  };

  auto flow = make_setup_flow("proxmox", http);
  SetupResult r = flow->start(fill(*flow, {{"url", "10.0.0.2"}, {"user", "root"}, {"password", "secret"}}));
  CHECK(r.status == SetupResult::Status::Done);
  CHECK_EQ(r.widget.value("url", std::string()), "https://10.0.0.2:8006");
  CHECK_EQ(r.widget.value("token_id", std::string()), "root@pam!labdash-x");
  CHECK_EQ(r.widget.value("token_secret", std::string()), "uuid-secret");
  CHECK_EQ(r.widget.value("name", std::string()), "homelab");
  CHECK(r.widget.value("verify_tls", true) == false);
  CHECK(http.saw("POST", "/token/labdash", "privsep=1"));
  CHECK(http.saw("PUT", "/access/acl", "roles=PVEAuditor"));
  CHECK(r.message.find("CPU") == 0);
  bool csrf = false;
  for (const HttpRequest& q : http.seen)
    for (const auto& h : q.headers) csrf |= h.first == "CSRFPreventionToken" && h.second == "csrf1";
  CHECK(csrf);

  // Wrong password.
  r = flow->start(fill(*flow, {{"url", "10.0.0.2"}, {"user", "root"}, {"password", "nope"}}));
  CHECK(r.status == SetupResult::Status::Failed);
  CHECK(r.message.find("Wrong user or password") == 0);

  // Two-factor, and a user that may not set ACLs.
  tfa = true;
  acl_ok = false;
  http.seen.clear();
  auto flow2 = make_setup_flow("proxmox", http);
  r = flow2->start(fill(*flow2, {{"url", "pve"}, {"user", "root@pam"}, {"password", "secret"}}));
  CHECK(r.status == SetupResult::Status::NeedCode);
  r = flow2->submit_code("123456");
  CHECK(r.status == SetupResult::Status::Done);
  CHECK(http.saw("POST", "/token/labdash", "privsep=0"));
  CHECK(r.message.find("your user's rights") != std::string::npos);

  // An existing token typed in.
  http.seen.clear();
  auto flow3 = make_setup_flow("proxmox", http);
  r = flow3->start(fill(*flow3, {{"url", "pve"}, {"mode", "API token"}, {"token_id", "a@pve!t"}, {"token_secret", "s"},
                                  {"name", "Rack"}, {"cert", "Must be valid"}}));
  CHECK(r.status == SetupResult::Status::Done);
  CHECK_EQ(r.widget.value("name", std::string()), "Rack");
  CHECK(r.widget.value("verify_tls", false) == true);
  CHECK(!http.saw("POST", "/access/ticket"));
}

static void test_homeassistant_setup() {
  auto http = make_fixture_http(LABDASH_DEMO_DIR);
  auto flow = make_setup_flow("homeassistant", *http);
  std::vector<FormField> form = fill(*flow, {{"url", "demo://ha"}, {"user", "sam"}, {"password", "pw"}});
  // The password fields hide in token mode and show in password mode.
  for (const FormField& f : form) {
    if (f.key == "token") CHECK(!field_visible(form, f));
    if (f.key == "password") CHECK(field_visible(form, f));
  }
  SetupResult r = flow->start(form);
  CHECK(r.status == SetupResult::Status::Done);
  CHECK_EQ(r.widget.value("token", std::string()), "demo-long-lived-token");
  CHECK_EQ(r.widget.value("name", std::string()), "Home");
  CHECK_EQ(r.message, "Home Assistant 2026.11.3 · 19 entities");
  CHECK_EQ(r.entities.size(), 19u);
  CHECK_EQ(r.entities[0].id, "person.sam");

  // MFA step and a wrong password, scripted.
  int step = 0;
  FnHttp f;
  f.fn = [&](const HttpRequest& q) -> HttpResponse {
    if (q.url.find("/auth/login_flow/f1") != std::string::npos) {
      ++step;
      if (q.body.find("\"password\":\"bad\"") != std::string::npos)
        return ok(R"({"type":"form","step_id":"init","errors":{"base":"invalid_auth"}})");
      return ok(R"({"type":"form","step_id":"mfa","errors":{}})");
    }
    if (q.url.find("/auth/login_flow") != std::string::npos) return ok(R"({"type":"form","flow_id":"f1"})");
    return status(404);
  };
  auto flow2 = make_setup_flow("homeassistant", f);
  r = flow2->start(fill(*flow2, {{"url", "ha.lan"}, {"user", "sam"}, {"password", "bad"}}));
  CHECK(r.status == SetupResult::Status::Failed);
  CHECK_EQ(r.message, "Wrong user name or password");
  r = flow2->start(fill(*flow2, {{"url", "ha.lan"}, {"user", "sam"}, {"password", "good"}}));
  CHECK(r.status == SetupResult::Status::NeedCode);
  CHECK(f.saw("POST", "http://ha.lan:8123/auth/login_flow", "\"client_id\""));
}

static void test_truenas_setup() {
  auto http = make_fixture_http(LABDASH_DEMO_DIR);
  auto flow = make_setup_flow("truenas", *http);
  std::vector<FormField> form = flow->fields(json::object());
  CHECK_EQ(field_value(form, "user"), "truenas_admin");
  for (FormField& f : form) {
    if (f.key == "url") f.value = "demo://truenas";
    if (f.key == "password") f.value = "pw";
  }
  SetupResult r = flow->start(form);
  CHECK(r.status == SetupResult::Status::Done);
  CHECK_EQ(r.widget.value("api_key", std::string()), "7-demokey");
  CHECK_EQ(r.widget.value("username", std::string()), "truenas_admin");
  CHECK_EQ(r.widget.value("name", std::string()), "nas");
  CHECK(r.message.find("4/6 apps") == 0);
}

static void test_history_helpers() {
  CHECK_EQ(fmt::parse_iso("2026-12-25T10:00:00Z"), 1798192800);
  CHECK_EQ(fmt::parse_iso("2026-12-25T10:00:00.1234567Z"), 1798192800);
  CHECK_EQ(fmt::parse_iso("2026-12-25T11:30:00+01:30"), 1798192800);
  CHECK_EQ(fmt::parse_iso("never"), 0);
  CHECK_EQ(fmt::iso(1798192800), "2026-12-25T10:00:00Z");
  CHECK_EQ(fmt::str(json{{"a", nullptr}}, "a", "x"), "x");
  CHECK_EQ(fmt::num(json{{"a", "5"}}, "a", 2), 2);
  const std::vector<double> d = downsample({1, 3, NAN, 5, NAN, NAN}, 3);
  CHECK_EQ(d.size(), 3u);
  CHECK(d[0] == 2 && d[1] == 5 && std::isnan(d[2]));
  CHECK_EQ(fill_fixture_times(R"({"a":"@now-10","b":"@iso+0","c":"@mil-1","d":"x@now"})", 1798192800),
           R"({"a":1798192790,"b":"2026-12-25T10:00:00Z","c":1798192799000,"d":"x@now"})");
}

static void test_lab_services() {
  WidgetState p = fetch_demo("Proxmox");
  CHECK_EQ(p.graphs.size(), 4u);  // CPU and memory of two nodes
  CHECK_EQ(p.graphs[0].label, "pve1 CPU");
  CHECK_EQ(p.graphs[0].points.size(), kGraphPoints);
  CHECK(has_line(p, "backup 200@pve1", Health::Warn));
  CHECK(!has_line(p, "backup 201@pve2", Health::Warn));   // the next run worked
  CHECK(!has_line(p, "vncproxy 101@pve1", Health::Warn));  // a closed console is no problem

  WidgetState t = fetch_demo("TrueNAS");
  CHECK_EQ(t.graphs.size(), 2u);
  CHECK(has_line(t, "disk sda", Health::Ok));
  CHECK(has_line(t, "memory in use", Health::Ok));

  WidgetState h = fetch_demo("Energy");
  CHECK_EQ(h.graphs.size(), 3u);  // the lock has no number
  if (!h.graphs.empty()) CHECK_EQ(h.graphs[0].unit, "W");

  h = fetch_demo("Home");
  CHECK_EQ(h.graphs.size(), 2u);
  CHECK(has_line(h, "Back door battery", Health::Warn));

  WidgetState j = fetch_demo("Jellyfin");
  CHECK_EQ(j.error, "");
  CHECK_EQ(j.value, "2 streams");
  CHECK(j.health == Health::Warn);
  CHECK(has_line(j, "Slow Trains 2x4", Health::Ok));
  CHECK(has_line(j, "Generate Trickplay Images", Health::Warn));
  CHECK(has_line(j, "disk Movies", Health::Ok));
  CHECK(!has_line(j, "disk Shows", Health::Ok));  // the same disk

  WidgetState w = fetch_demo("Wazuh");
  CHECK_EQ(w.error, "");
  CHECK_EQ(w.value, "4/6 up");  // the manager itself does not count
  CHECK(w.health == Health::Warn);
  CHECK(has_line(w, "win11", Health::Warn));
  CHECK(has_line(w, "old-pi", Health::Unknown));
  CHECK(has_line(w, "vulnerabilities", Health::Ok));
  CHECK(has_line(w, "sshd: brute force trying to get access to the system", Health::Warn));
  CHECK_EQ(w.graphs.size(), 1u);

  WidgetState m = fetch_demo("Hermes");
  CHECK_EQ(m.error, "");
  CHECK_EQ(m.value, "1 working");
  CHECK(m.health == Health::Ok);
  CHECK_EQ(m.caption, "3 connected · 2 jobs");
}

// Wazuh 5 has other index and field names, and a token that ran out is renewed.
static void test_wazuh_5() {
  class W5 : public Http {
   public:
    int logins = 0;
    std::string index;
    json query;
    HttpResponse request(const HttpRequest& q) override {
      const auto has = [&](const char* s) { return q.url.find(s) != std::string::npos; };
      if (has("/authenticate")) return ++logins, ok("jwt" + std::to_string(logins));
      if (has("_search")) {
        if (has("vulnerabilities")) return ok("{}");
        index = q.url, query = json::parse(q.body);
        return ok(R"({"hits":{"total":{"value":3}},"aggregations":{"high":{"doc_count":1,"rules":{"buckets":[
          {"key":"Ransomware","doc_count":1,"last":{"value":1000},"critical":{"doc_count":1},"agents":{"buckets":[]}}]}}}})");
      }
      bool fresh = false;
      for (const auto& [k, v] : q.headers) fresh |= v == "Bearer jwt2";
      if (!fresh) return status(401);
      if (has("/agents/summary")) return ok(R"({"data":{"connection":{"active":1,"disconnected":0,"total":1}}})");
      if (has("/agents")) return ok(R"({"data":{"affected_items":[{"id":"001","name":"a","status":"active"}]}})");
      return ok(R"({"data":{"api_version":"v5.0.0"}})");
    }
  } http;
  WidgetConfig wc;
  wc.type = "wazuh";
  wc.opts = json{{"url", "https://w:55000"}, {"username", "u"}, {"password", "p"}, {"indexer_url", "https://w:9200"}};
  std::string err;
  auto w = make_widget(wc, err);
  const WidgetState s = w->fetch(http);
  CHECK_EQ(s.error, "");
  CHECK_EQ(http.logins, 2);
  CHECK(http.index.find("/wazuh-findings-v5-*/") != std::string::npos);
  CHECK_EQ(http.query["aggs"]["high"]["filter"].dump(), R"({"terms":{"wazuh.rule.level":["high","critical"]}})");
  CHECK_EQ(http.query["aggs"]["high"]["aggs"]["rules"]["aggs"]["critical"]["filter"].dump(), R"({"term":{"wazuh.rule.level":"critical"}})");
  CHECK_EQ(http.query["query"].dump(), R"({"range":{"@timestamp":{"gte":"now-24h","lte":"now"}}})");
  CHECK(has_line(s, "Ransomware", Health::Down));
}

static void test_overview() {
  Snapshot fine, dead, busy;
  fine.loading = dead.loading = busy.loading = false;
  fine.state.health = Health::Ok;
  fine.state.highlights = {{Health::Ok, "RAM", "40%"}};
  dead.state = error_state("No route to host");
  dead.since = 1000;
  busy.state.health = Health::Warn;
  busy.state.lines = {{Health::Ok, "a", ""}, {Health::Warn, "b", "1"}, {Health::Warn, "c", ""}, {Health::Down, "d", ""},
                      {Health::Warn, "e", ""}, {Health::Warn, "f", ""}};
  const auto rows = overview_rows({fine, busy, dead}, 1000 + 7200);
  CHECK_EQ(rows.size(), 6u);
  CHECK_EQ(rows[0].text, "d");  // what is down comes first
  CHECK_EQ(rows[0].line, 3u);
  CHECK_EQ(rows[1].text, "No route to host · 2h");
  CHECK_EQ(rows[2].text, "b: 1");
  CHECK_EQ(rows[4].text, "and 2 more");
  CHECK_EQ(rows[5].text, "RAM: 40%");
}

int main() {
  test_history_helpers();
  test_lab_services();
  test_wazuh_5();
  test_overview();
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
  test_websocket_frames();
  test_normalize_url();
  test_new_widgets();
  test_services_store();
  test_proxmox_setup();
  test_homeassistant_setup();
  test_truenas_setup();
  std::printf("%d passed, %d failed\n", g_passed, g_failed);
  return g_failed ? 1 : 0;
}
