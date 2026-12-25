#!/usr/bin/env python3
"""Writes assets/demo: sample API answers for the demo mode, the unit tests and the mock server.

The answers follow the real API shapes of each service. Run again after changing it.
"""
import json
import math
import os
import random
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "demo")


def put(service, name, data):
    d = os.path.join(ROOT, service)
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, name + ".json"), "w") as f:
        json.dump(data, f, indent=1)
        f.write("\n")


config = {
    "title": "Homelab",
    "refresh_seconds": 5,
    "widgets": [
        {"type": "proxmox", "name": "Proxmox", "url": "demo://pve", "token_id": "root@pam!dash", "token_secret": "x"},
        {"type": "truenas", "name": "TrueNAS", "url": "demo://truenas", "username": "truenas_admin", "api_key": "x"},
        {"type": "homeassistant", "name": "Home", "url": "demo://ha", "token": "x"},
        {"type": "jellyfin", "name": "Jellyfin", "url": "demo://jellyfin", "token": "x"},
        {"type": "wazuh", "name": "Wazuh", "url": "demo://wazuh", "username": "labdash", "password": "x",
         "indexer_url": "demo://wazuh-indexer", "indexer_username": "labdash", "indexer_password": "x"},
        {"type": "hermes", "name": "Hermes", "url": "demo://hermes", "api_key": "x"},
        {"type": "pihole", "name": "Pi-hole", "url": "demo://pihole", "password": "demo"},
        {"type": "uptime_kuma", "name": "Uptime Kuma", "url": "demo://kuma", "slug": "home"},
        {"type": "docker", "name": "Docker (nas)", "url": "demo://docker"},
        {"type": "sonarr", "name": "Sonarr", "url": "demo://sonarr", "api_key": "x"},
        {"type": "radarr", "name": "Radarr", "url": "demo://radarr", "api_key": "x"},
        {"type": "qbittorrent", "name": "qBittorrent", "url": "demo://qbit", "username": "admin", "password": "x"},
        {"type": "jellyseerr", "name": "Jellyseerr", "url": "demo://seerr", "api_key": "x"},
        {"type": "homeassistant", "name": "Energy", "url": "demo://ha", "token": "x",
         "entities": ["sensor.house_power", "sensor.living_room_temperature", "sensor.solar_power", "lock.front_door"]},
        {"type": "adguard", "name": "AdGuard Home", "url": "demo://adguard"},
        {"type": "prowlarr", "name": "Prowlarr", "url": "demo://prowlarr", "api_key": "x"},
        {"type": "http", "name": "Nextcloud", "url": "demo://nextcloud/status.php", "json_path": "versionstring",
         "label": "version"},
    ],
}
os.makedirs(ROOT, exist_ok=True)
with open(os.path.join(ROOT, "config.json"), "w") as f:
    json.dump(config, f, indent=2)
    f.write("\n")

# Pi-hole v6
put("pihole", "api_auth", {"session": {"valid": True, "totp": False, "sid": "demo-sid", "csrf": "x", "validity": 1800,
                                       "message": "password correct"}, "took": 0.01})
put("pihole", "api_stats_summary", {
    "queries": {"total": 48213, "blocked": 9734, "percent_blocked": 20.19, "unique_domains": 6120, "forwarded": 25120,
                "cached": 13359},
    "clients": {"active": 23, "total": 31},
    "gravity": {"domains_being_blocked": 1243871, "last_update": 1765200000},
    "took": 0.002})
put("pihole", "api_dns_blocking", {"blocking": "enabled", "timer": None, "took": 0.001})

# Uptime Kuma status page
monitors = ["Router", "Pi-hole DNS", "Jellyfin", "Nextcloud", "Home Assistant", "Vaultwarden", "Immich", "Backup NAS"]
put("kuma", "api_status-page_home", {
    "config": {"slug": "home", "title": "Home"},
    "incident": None,
    "publicGroupList": [
        {"id": 1, "name": "Network", "weight": 1, "monitorList": [{"id": 1, "name": "Router"}, {"id": 2, "name": "Pi-hole DNS"}]},
        {"id": 2, "name": "Services", "weight": 2,
         "monitorList": [{"id": i + 1, "name": n} for i, n in enumerate(monitors) if i >= 2]},
    ],
    "maintenanceList": []})
