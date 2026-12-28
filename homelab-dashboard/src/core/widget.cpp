#include "core/widget.h"

#include <functional>
#include <map>

#include "core/widgets/widgets.h"

namespace labdash {

Health worst(Health a, Health b) { return static_cast<int>(a) > static_cast<int>(b) ? a : b; }

const char* health_name(Health h) {
  switch (h) {
    case Health::Ok: return "ok";
    case Health::Warn: return "warn";
    case Health::Down: return "down";
    default: return "unknown";
  }
}

std::string WidgetConfig::str(const char* key, const std::string& def) const {
  auto it = opts.find(key);
  if (it == opts.end() || it->is_null()) return def;
  if (it->is_string()) return it->get<std::string>();
  return it->dump();
}

int WidgetConfig::num(const char* key, int def) const {
  auto it = opts.find(key);
  if (it == opts.end()) return def;
  if (it->is_number()) return it->get<int>();
  if (it->is_string()) {
    try {
      return std::stoi(it->get<std::string>());
    } catch (...) {
      return def;
    }
  }
  return def;
}

bool WidgetConfig::flag(const char* key, bool def) const {
  auto it = opts.find(key);
  if (it == opts.end()) return def;
  if (it->is_boolean()) return it->get<bool>();
  if (it->is_number()) return it->get<int>() != 0;
  if (it->is_string()) {
    const std::string s = it->get<std::string>();
    return s == "yes" || s == "true" || s == "1" || s == "on";
  }
  return def;
}

std::string Widget::base_url() const { return cfg_.str("url"); }

HttpRequest Widget::req(const std::string& method, const std::string& path) const {
  HttpRequest r;
  r.method = method;
  r.url = join_url(base_url(), path);
  r.verify_tls = cfg_.flag("verify_tls", true);
  r.timeout_ms = cfg_.num("timeout_ms", 8000);
  return r;
}

std::vector<double> downsample(const std::vector<double>& v, size_t n) {
  if (v.size() <= n || n == 0) return v;
  std::vector<double> out(n, NAN);
  for (size_t i = 0; i < n; ++i) {
    double sum = 0;
    int count = 0;
    for (size_t j = i * v.size() / n; j < (i + 1) * v.size() / n; ++j) {
      if (std::isnan(v[j])) continue;
      sum += v[j];
      ++count;
    }
    if (count) out[i] = sum / count;
  }
  return out;
}

WidgetState error_state(const std::string& message) {
  WidgetState s;
  s.health = Health::Down;
  s.value = "offline";
  s.error = message;
  s.caption = message;
  return s;
}

std::string describe_failure(const HttpResponse& r) {
  if (!r.error.empty()) return r.error;
  if (r.status == 401 || r.status == 403) return "HTTP " + std::to_string(r.status) + ": check credentials";
  if (r.status == 404) return "HTTP 404: check the URL";
  return "HTTP " + std::to_string(r.status);
}

bool parse_json(const HttpResponse& r, json& out, std::string& error) {
  if (!r.ok()) {
    error = describe_failure(r);
    return false;
  }
  out = json::parse(r.body, nullptr, false);
  if (out.is_discarded()) {
    error = "Bad JSON from server";
    return false;
  }
  return true;
}

namespace {

using Factory = std::function<std::unique_ptr<Widget>(const WidgetConfig&, std::string&)>;

const std::map<std::string, Factory>& registry() {
  static const std::map<std::string, Factory> r = {
      {"pihole", widgets::make_pihole},
      {"adguard", widgets::make_adguard},
      {"uptime_kuma", widgets::make_uptime_kuma},
      {"proxmox", widgets::make_proxmox},
      {"docker", widgets::make_docker},
      {"sonarr", widgets::make_arr},
      {"radarr", widgets::make_arr},
      {"lidarr", widgets::make_arr},
      {"readarr", widgets::make_arr},
      {"prowlarr", widgets::make_arr},
      {"qbittorrent", widgets::make_qbittorrent},
      {"jellyseerr", widgets::make_jellyseerr},
      {"overseerr", widgets::make_jellyseerr},
      {"homeassistant", widgets::make_homeassistant},
      {"truenas", widgets::make_truenas},
      {"jellyfin", widgets::make_jellyfin},
      {"wazuh", widgets::make_wazuh},
      {"hermes", widgets::make_hermes},
      {"http", widgets::make_http_check},
      {"tcp", widgets::make_tcp_check},
  };
  return r;
}

}  // namespace

std::unique_ptr<Widget> make_widget(const WidgetConfig& cfg, std::string& error) {
  auto it = registry().find(cfg.type);
  if (it == registry().end()) {
    error = "Unknown type \"" + cfg.type + "\"";
    return nullptr;
  }
  return it->second(cfg, error);
}

std::vector<std::string> widget_types() {
  std::vector<std::string> out;
  for (const auto& [k, v] : registry()) out.push_back(k);
  return out;
}

}  // namespace labdash
