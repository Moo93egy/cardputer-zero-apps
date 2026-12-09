// Docker Engine API. "url": "unix:///var/run/docker.sock" or "http://host:2375" (for example a
// docker-socket-proxy with CONTAINERS=1). Read only.
#include <algorithm>

#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

class Docker : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    HttpRequest r;
    const std::string url = cfg_.str("url");
    const std::string path = "/containers/json?all=1";
    if (url.rfind("unix://", 0) == 0) {
      r.unix_socket = url.substr(7);
      r.url = "http://localhost" + path;
    } else {
      r = req("GET", path);
    }
    r.timeout_ms = cfg_.num("timeout_ms", 8000);
    json j;
    std::string err;
    if (!parse_json(http.request(r), j, err)) return error_state(err);
    if (!j.is_array()) return error_state("Unexpected answer");

    std::vector<std::string> only;
    if (cfg_.opts.contains("containers") && cfg_.opts["containers"].is_array()) {
      for (const json& n : cfg_.opts["containers"]) if (n.is_string()) only.push_back(n.get<std::string>());
    }

    int running = 0, n = 0, unhealthy = 0, failed = 0;
    std::vector<Line> lines;
    for (const json& c : j) {
      std::string name = "?";
      if (c.contains("Names") && c["Names"].is_array() && !c["Names"].empty()) name = c["Names"][0].get<std::string>();
      if (!name.empty() && name[0] == '/') name.erase(0, 1);
      if (!only.empty() && std::find(only.begin(), only.end(), name) == only.end()) continue;
      ++n;
      const std::string state = c.value("State", std::string());
      const std::string status = c.value("Status", std::string());
      Line l;
      l.label = name;
      l.value = status;
      if (state == "running") {
        ++running;
        if (status.find("unhealthy") != std::string::npos) {
          ++unhealthy;
          l.health = Health::Warn;
        } else {
          l.health = Health::Ok;
        }
      } else if (state == "restarting" || (state == "exited" && status.find("Exited (0)") == std::string::npos)) {
        ++failed;
        l.health = Health::Down;
      } else {
        l.health = Health::Unknown;  // stopped on purpose, created, paused
      }
      lines.push_back(l);
    }
    std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) {
      auto rank = [](Health h) { return h == Health::Down ? 0 : h == Health::Warn ? 1 : h == Health::Ok ? 2 : 3; };
      if (rank(a.health) != rank(b.health)) return rank(a.health) < rank(b.health);
      return a.label < b.label;
    });

    WidgetState s;
    s.lines = lines;
    s.value = std::to_string(running) + "/" + std::to_string(n) + " running";
    s.metric = running;
    if (failed) {
      s.health = Health::Down;
      s.caption = std::to_string(failed) + " failed: " + lines.front().label;
    } else if (unhealthy) {
      s.health = Health::Warn;
      s.caption = std::to_string(unhealthy) + " unhealthy";
    } else {
      s.health = Health::Ok;
      s.caption = n - running ? std::to_string(n - running) + " stopped" : "all running";
    }
    return s;
  }
};

}  // namespace

std::unique_ptr<Widget> make_docker(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty()) {
    error = "docker needs \"url\"";
    return nullptr;
  }
  return std::make_unique<Docker>(cfg);
}

}  // namespace labdash::widgets