beats, uptime = {}, {}
pings = [2, 4, 31, 48, 22, 18, 0, 64]
for i, n in enumerate(monitors):
    mid = str(i + 1)
    status = 0 if n == "Immich" else 1
    beats[mid] = [{"status": 1, "time": "2026-12-09 10:00:00", "msg": "", "ping": pings[i] + 3},
                  {"status": status, "time": "2026-12-09 10:01:00",
                   "msg": "connect ECONNREFUSED 10.0.0.12:2283" if status == 0 else "", "ping": pings[i] if status else None}]
    uptime[mid + "_24"] = 0.9412 if status == 0 else (0.9998 if i % 3 else 1.0)
put("kuma", "api_status-page_heartbeat_home", {"heartbeatList": beats, "uptimeList": uptime})

# Proxmox
G = 1024 ** 3
put("pve", "api2_json_cluster_resources", {"data": [
    {"id": "node/pve1", "type": "node", "node": "pve1", "status": "online", "cpu": 0.17, "maxcpu": 12,
     "mem": 41 * G, "maxmem": 64 * G, "uptime": 1912345},
    {"id": "node/pve2", "type": "node", "node": "pve2", "status": "online", "cpu": 0.06, "maxcpu": 4,
     "mem": 9 * G, "maxmem": 16 * G, "uptime": 812345},
    {"id": "qemu/100", "type": "qemu", "vmid": 100, "name": "truenas", "node": "pve1", "status": "running", "cpu": 0.08,
     "mem": 16 * G, "maxmem": 16 * G},
    {"id": "qemu/101", "type": "qemu", "vmid": 101, "name": "homeassistant", "node": "pve1", "status": "running",
     "cpu": 0.03, "mem": 3 * G, "maxmem": 4 * G},
    {"id": "lxc/200", "type": "lxc", "vmid": 200, "name": "docker", "node": "pve1", "status": "running", "cpu": 0.21,
     "mem": 11 * G, "maxmem": 16 * G},
    {"id": "lxc/201", "type": "lxc", "vmid": 201, "name": "pihole", "node": "pve2", "status": "running", "cpu": 0.01,
     "mem": 0.3 * G, "maxmem": 1 * G},
    {"id": "qemu/102", "type": "qemu", "vmid": 102, "name": "win11", "node": "pve1", "status": "stopped", "cpu": 0,
     "mem": 0, "maxmem": 8 * G},
    {"id": "qemu/9000", "type": "qemu", "vmid": 9000, "name": "debian-tmpl", "node": "pve1", "status": "stopped",
     "template": 1},
    {"id": "storage/pve1/local-zfs", "type": "storage", "storage": "local-zfs", "node": "pve1", "status": "available",
     "disk": 610 * G, "maxdisk": 900 * G},
    {"id": "storage/pve2/local", "type": "storage", "storage": "local", "node": "pve2", "status": "available",
     "disk": 210 * G, "maxdisk": 230 * G},
]})

# Docker
def ctr(name, state, status):
    return {"Id": name, "Names": ["/" + name], "Image": name, "State": state, "Status": status}
put("docker", "containers_json", [
    ctr("jellyfin", "running", "Up 6 days (healthy)"),
    ctr("immich-server", "running", "Up 2 hours (unhealthy)"),
    ctr("nextcloud", "running", "Up 6 days"),
    ctr("postgres", "running", "Up 6 days (healthy)"),
    ctr("redis", "running", "Up 6 days"),
    ctr("vaultwarden", "running", "Up 3 days (healthy)"),
    ctr("caddy", "running", "Up 6 days"),
    ctr("sonarr", "running", "Up 6 days"),
    ctr("radarr", "running", "Up 6 days"),
    ctr("qbittorrent", "running", "Up 6 days"),
    ctr("watchtower", "exited", "Exited (0) 5 hours ago"),
])

