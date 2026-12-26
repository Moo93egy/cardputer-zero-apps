#pragma once

#include <memory>
#include <string>

#include "core/widget.h"

// One factory per service. Each returns nullptr and sets error when a required option is missing.
namespace labdash::widgets {

std::unique_ptr<Widget> make_pihole(const WidgetConfig& cfg, std::string& error);
std::unique_ptr<Widget> make_adguard(const WidgetConfig& cfg, std::string& error);
std::unique_ptr<Widget> make_uptime_kuma(const WidgetConfig& cfg, std::string& error);
std::unique_ptr<Widget> make_proxmox(const WidgetConfig& cfg, std::string& error);
std::unique_ptr<Widget> make_docker(const WidgetConfig& cfg, std::string& error);
// sonarr, radarr, lidarr, readarr, prowlarr: the flavour comes from cfg.type.
std::unique_ptr<Widget> make_arr(const WidgetConfig& cfg, std::string& error);
std::unique_ptr<Widget> make_qbittorrent(const WidgetConfig& cfg, std::string& error);
// jellyseerr and overseerr share the API.
std::unique_ptr<Widget> make_jellyseerr(const WidgetConfig& cfg, std::string& error);
std::unique_ptr<Widget> make_homeassistant(const WidgetConfig& cfg, std::string& error);
std::unique_ptr<Widget> make_truenas(const WidgetConfig& cfg, std::string& error);
std::unique_ptr<Widget> make_jellyfin(const WidgetConfig& cfg, std::string& error);
std::unique_ptr<Widget> make_wazuh(const WidgetConfig& cfg, std::string& error);
std::unique_ptr<Widget> make_hermes(const WidgetConfig& cfg, std::string& error);
std::unique_ptr<Widget> make_http_check(const WidgetConfig& cfg, std::string& error);
std::unique_ptr<Widget> make_tcp_check(const WidgetConfig& cfg, std::string& error);

}  // namespace labdash::widgets