# Sonarr / Radarr
put("sonarr", "api_v3_health", [{"source": "IndexerSearchCheck", "type": "warning",
                                  "message": "Indexers unavailable due to failures: NZBgeek"}])
put("sonarr", "api_v3_queue", {"page": 1, "pageSize": 20, "totalRecords": 3, "records": [
    {"title": "Severance.S02E09.1080p.WEB.H264", "status": "downloading", "size": 3.1e9, "sizeleft": 0.9e9,
     "timeleft": "00:07:12", "trackedDownloadState": "downloading", "trackedDownloadStatus": "ok"},
    {"title": "The.Bear.S04E01.1080p.WEB", "status": "downloading", "size": 2.2e9, "sizeleft": 1.8e9,
     "timeleft": "00:19:40", "trackedDownloadState": "downloading", "trackedDownloadStatus": "ok"},
    {"title": "Andor.S02E12.2160p.WEB", "status": "queued", "size": 8.4e9, "sizeleft": 8.4e9, "timeleft": "",
     "trackedDownloadState": "downloading", "trackedDownloadStatus": "ok"},
]})
put("radarr", "api_v3_health", [])
put("radarr", "api_v3_queue", {"page": 1, "pageSize": 20, "totalRecords": 0, "records": []})

# Prowlarr
put("prowlarr", "api_v1_health", [])
put("prowlarr", "api_v1_indexer", [
    {"id": 1, "name": "NZBgeek", "enable": True, "protocol": "usenet"},
    {"id": 2, "name": "DrunkenSlug", "enable": True, "protocol": "usenet"},
    {"id": 3, "name": "1337x", "enable": True, "protocol": "torrent"},
    {"id": 4, "name": "TorrentLeech", "enable": True, "protocol": "torrent"},
    {"id": 5, "name": "Old indexer", "enable": False, "protocol": "torrent"},
])
put("prowlarr", "api_v1_indexerstatus", [{"indexerId": 1, "disabledTill": "2026-12-09T12:30:00Z"}])

# qBittorrent
put("qbit", "api_v2_auth_login", "Ok.")
put("qbit", "api_v2_transfer_info", {"dl_info_speed": 11_534_336, "up_info_speed": 734_003, "dl_info_data": 48.2e9,
                                      "up_info_data": 12.9e9, "connection_status": "connected", "dht_nodes": 388})
put("qbit", "api_v2_transfer_speedLimitsMode", 0)
put("qbit", "api_v2_torrents_info", [
    {"name": "debian-13.2.0-arm64-DVD-1.iso", "progress": 0.71, "dlspeed": 6_291_456, "upspeed": 120_000, "state": "downloading", "eta": 260},
    {"name": "Severance.S02E09.1080p.WEB.H264", "progress": 0.42, "dlspeed": 4_194_304, "upspeed": 80_000, "state": "downloading", "eta": 432},
    {"name": "The.Bear.S04E01.1080p.WEB", "progress": 0.18, "dlspeed": 1_048_576, "upspeed": 20_000, "state": "downloading", "eta": 1180},
    {"name": "ubuntu-26.04-desktop-amd64.iso", "progress": 1.0, "dlspeed": 0, "upspeed": 514_000, "state": "uploading", "eta": 8640000},
])

# Jellyseerr
put("seerr", "api_v1_request_count", {"total": 214, "movie": 131, "tv": 83, "pending": 2, "approved": 3,
                                        "declined": 4, "processing": 3, "available": 198})
put("seerr", "api_v1_status", {"version": "2.7.3", "commitTag": "v2.7.3", "updateAvailable": False})

# Home Assistant
def ha(eid, state, name, unit=None):
    attrs = {"friendly_name": name}
    if unit:
        attrs["unit_of_measurement"] = unit
    return {"entity_id": eid, "state": state, "attributes": attrs}
put("ha", "api_states_sensor.house_power", ha("sensor.house_power", "1342.7", "House power", "W"))
put("ha", "api_states_sensor.living_room_temperature", ha("sensor.living_room_temperature", "21.43", "Living room", "°C"))
put("ha", "api_states_sensor.solar_power", ha("sensor.solar_power", "3120", "Solar", "W"))
put("ha", "api_states_lock.front_door", ha("lock.front_door", "locked", "Front door"))


def st(eid, state, **attrs):
    return {"entity_id": eid, "state": state, "attributes": attrs, "last_changed": "2026-12-09T08:00:00+00:00"}


# The whole home, for the overview tile (no "entities" in the config).
put("ha", "api_states", [
    st("person.sam", "home", friendly_name="Sam"),
    st("person.alex", "not_home", friendly_name="Alex"),
    st("binary_sensor.back_door", "on", friendly_name="Back door", device_class="door"),
    st("binary_sensor.kitchen_window", "off", friendly_name="Kitchen window", device_class="window"),
    st("binary_sensor.hall_motion", "on", friendly_name="Hall motion", device_class="motion"),
    st("lock.front_door", "locked", friendly_name="Front door"),
    st("climate.living_room", "heat", friendly_name="Living room", current_temperature=21.4, temperature=22),
    st("climate.bedroom", "off", friendly_name="Bedroom", current_temperature=18.9),
    st("light.kitchen", "on", friendly_name="Kitchen", brightness=255),
    st("light.living_room", "on", friendly_name="Living room", brightness=128),
    st("light.desk", "on", friendly_name="Desk lamp", brightness=77),
    st("light.bedroom", "off", friendly_name="Bedroom"),
    st("switch.coffee", "off", friendly_name="Coffee machine"),
    st("sensor.house_power", "1342.7", friendly_name="House power", unit_of_measurement="W", device_class="power"),
    st("sensor.outdoor_temperature", "4.2", friendly_name="Outside", unit_of_measurement="°C",
       device_class="temperature"),
    st("sensor.back_door_battery", "11", friendly_name="Back door battery", unit_of_measurement="%",
       device_class="battery"),
    st("sensor.garage_humidity", "unavailable", friendly_name="Garage humidity"),
    st("update.home_assistant_core_update", "on", friendly_name="Home Assistant Core Update",
       installed_version="2026.11.3", latest_version="2026.12.1"),
    st("update.zigbee2mqtt_update", "off", friendly_name="Zigbee2MQTT Update"),
])
put("ha", "api_config", {"location_name": "Home", "version": "2026.11.3", "unit_system": {"temperature": "°C"}})
put("ha", "ws_auth_long_lived_access_token", "demo-long-lived-token")
# The sign-in steps of the Services screen (used by the unit tests).
put("ha", "auth_login_flow.POST", {"type": "form", "flow_id": "demoflow", "step_id": "init", "errors": {}})
put("ha", "auth_login_flow_demoflow.POST", {"type": "create_entry", "result": "democode", "version": 1})
put("ha", "auth_token.POST", {"access_token": "demo-access", "refresh_token": "demo-refresh", "expires_in": 1800,
                              "token_type": "Bearer"})
put("ha", "auth_revoke.POST", {})

# TrueNAS: JSON-RPC results (rpc_<method>.json), served by the demo websocket.
put("truenas", "rpc_auth.login_ex", {"response_type": "SUCCESS", "user_info": {"pw_name": "truenas_admin"}})
put("truenas", "rpc_system.info", {"version": "25.10.1", "hostname": "nas", "uptime_seconds": 1_912_345.2,
                                   "loadavg": [0.42, 0.51, 0.48], "physmem": 34_359_738_368, "cores": 8})
put("truenas", "rpc_pool.query", [
    {"name": "tank", "status": "ONLINE", "healthy": True, "size": 23_991_808_000_000, "allocated": 14_874_920_960_000},
    {"name": "fast", "status": "ONLINE", "healthy": True, "size": 996_432_412_672, "allocated": 201_326_592_000},
])
put("truenas", "rpc_app.query", [
    {"name": "jellyfin", "state": "RUNNING", "upgrade_available": True, "human_version": "10.11.4_1.2.3"},
    {"name": "immich", "state": "RUNNING", "upgrade_available": False, "human_version": "v2.3.1_1.9.0"},
    {"name": "nextcloud", "state": "RUNNING", "upgrade_available": False, "human_version": "31.0.4_2.1.0"},
    {"name": "syncthing", "state": "RUNNING", "upgrade_available": False, "human_version": "2.0.10_1.2.1"},
    {"name": "home-assistant", "state": "STOPPED", "upgrade_available": False, "human_version": "2026.11.3_1.5.0"},
    {"name": "minio", "state": "CRASHED", "upgrade_available": False, "human_version": "2025.10.15_1.3.2"},
])
put("truenas", "rpc_alert.list", [
    {"level": "WARNING", "formatted": "App minio is in a crashed state.", "dismissed": False},
    {"level": "INFO", "formatted": "Scrub of pool tank finished.", "dismissed": False},
])
put("truenas", "rpc_api_key.create", {"id": 7, "name": "LabDash", "username": "truenas_admin", "key": "7-demokey"})

# AdGuard Home
put("adguard", "control_stats", {"num_dns_queries": 23711, "num_blocked_filtering": 3301, "num_replaced_safebrowsing": 2,
                                  "num_replaced_parental": 0, "avg_processing_time": 0.0081})
put("adguard", "control_status", {"protection_enabled": True, "running": True, "version": "v0.107.69",
                                   "dns_addresses": ["10.0.0.3"]})

# Nextcloud status.php (generic http check)
put("nextcloud", "status.php", {"installed": True, "maintenance": False, "version": "31.0.4.1",
                                 "versionstring": "31.0.4", "productname": "Nextcloud"})
print("demo data written to", os.path.normpath(ROOT))

# ---- History and the lab services. Times are relative: "@now-60" becomes unix seconds, "@mil-60"
# milliseconds and "@iso-60" an ISO time when the sample is read (fill_fixture_times in http.cpp, and
# the mock server does the same).
random.seed(7)


def day(n, base, swing, noise):
    """n values over 24 hours: a daily wave with some noise."""
    return [round(max(0, base + swing * math.sin(i * 6.28 / n - 1.2) + random.uniform(-noise, noise)), 4)
            for i in range(n)]


def ago(i, n):
    return 86400 - 86400 * i // n - 60


for node, cpu, mem, total in (("pve1", 0.18, 0.62, 64 << 30), ("pve2", 0.07, 0.55, 16 << 30)):
    c, m = day(144, cpu, cpu / 2, cpu / 4), day(144, mem, 0.03, 0.01)
    put("pve", f"api2_json_nodes_{node}_rrddata", {"data": [
        {"time": f"@now-{ago(i, 144)}", "cpu": c[i], "memused": int(m[i] * total), "memtotal": total}
        for i in range(144)]})
put("pve", "api2_json_cluster_tasks", {"data": [
    {"upid": "UPID:pve1:1", "node": "pve1", "type": "vzdump", "id": "200", "user": "root@pam",
     "starttime": "@now-30600", "endtime": "@now-30000", "status": "job errors"},
    {"upid": "UPID:pve1:2", "node": "pve1", "type": "vncproxy", "id": "101", "user": "root@pam",
     "starttime": "@now-4000", "endtime": "@now-3990", "status": "connection timed out"},
    {"upid": "UPID:pve2:3", "node": "pve2", "type": "vzdump", "id": "201", "user": "root@pam",
     "starttime": "@now-30000", "endtime": "@now-29000", "status": "OK"},
    {"upid": "UPID:pve2:4", "node": "pve2", "type": "vzdump", "id": "201", "user": "root@pam",
     "starttime": "@now-50000", "endtime": "@now-49000", "status": "job errors"}]})

cpu, avail = day(144, 14, 8, 3), day(144, 0.31 * 34359738368, 1.5e9, 4e8)
put("truenas", "rpc_reporting.netdata_get_data", [
    {"name": "cpu", "identifier": "cpu", "legend": ["time", "cpu", "cpu0", "cpu1"],
     "data": [[f"@now-{ago(i, 144)}", cpu[i], cpu[i] + 1, cpu[i] - 1] for i in range(144)]},
    {"name": "memory", "identifier": "memory", "legend": ["time", "available"],
     "data": [[f"@now-{ago(i, 144)}", int(avail[i])] for i in range(144)]}])
put("truenas", "rpc_disk.temperatures", {"sda": 36, "sdb": 38, "nvme0n1": 44, "sdc": None})

for entity, base, swing, noise in (("sensor.house_power", 900, 500, 180), ("sensor.outdoor_temperature", 4, 3, 0.2),
                                   ("sensor.living_room_temperature", 21, 0.8, 0.1),
                                   ("sensor.solar_power", 1200, 1900, 200)):
    v = day(96, base, swing, noise)
    put("ha", "api_history_" + entity, [[{"entity_id": entity, "state": str(round(v[i], 1)),
                                          "last_changed": f"@iso-{ago(i, 96)}"} for i in range(96)]])

# Jellyfin
put("jellyfin", "System_Info", {"ServerName": "media", "Version": "12.0.1", "HasPendingRestart": False})
put("jellyfin", "System_Info_Public", {"ServerName": "media", "Version": "12.0.1"})
put("jellyfin", "Sessions", [
    {"UserName": "Sam", "Client": "Jellyfin Android TV", "DeviceName": "Living room TV",
     "NowPlayingItem": {"Name": "Pilot", "SeriesName": "Slow Trains", "ParentIndexNumber": 2, "IndexNumber": 4,
                        "RunTimeTicks": 30_000_000_000},
     "PlayState": {"PositionTicks": 12_600_000_000, "IsPaused": False, "PlayMethod": "DirectPlay"}},
    {"UserName": "Alex", "Client": "Finch", "DeviceName": "Cardputer Zero",
     "NowPlayingItem": {"Name": "Harbour Lights", "RunTimeTicks": 66_000_000_000},
     "PlayState": {"PositionTicks": 7_000_000_000, "IsPaused": False, "PlayMethod": "Transcode"},
     "TranscodingInfo": {"Bitrate": 6_000_000}},
    {"UserName": "Sam", "Client": "Jellyfin Web", "DeviceName": "Firefox"}])
put("jellyfin", "Items_Counts", {"MovieCount": 412, "SeriesCount": 63, "EpisodeCount": 3120, "SongCount": 0})
put("jellyfin", "ScheduledTasks", [
    {"Name": "Scan Media Library", "State": "Idle",
     "LastExecutionResult": {"Status": "Completed", "EndTimeUtc": "@iso-5000"}},
    {"Name": "Generate Trickplay Images", "State": "Idle",
     "LastExecutionResult": {"Status": "Failed", "EndTimeUtc": "@iso-36000"}},
    {"Name": "Clean Cache", "State": "Idle", "LastExecutionResult": None}])
media = {"FreeSpace": 9_100_000_000_000, "UsedSpace": 14_900_000_000_000, "DeviceId": "0:50"}
put("jellyfin", "System_Info_Storage", {
    "ProgramDataFolder": {"Path": "/config", "FreeSpace": 41_000_000_000, "UsedSpace": 59_000_000_000, "DeviceId": "8:1"},
    "Libraries": [{"Id": "1", "Name": "Movies", "Folders": [{"Path": "/media/movies", **media}]},
                  {"Id": "2", "Name": "Shows", "Folders": [{"Path": "/media/shows", **media}]}]})

# Wazuh: the server API (agents) and the indexer (alerts, vulnerabilities)
put("wazuh", "security_user_authenticate", "demo-jwt")
put("wazuh", "index", {"data": {"title": "Wazuh API", "api_version": "v4.14.1", "hostname": "wazuh"}, "error": 0})
put("wazuh", "agents_summary_status", {"data": {"connection": {
    "active": 5, "disconnected": 1, "never_connected": 1, "pending": 0, "total": 7}}, "error": 0})
debian = {"name": "Debian GNU/Linux"}
put("wazuh", "agents", {"data": {"affected_items": [
    {"id": "000", "name": "wazuh", "status": "active", "os": debian, "lastKeepAlive": "9999-12-31T23:59:59+00:00"},
    {"id": "001", "name": "pve1", "status": "active", "os": debian, "lastKeepAlive": "@iso-8"},
    {"id": "002", "name": "docker", "status": "active", "os": debian, "lastKeepAlive": "@iso-5"},
    {"id": "003", "name": "cardputer", "status": "active", "os": debian, "lastKeepAlive": "@iso-9"},
    {"id": "004", "name": "win11", "status": "disconnected", "os": {"name": "Microsoft Windows 11 Pro"},
     "lastKeepAlive": "@iso-187000"},
    {"id": "005", "name": "nas", "status": "active", "os": {"name": "Ubuntu"}, "lastKeepAlive": "@iso-3"},
    {"id": "006", "name": "old-pi", "status": "never_connected"}],
    "total_affected_items": 7, "failed_items": []}, "error": 0})
buckets = [{"key_as_string": f"@iso-{ago(i, 48)}", "doc_count": int(x)} for i, x in enumerate(day(48, 22, 14, 9))]
buckets[31]["doc_count"] = 96
put("wazuh-indexer", "wazuh-alerts-___search", {
    "hits": {"total": {"value": sum(b["doc_count"] for b in buckets), "relation": "eq"}, "hits": []},
    "aggregations": {"hours": {"buckets": buckets}, "high": {"doc_count": 3, "rules": {"buckets": [
        {"key": "sshd: brute force trying to get access to the system", "doc_count": 2, "last": {"value": "@mil-29000"},
         "critical": {"doc_count": 0}, "agents": {"buckets": [{"key": "docker", "doc_count": 2}]}},
        {"key": "Multiple authentication failures followed by a success", "doc_count": 1,
         "last": {"value": "@mil-28800"}, "critical": {"doc_count": 0},
         "agents": {"buckets": [{"key": "docker", "doc_count": 1}]}}]}}}})
put("wazuh-indexer", "wazuh-states-vulnerabilities___search", {"aggregations": {"severity": {"buckets": [
    {"key": "Medium", "doc_count": 214}, {"key": "High", "doc_count": 87}, {"key": "Critical", "doc_count": 4}]}}})

# Hermes Agent
put("hermes", "health_detailed", {
    "status": "ok", "platform": "hermes-agent", "version": "0.21.0", "gateway_state": "running",
    "readiness": {"status": "ok", "checks": {"config": {"status": "ok"}, "state_db": {"status": "ok"},
                                             "disk": {"status": "ok", "used_percent": 41}}},
    "platforms": {"telegram": {"state": "connected"}, "discord": {"state": "connected"},
                  "api_server": {"state": "connected"}},
    "metrics_today": {"requests": 38, "messages": 38, "tokens": 214000, "latency_p95_ms": 8200},
    "active_agents": 1, "gateway_busy": True, "pid": 812})
put("hermes", "api_jobs", {"jobs": [
    {"id": "a1", "name": "Morning brief", "state": "scheduled", "enabled": True, "last_status": "ok",
     "last_error": None, "next_run_at": "@iso+31000"},
    {"id": "a2", "name": "Backup check", "state": "scheduled", "enabled": True, "last_status": "ok",
     "last_error": None, "next_run_at": "@iso+7300"}]})
put("hermes", "api_sessions", {"object": "list", "data": [
    {"id": "s1", "source": "telegram", "title": "Plan the garage shelves", "message_count": 24},
    {"id": "s2", "source": "cron", "title": "Morning brief", "message_count": 6}]})
