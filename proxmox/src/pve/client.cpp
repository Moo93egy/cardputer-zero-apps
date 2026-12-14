#include "pve/client.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>

#include "core/log.h"
#include "net/url.h"

namespace proxzero::pve {
namespace {

constexpr long long kRenewAfter = 3600;   // tickets live 2 h; renew after 1 h
constexpr long long kTicketLife = 7000;   // a bit under 2 h

std::string url_decode(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) {
      out += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
      i += 2;
    } else if (s[i] == '+') {
      out += ' ';
    } else {
      out += s[i];
    }
  }
  return out;
}

std::string upid_of(const json& data) { return data.is_string() ? data.get<std::string>() : ""; }

template <typename T>
Result<T> carry(const Error& e) {
  return Result<T>::fail(e);
}

}  // namespace

// ---------- helpers ----------

double num(const json& j, const char* key, double def) {
  if (!j.is_object()) return def;
  auto it = j.find(key);
  if (it == j.end() || it->is_null()) return def;
  if (it->is_number()) return it->get<double>();
  if (it->is_boolean()) return it->get<bool>() ? 1 : 0;
  if (it->is_string()) {
    const std::string s = it->get<std::string>();
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end != s.c_str()) return v;
  }
  return def;
}

std::string text(const json& j, const char* key, const std::string& def) {
  if (!j.is_object()) return def;
  auto it = j.find(key);
  if (it == j.end() || it->is_null()) return def;
  if (it->is_string()) return it->get<std::string>();
  if (it->is_number_integer()) return std::to_string(it->get<long long>());
  if (it->is_number()) return it->dump();
  if (it->is_boolean()) return it->get<bool>() ? "1" : "0";
  return def;
}

std::string form_encode(const Params& params) {
  std::string out;
  for (const auto& [k, v] : params) out += (out.empty() ? "" : "&") + net::url_encode(k) + "=" + net::url_encode(v);
  return out;
}

std::string guest_path(const std::string& node, const std::string& type, int vmid) {
  return "/nodes/" + net::url_encode(node) + "/" + type + "/" + std::to_string(vmid);
}

bool StorageInfo::has(const std::string& c) const {
  size_t pos = 0;
  while (pos <= content.size()) {
    const size_t comma = content.find(',', pos);
    const std::string part = content.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
    if (part == c) return true;
    if (comma == std::string::npos) break;
    pos = comma + 1;
  }
  return false;
}

std::string Volume::short_name() const {
  std::string s = volid;
  const auto colon = s.find(':');
  if (colon != std::string::npos) s = s.substr(colon + 1);
  const auto slash = s.rfind('/');
  if (slash != std::string::npos) s = s.substr(slash + 1);
  return s;
}

bool parse_upid(const std::string& upid, Task& out) {
  // UPID:node:pid:pstart:starttime:type:id:user:
  if (upid.rfind("UPID:", 0) != 0) return false;
  std::vector<std::string> parts;
  size_t pos = 0;
  while (pos <= upid.size()) {
    const size_t c = upid.find(':', pos);
    parts.push_back(upid.substr(pos, c == std::string::npos ? std::string::npos : c - pos));
    if (c == std::string::npos) break;
    pos = c + 1;
  }
  if (parts.size() < 8) return false;
  out.upid = upid;
  out.node = parts[1];
  out.start = std::strtoll(parts[4].c_str(), nullptr, 16);
  out.type = parts[5];
  out.id = url_decode(parts[6]);
  out.user = parts[7];
  return true;
}

std::string task_title(const Task& t) {
  static const std::pair<const char*, const char*> kNames[] = {
      {"qmstart", "VM start"}, {"qmstop", "VM stop"}, {"qmshutdown", "VM shutdown"}, {"qmreboot", "VM reboot"},
      {"qmreset", "VM reset"}, {"qmsuspend", "VM suspend"}, {"qmresume", "VM resume"}, {"qmpause", "VM pause"},
      {"qmcreate", "VM create"}, {"qmdestroy", "VM destroy"}, {"qmclone", "VM clone"}, {"qmmigrate", "VM migrate"},
      {"qmrestore", "VM restore"}, {"qmsnapshot", "VM snapshot"}, {"qmrollback", "VM rollback"},
      {"qmdelsnapshot", "VM delete snapshot"}, {"qmtemplate", "VM to template"}, {"qmconfig", "VM config"},
      {"qmmove", "VM move disk"}, {"qmigrate", "VM migrate"}, {"vncproxy", "VM console"}, {"vncshell", "Shell"},
      {"termproxy", "Console"}, {"spiceproxy", "SPICE console"},
      {"vzstart", "CT start"}, {"vzstop", "CT stop"}, {"vzshutdown", "CT shutdown"}, {"vzreboot", "CT reboot"},
      {"vzsuspend", "CT suspend"}, {"vzresume", "CT resume"}, {"vzcreate", "CT create"}, {"vzdestroy", "CT destroy"},
      {"vzclone", "CT clone"}, {"vzmigrate", "CT migrate"}, {"vzrestore", "CT restore"}, {"vzsnapshot", "CT snapshot"},
      {"vzrollback", "CT rollback"}, {"vzdelsnapshot", "CT delete snapshot"}, {"vztemplate", "CT to template"},
      {"vzdump", "Backup"}, {"aptupdate", "Update package list"}, {"startall", "Start all"}, {"stopall", "Stop all"},
      {"imgdel", "Delete volume"}, {"download", "Download"}, {"srvreload", "Service reload"},
      {"srvrestart", "Service restart"}, {"srvstart", "Service start"}, {"srvstop", "Service stop"},
      {"hamigrate", "HA migrate"}, {"hastart", "HA start"}, {"hastop", "HA stop"}, {"reboot", "Node reboot"},
      {"shutdown", "Node shutdown"}, {"cephcreateosd", "Ceph OSD create"}, {"zfscreate", "ZFS create"},
      {"dircreate", "Directory create"}, {"lvmcreate", "LVM create"}, {"lvmthincreate", "LVM-thin create"},
      {"pull", "Pull"}, {"move_volume", "CT move volume"}, {"resize", "Resize"}, {"qmmove_disk", "VM move disk"}};
  std::string name = t.type;
  for (const auto& [k, v] : kNames) {
    if (t.type == k) {
      name = v;
      break;
    }
  }
  if (!t.id.empty()) name += " " + t.id;
  return name;
}

std::vector<std::string> tfa_types_of(const std::string& ticket) {
  std::vector<std::string> out;
  // "PVE:!tfa!%7B%22totp%22%3Atrue%2C...%7D:..." (PVE 7.2+) as the web UI reads it.
  const auto a = ticket.find(':');
  if (a == std::string::npos) return out;
  const auto b = ticket.find(':', a + 1);
  std::string part = ticket.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
  if (part.rfind("!tfa!", 0) != 0) return out;
  const json c = json::parse(url_decode(part.substr(5)), nullptr, false);
  if (!c.is_object()) return out;
  auto present = [&](const char* k) {
    auto it = c.find(k);
    if (it == c.end() || it->is_null()) return false;
    if (it->is_boolean()) return it->get<bool>();
    if (it->is_array()) return !it->empty();
    return true;
  };
  for (const char* k : {"totp", "yubico", "recovery", "webauthn", "u2f"}) {
    if (present(k)) out.emplace_back(k);
  }
  return out;
}

// ---------- parsers ----------

std::vector<Resource> parse_resources(const json& data) {
  std::vector<Resource> out;
  if (!data.is_array()) return out;
  for (const json& it : data) {
    Resource r;
    r.id = text(it, "id");
    r.type = text(it, "type");
    r.node = text(it, "node");
    r.status = text(it, "status", "unknown");
    r.vmid = static_cast<int>(num(it, "vmid"));
    r.name = text(it, "name");
    if (r.type == "node" && r.name.empty()) r.name = r.node;
    r.storage = text(it, "storage");
    if (r.type == "storage" && r.name.empty()) r.name = r.storage;
    if (r.type == "pool") r.name = text(it, "pool");
    r.plugintype = text(it, "plugintype");
    r.content = text(it, "content");
    r.pool = text(it, "pool");
    r.tags = text(it, "tags");
    r.lock = text(it, "lock");
    r.hastate = text(it, "hastate");
    r.is_template = num(it, "template") != 0;
    r.shared = num(it, "shared") != 0;
    r.cpu = num(it, "cpu");
    r.maxcpu = num(it, "maxcpu");
    r.mem = num(it, "mem");
    r.maxmem = num(it, "maxmem");
    r.disk = num(it, "disk");
    r.maxdisk = num(it, "maxdisk");
    r.netin = num(it, "netin");
    r.netout = num(it, "netout");
    r.diskread = num(it, "diskread");
    r.diskwrite = num(it, "diskwrite");
    r.uptime = static_cast<long long>(num(it, "uptime"));
    out.push_back(std::move(r));
  }
  return out;
}

ClusterInfo parse_cluster_status(const json& data) {
  ClusterInfo c;
  if (!data.is_array()) return c;
  for (const json& it : data) {
    const std::string type = text(it, "type");
    if (type == "cluster") {
      c.is_cluster = true;
      c.name = text(it, "name");
      c.quorate = num(it, "quorate", 1) != 0;
      c.version = static_cast<int>(num(it, "version"));
    } else if (type == "node") {
      ClusterNode n;
      n.name = text(it, "name");
      n.ip = text(it, "ip");
      n.online = num(it, "online") != 0;
      n.local = num(it, "local") != 0;
      n.nodeid = static_cast<int>(num(it, "nodeid"));
      c.nodes.push_back(n);
    }
  }
  std::sort(c.nodes.begin(), c.nodes.end(), [](const ClusterNode& a, const ClusterNode& b) { return a.name < b.name; });
  if (!c.is_cluster && !c.nodes.empty()) c.name = c.nodes.front().name;
  return c;
}

NodeStatus parse_node_status(const json& d) {
  NodeStatus s;
  s.cpu = num(d, "cpu");
  s.iowait = num(d, "wait");
  if (d.contains("cpuinfo")) {
    const json& ci = d["cpuinfo"];
    s.cpus = static_cast<int>(num(ci, "cpus"));
    s.sockets = static_cast<int>(num(ci, "sockets"));
    s.cpu_model = text(ci, "model");
  }
  if (d.contains("loadavg") && d["loadavg"].is_array()) {
    for (size_t i = 0; i < 3 && i < d["loadavg"].size(); ++i) {
      const json& v = d["loadavg"][i];
      s.loadavg[i] = v.is_string() ? std::atof(v.get<std::string>().c_str()) : (v.is_number() ? v.get<double>() : 0);
    }
  }
  if (d.contains("memory")) {
    s.mem_used = num(d["memory"], "used");
    s.mem_total = num(d["memory"], "total");
  }
  if (d.contains("swap")) {
    s.swap_used = num(d["swap"], "used");
    s.swap_total = num(d["swap"], "total");
  }
  if (d.contains("rootfs")) {
    s.root_used = num(d["rootfs"], "used");
    s.root_total = num(d["rootfs"], "total");
  }
  s.uptime = static_cast<long long>(num(d, "uptime"));
  s.kernel = text(d, "kversion");
  if (d.contains("current-kernel") && d["current-kernel"].is_object()) {
    s.kernel = text(d["current-kernel"], "release", s.kernel);
  }
  s.pve_version = text(d, "pveversion");
  if (d.contains("boot-info") && d["boot-info"].is_object()) {
    s.boot_mode = text(d["boot-info"], "mode");
    if (num(d["boot-info"], "secureboot") != 0) s.boot_mode += " (secure boot)";
  }
  return s;
}

GuestStatus parse_guest_status(const json& d) {
  GuestStatus g;
  g.vmid = static_cast<int>(num(d, "vmid"));
  g.name = text(d, "name");
  g.status = text(d, "status", "unknown");
  g.qmpstatus = text(d, "qmpstatus");
  g.lock = text(d, "lock");
  g.tags = text(d, "tags");
  g.agent = num(d, "agent") != 0;
  g.is_template = num(d, "template") != 0;
  if (d.contains("ha") && d["ha"].is_object()) {
    if (num(d["ha"], "managed") != 0) g.ha_state = text(d["ha"], "state");
  }
  g.cpus = static_cast<int>(num(d, "cpus"));
  g.cpu = num(d, "cpu");
  g.mem = num(d, "mem");
  g.maxmem = num(d, "maxmem");
  g.disk = num(d, "disk");
  g.maxdisk = num(d, "maxdisk");
  g.swap = num(d, "swap");
  g.maxswap = num(d, "maxswap");
  g.netin = num(d, "netin");
  g.netout = num(d, "netout");
  g.diskread = num(d, "diskread");
  g.diskwrite = num(d, "diskwrite");
  g.uptime = static_cast<long long>(num(d, "uptime"));
  g.pid = static_cast<long long>(num(d, "pid"));
  g.running_machine = text(d, "running-machine");
  return g;
}

std::vector<Task> parse_tasks(const json& data) {
  std::vector<Task> out;
  if (!data.is_array()) return out;
  for (const json& it : data) {
    Task t;
    t.upid = text(it, "upid");
    parse_upid(t.upid, t);
    t.node = text(it, "node", t.node);
    t.type = text(it, "type", t.type);
    t.id = text(it, "id", t.id);
    t.user = text(it, "user", t.user);
    t.status = text(it, "status");
    t.start = static_cast<long long>(num(it, "starttime", static_cast<double>(t.start)));
    t.end = static_cast<long long>(num(it, "endtime"));
    out.push_back(std::move(t));
  }
  std::sort(out.begin(), out.end(), [](const Task& a, const Task& b) { return a.start > b.start; });
  return out;
}

std::vector<Snapshot> parse_snapshots(const json& data) {
  std::vector<Snapshot> out;
  if (!data.is_array()) return out;
  for (const json& it : data) {
    Snapshot s;
    s.name = text(it, "name");
    s.description = text(it, "description");
    s.parent = text(it, "parent");
    s.time = static_cast<long long>(num(it, "snaptime"));
    s.vmstate = num(it, "vmstate") != 0;
    out.push_back(std::move(s));
  }
  // Oldest first, "current" (Now) last, like the web UI's tree read top to bottom.
  std::sort(out.begin(), out.end(), [](const Snapshot& a, const Snapshot& b) {
    if (a.current() != b.current()) return b.current();
    return a.time < b.time;
  });
  return out;
}

std::vector<RrdPoint> parse_rrd(const json& data) {
  std::vector<RrdPoint> out;
  if (!data.is_array()) return out;
  for (const json& it : data) {
    RrdPoint p;
    p.time = static_cast<long long>(num(it, "time"));
    p.cpu = num(it, "cpu", kNaN);
    p.maxcpu = num(it, "maxcpu", kNaN);
    p.mem = num(it, "mem", num(it, "memused", kNaN));
    p.maxmem = num(it, "maxmem", num(it, "memtotal", kNaN));
    p.netin = num(it, "netin", kNaN);
    p.netout = num(it, "netout", kNaN);
    p.diskread = num(it, "diskread", kNaN);
    p.diskwrite = num(it, "diskwrite", kNaN);
    p.loadavg = num(it, "loadavg", kNaN);
    p.iowait = num(it, "iowait", kNaN);
    p.swapused = num(it, "swapused", kNaN);
    p.rootused = num(it, "rootused", kNaN);
    out.push_back(p);
  }
  return out;
}

// ---------- Client ----------

Client::Client(net::Http& http, store::Server server) : http_(http), base_(server.base_url()), server_(std::move(server)) {
  user_ = server_.user_id();
}

store::Server Client::server() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return server_;
}

net::TlsPolicy Client::tls() const {
  std::lock_guard<std::mutex> lock(mutex_);
  net::TlsPolicy t;
  t.pinned_key = server_.pin;
  return t;
}

void Client::trust(const net::CertInfo& cert) {
  std::lock_guard<std::mutex> lock(mutex_);
  server_.pin = cert.pin;
  server_.fingerprint = cert.fingerprint;
}

Result<net::CertInfo> Client::fetch_certificate() {
  net::HttpRequest q;
  q.url = base_ + "/api2/json/version";
  q.tls.insecure = true;
  q.want_certificate = true;
  q.timeout_ms = 8000;
  const net::HttpResponse r = http_.send(q);
  if (r.certificate_pem.empty()) {
    Error e;
    e.kind = ErrorKind::Network;
    e.message = r.status == 0 ? r.error : "The server sent no certificate";
    return Result<net::CertInfo>::fail(e);
  }
  net::CertInfo info = net::describe_certificate(r.certificate_pem);
  if (!info.ok) {
    Error e;
    e.kind = ErrorKind::Parse;
    e.message = "Cannot read the server's certificate";
    return Result<net::CertInfo>::fail(e);
  }
  return Result<net::CertInfo>::of(info);
}

bool Client::has_session() const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (server_.auth == store::Server::Auth::Token) return !server_.token_id.empty() && !server_.token_secret.empty();
  return !server_.ticket.empty() && std::time(nullptr) - server_.ticket_time < kTicketLife;
}

void Client::forget_session() {
  std::lock_guard<std::mutex> lock(mutex_);
  server_.ticket.clear();
  server_.csrf.clear();
  server_.ticket_time = 0;
}

std::vector<std::pair<std::string, std::string>> Client::auth_headers(bool write) const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<std::pair<std::string, std::string>> h;
  if (server_.auth == store::Server::Auth::Token) {
    h.emplace_back("Authorization", "PVEAPIToken=" + server_.token_id + "=" + server_.token_secret);
  } else if (!server_.ticket.empty()) {
    h.emplace_back("Cookie", "PVEAuthCookie=" + server_.ticket);
    if (write) h.emplace_back("CSRFPreventionToken", server_.csrf);
  }
  return h;
}

Error Client::error_of(const net::HttpResponse& r) const {
  Error e;
  e.status = static_cast<int>(r.status);
  if (r.status == 0) {
    if (r.tls_untrusted) {
      e.kind = ErrorKind::Untrusted;
      e.pin_changed = r.pin_mismatch;
      e.message = r.pin_mismatch ? "The server's certificate changed" : "The server's certificate is not trusted";
    } else {
      e.kind = ErrorKind::Network;
      e.message = r.error.empty() ? "No answer" : r.error;
    }
    return e;
  }
  // Proxmox puts its error text in the status line; parameter errors come as {"errors": {...}}.
  std::string msg = r.reason;
  const json j = json::parse(r.body, nullptr, false);
  if (j.is_object()) {
    if (j.contains("errors") && j["errors"].is_object() && !j["errors"].empty()) {
      const auto it = j["errors"].begin();
      msg = it.key() + ": " + (it.value().is_string() ? it.value().get<std::string>() : it.value().dump());
    } else if (j.contains("message") && j["message"].is_string()) {
      msg = j["message"].get<std::string>();
    }
  }
  while (!msg.empty() && (msg.back() == '\n' || msg.back() == ' ')) msg.pop_back();
  if (r.status == 401) {
    e.kind = ErrorKind::Auth;
    if (msg.empty() || msg == "Unauthorized" || msg == "No ticket") msg = "Not signed in (wrong password or the sign-in ran out)";
  } else if (r.status == 403) {
    e.kind = ErrorKind::Permission;
    if (msg.empty() || msg == "Forbidden") msg = "Permission denied";
  } else if (r.status == 404 || r.status == 501) {
    e.kind = ErrorKind::NotFound;
    if (msg.empty()) msg = "Not found";
  } else if (r.status == 595 || r.status == 596) {
    e.kind = ErrorKind::Network;
    if (msg.empty()) msg = "The node is not reachable";
  } else {
    e.kind = ErrorKind::Server;
    if (msg.empty()) msg = "Server error " + std::to_string(r.status);
  }
  e.message = msg;
  return e;
}

Result<json> Client::call(const std::string& method, const std::string& path, const Params& params) {
  keep_alive();
  net::HttpRequest q;
  q.method = method;
  q.url = base_ + "/api2/json" + path;
  q.tls = tls();
  q.headers = auth_headers(method != "GET");
  if (method == "GET" || method == "DELETE") {
    if (!params.empty()) q.url += "?" + form_encode(params);
  } else {
    q.body = form_encode(params);
  }
  const net::HttpResponse r = http_.send(q);
  if (r.status < 200 || r.status >= 300) {
    const Error e = error_of(r);
    log::warn("%s %s: %s", method.c_str(), path.c_str(), e.message.c_str());
    return Result<json>::fail(e);
  }
  json j = json::parse(r.body, nullptr, false);
  if (!j.is_object()) {
    Error e;
    e.kind = ErrorKind::Parse;
    e.message = "Unexpected answer (is this a Proxmox VE server?)";
    return Result<json>::fail(e);
  }
  return Result<json>::of(j.contains("data") ? j["data"] : json());
}

Result<json> Client::get(const std::string& path, const Params& query) { return call("GET", path, query); }
Result<json> Client::post(const std::string& path, const Params& form) { return call("POST", path, form); }
Result<json> Client::put(const std::string& path, const Params& form) { return call("PUT", path, form); }
Result<json> Client::del(const std::string& path, const Params& query) { return call("DELETE", path, query); }

Result<LoginStep> Client::take_ticket(const json& d) {
  LoginStep step;
  const std::string ticket = text(d, "ticket");
  if (num(d, "NeedTFA") != 0 || ticket.rfind("PVE:!tfa!", 0) == 0) {
    std::lock_guard<std::mutex> lock(mutex_);
    challenge_ = ticket;
    step.need_tfa = true;
    step.tfa_types = tfa_types_of(ticket);
    if (step.tfa_types.empty()) step.tfa_types = {"totp"};
    return Result<LoginStep>::of(step);
  }
  if (ticket.empty()) {
    Error e;
    e.kind = ErrorKind::Parse;
    e.message = "The server did not sign in";
    return Result<LoginStep>::fail(e);
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    server_.ticket = ticket;
    server_.csrf = text(d, "CSRFPreventionToken");
    server_.ticket_time = std::time(nullptr);
    challenge_.clear();
    const std::string user = text(d, "username");
    if (!user.empty()) user_ = user;
  }
  step.signed_in = true;
  return Result<LoginStep>::of(step);
}

Result<LoginStep> Client::login(const std::string& password) {
  std::string user;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    user = server_.user_id();
    user_ = user;
  }
  net::HttpRequest q;
  q.method = "POST";
  q.url = base_ + "/api2/json/access/ticket";
  q.tls = tls();
  q.body = form_encode({{"username", user}, {"password", password}, {"new-format", "1"}});
  const net::HttpResponse r = http_.send(q);
  if (r.status != 200) {
    Error e = error_of(r);
    if (r.status == 401) e.message = "Wrong user name or password";
    return Result<LoginStep>::fail(e);
  }
  const json j = json::parse(r.body, nullptr, false);
  if (!j.is_object() || !j.contains("data")) {
    Error e;
    e.kind = ErrorKind::Parse;
    e.message = "Unexpected answer (is this a Proxmox VE server?)";
    return Result<LoginStep>::fail(e);
  }
  return take_ticket(j["data"]);
}

Result<LoginStep> Client::submit_tfa(const std::string& type, const std::string& code) {
  std::string user, challenge;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    user = user_;
    challenge = challenge_;
  }
  net::HttpRequest q;
  q.method = "POST";
  q.url = base_ + "/api2/json/access/ticket";
  q.tls = tls();
  q.body = form_encode({{"username", user}, {"tfa-challenge", challenge}, {"password", type + ":" + code}, {"new-format", "1"}});
  const net::HttpResponse r = http_.send(q);
  if (r.status != 200) {
    Error e = error_of(r);
    if (r.status == 401) e.message = "Wrong code";
    return Result<LoginStep>::fail(e);
  }
  const json j = json::parse(r.body, nullptr, false);
  if (!j.is_object() || !j.contains("data")) {
    Error e;
    e.kind = ErrorKind::Parse;
    e.message = "Unexpected answer";
    return Result<LoginStep>::fail(e);
  }
  return take_ticket(j["data"]);
}

void Client::keep_alive() {
  std::string user, ticket;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (server_.auth == store::Server::Auth::Token || server_.ticket.empty()) return;
    if (std::time(nullptr) - server_.ticket_time < kRenewAfter) return;
    user = user_;
    ticket = server_.ticket;
    // Only one thread renews.
    server_.ticket_time = std::time(nullptr) - kRenewAfter + 60;
  }
  // A valid ticket works as the password and gives a fresh one (no second factor needed).
  net::HttpRequest q;
  q.method = "POST";
  q.url = base_ + "/api2/json/access/ticket";
  q.tls = tls();
  q.body = form_encode({{"username", user}, {"password", ticket}, {"new-format", "1"}});
  const net::HttpResponse r = http_.send(q);
  const json j = json::parse(r.body, nullptr, false);
  if (r.status == 200 && j.is_object() && j.contains("data") && !text(j["data"], "ticket").empty()) {
    take_ticket(j["data"]);
    log::info("ticket renewed");
  } else {
    log::warn("ticket renewal failed (%ld)", r.status);
  }
}

Result<std::string> Client::check() {
  auto r = version();
  return r;
}

// ---------- typed calls ----------

Result<std::string> Client::version() {
  auto r = get("/version");
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(text(r.value, "version", "?"));
}

Result<std::vector<Resource>> Client::resources() {
  auto r = get("/cluster/resources");
  if (!r.ok()) return carry<std::vector<Resource>>(r.error);
  return Result<std::vector<Resource>>::of(parse_resources(r.value));
}

Result<ClusterInfo> Client::cluster_status() {
  auto r = get("/cluster/status");
  if (!r.ok()) return carry<ClusterInfo>(r.error);
  return Result<ClusterInfo>::of(parse_cluster_status(r.value));
}

Result<NodeStatus> Client::node_status(const std::string& node) {
  auto r = get("/nodes/" + net::url_encode(node) + "/status");
  if (!r.ok()) return carry<NodeStatus>(r.error);
  return Result<NodeStatus>::of(parse_node_status(r.value));
}

Result<std::string> Client::node_power(const std::string& node, const std::string& command) {
  auto r = post("/nodes/" + net::url_encode(node) + "/status", {{"command", command}});
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<GuestStatus> Client::guest_status(const std::string& node, const std::string& type, int vmid) {
  auto r = get(guest_path(node, type, vmid) + "/status/current");
  if (!r.ok()) return carry<GuestStatus>(r.error);
  GuestStatus g = parse_guest_status(r.value);
  g.type = type;
  g.node = node;
  if (g.vmid == 0) g.vmid = vmid;
  return Result<GuestStatus>::of(g);
}

Result<std::string> Client::guest_action(const std::string& node, const std::string& type, int vmid,
                                         const std::string& action, const Params& extra) {
  auto r = post(guest_path(node, type, vmid) + "/status/" + action, extra);
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<Pairs> Client::guest_config(const std::string& node, const std::string& type, int vmid) {
  auto r = get(guest_path(node, type, vmid) + "/config");
  if (!r.ok()) return carry<Pairs>(r.error);
  Pairs out;
  if (r.value.is_object()) {
    for (auto it = r.value.begin(); it != r.value.end(); ++it) {
      if (it.key() == "digest") continue;
      std::string v = it.value().is_string() ? it.value().get<std::string>() : it.value().dump();
      if (it.key() == "description") v = url_decode(v);
      out.emplace_back(it.key(), v);
    }
  }
  // The order of the web UI's hardware list: names, then cpu/memory, then devices sorted.
  auto rank = [](const std::string& k) {
    static const char* first[] = {"name", "hostname", "ostype", "arch", "sockets", "cores", "cpu", "cpulimit",
                                  "memory", "balloon", "swap", "bios", "machine", "boot", "onboot", "startup", "agent"};
    for (size_t i = 0; i < sizeof(first) / sizeof(first[0]); ++i)
      if (k == first[i]) return static_cast<int>(i);
    if (k == "description") return 1000;
    return 100;
  };
  std::stable_sort(out.begin(), out.end(), [&](const auto& a, const auto& b) {
    const int ra = rank(a.first), rb = rank(b.first);
    if (ra != rb) return ra < rb;
    return a.first < b.first;
  });
  return Result<Pairs>::of(out);
}

Result<std::string> Client::migrate(const std::string& node, const std::string& type, int vmid, const std::string& target,
                                    bool online) {
  Params p = {{"target", target}};
  if (online) p.emplace_back(type == "lxc" ? "restart" : "online", "1");
  auto r = post(guest_path(node, type, vmid) + "/migrate", p);
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<std::string> Client::clone(const std::string& node, const std::string& type, int vmid, int newid,
                                  const std::string& name, bool full) {
  Params p = {{"newid", std::to_string(newid)}};
  if (!name.empty()) p.emplace_back(type == "lxc" ? "hostname" : "name", name);
  if (full) p.emplace_back("full", "1");
  auto r = post(guest_path(node, type, vmid) + "/clone", p);
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<int> Client::next_free_id() {
  auto r = get("/cluster/nextid");
  if (!r.ok()) return carry<int>(r.error);
  const int id = r.value.is_string() ? std::atoi(r.value.get<std::string>().c_str())
                                     : (r.value.is_number() ? r.value.get<int>() : 0);
  return Result<int>::of(id);
}

Result<std::string> Client::set_template(const std::string& node, const std::string& type, int vmid) {
  auto r = post(guest_path(node, type, vmid) + "/template");
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<std::string> Client::destroy(const std::string& node, const std::string& type, int vmid, bool purge) {
  Params p;
  if (purge) p = {{"purge", "1"}, {"destroy-unreferenced-disks", "1"}};
  auto r = del(guest_path(node, type, vmid), p);
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<std::vector<Task>> Client::tasks(const std::string& node, int vmid, int limit, bool errors_only) {
  Result<json> r;
  if (node.empty()) {
    r = get("/cluster/tasks");
  } else {
    Params p = {{"limit", std::to_string(limit)}};
    if (vmid > 0) p.emplace_back("vmid", std::to_string(vmid));
    if (errors_only) p.emplace_back("errors", "1");
    r = get("/nodes/" + net::url_encode(node) + "/tasks", p);
  }
  if (!r.ok()) return carry<std::vector<Task>>(r.error);
  auto list = parse_tasks(r.value);
  if (node.empty()) {
    if (vmid > 0) {
      list.erase(std::remove_if(list.begin(), list.end(), [&](const Task& t) { return t.id != std::to_string(vmid); }),
                 list.end());
    }
    if (errors_only) {
      list.erase(std::remove_if(list.begin(), list.end(), [](const Task& t) { return !t.failed(); }), list.end());
    }
  }
  if (limit > 0 && static_cast<int>(list.size()) > limit) list.resize(static_cast<size_t>(limit));
  return Result<std::vector<Task>>::of(list);
}

Result<TaskLog> Client::task_log(const std::string& node, const std::string& upid, int start, int limit) {
  const std::string base = "/nodes/" + net::url_encode(node) + "/tasks/" + net::url_encode(upid);
  auto r = get(base + "/log", {{"start", std::to_string(start)}, {"limit", std::to_string(limit)}});
  if (!r.ok()) return carry<TaskLog>(r.error);
  TaskLog log;
  if (r.value.is_array()) {
    for (const json& l : r.value) log.lines.push_back(text(l, "t"));
  }
  log.total = start + static_cast<int>(log.lines.size());
  auto s = get(base + "/status");
  if (s.ok()) {
    log.status = text(s.value, "status");
    log.exitstatus = text(s.value, "exitstatus");
  }
  return Result<TaskLog>::of(log);
}

Result<Task> Client::task_status(const std::string& node, const std::string& upid) {
  auto r = get("/nodes/" + net::url_encode(node) + "/tasks/" + net::url_encode(upid) + "/status");
  if (!r.ok()) return carry<Task>(r.error);
  Task t;
  parse_upid(upid, t);
  t.status = text(r.value, "status") == "running" ? "" : text(r.value, "exitstatus", "OK");
  return Result<Task>::of(t);
}

Result<std::string> Client::stop_task(const std::string& node, const std::string& upid) {
  auto r = del("/nodes/" + net::url_encode(node) + "/tasks/" + net::url_encode(upid));
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of("");
}

Result<std::vector<Snapshot>> Client::snapshots(const std::string& node, const std::string& type, int vmid) {
  auto r = get(guest_path(node, type, vmid) + "/snapshot");
  if (!r.ok()) return carry<std::vector<Snapshot>>(r.error);
  return Result<std::vector<Snapshot>>::of(parse_snapshots(r.value));
}

Result<std::string> Client::snapshot_create(const std::string& node, const std::string& type, int vmid,
                                            const std::string& name, const std::string& description, bool vmstate) {
  Params p = {{"snapname", name}};
  if (!description.empty()) p.emplace_back("description", description);
  if (vmstate && type == "qemu") p.emplace_back("vmstate", "1");
  auto r = post(guest_path(node, type, vmid) + "/snapshot", p);
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<std::string> Client::snapshot_rollback(const std::string& node, const std::string& type, int vmid,
                                              const std::string& name) {
  auto r = post(guest_path(node, type, vmid) + "/snapshot/" + net::url_encode(name) + "/rollback");
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<std::string> Client::snapshot_delete(const std::string& node, const std::string& type, int vmid,
                                            const std::string& name) {
  auto r = del(guest_path(node, type, vmid) + "/snapshot/" + net::url_encode(name));
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<std::vector<StorageInfo>> Client::storages(const std::string& node, const std::string& content) {
  Params p;
  if (!content.empty()) p.emplace_back("content", content);
  auto r = get("/nodes/" + net::url_encode(node) + "/storage", p);
  if (!r.ok()) return carry<std::vector<StorageInfo>>(r.error);
  std::vector<StorageInfo> out;
  if (r.value.is_array()) {
    for (const json& it : r.value) {
      StorageInfo s;
      s.storage = text(it, "storage");
      s.type = text(it, "type");
      s.content = text(it, "content");
      s.active = num(it, "active", 1) != 0;
      s.enabled = num(it, "enabled", 1) != 0;
      s.shared = num(it, "shared") != 0;
      s.used = num(it, "used");
      s.total = num(it, "total");
      s.avail = num(it, "avail");
      out.push_back(s);
    }
  }
  std::sort(out.begin(), out.end(), [](const StorageInfo& a, const StorageInfo& b) { return a.storage < b.storage; });
  return Result<std::vector<StorageInfo>>::of(out);
}

Result<std::vector<Volume>> Client::storage_content(const std::string& node, const std::string& storage,
                                                    const std::string& content, int vmid) {
  Params p;
  if (!content.empty()) p.emplace_back("content", content);
  if (vmid > 0) p.emplace_back("vmid", std::to_string(vmid));
  auto r = get("/nodes/" + net::url_encode(node) + "/storage/" + net::url_encode(storage) + "/content", p);
  if (!r.ok()) return carry<std::vector<Volume>>(r.error);
  std::vector<Volume> out;
  if (r.value.is_array()) {
    for (const json& it : r.value) {
      Volume v;
      v.volid = text(it, "volid");
      v.content = text(it, "content");
      v.format = text(it, "format");
      v.notes = text(it, "notes");
      v.size = num(it, "size");
      v.ctime = static_cast<long long>(num(it, "ctime"));
      v.vmid = static_cast<int>(num(it, "vmid"));
      v.is_protected = num(it, "protected") != 0;
      if (it.contains("verification") && it["verification"].is_object()) v.verification = text(it["verification"], "state");
      out.push_back(v);
    }
  }
  std::sort(out.begin(), out.end(), [](const Volume& a, const Volume& b) {
    if (a.ctime != b.ctime) return a.ctime > b.ctime;
    return a.volid < b.volid;
  });
  return Result<std::vector<Volume>>::of(out);
}

Result<std::string> Client::delete_volume(const std::string& node, const std::string& storage, const std::string& volid) {
  auto r = del("/nodes/" + net::url_encode(node) + "/storage/" + net::url_encode(storage) + "/content/" +
               net::url_encode(volid));
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<std::string> Client::backup(const std::string& node, int vmid, const std::string& storage, const std::string& mode,
                                   const std::string& compress, const std::string& notes, bool protect) {
  Params p = {{"vmid", std::to_string(vmid)}, {"storage", storage}, {"mode", mode}, {"compress", compress}};
  if (!notes.empty()) p.emplace_back("notes-template", notes);
  if (protect) p.emplace_back("protected", "1");
  auto r = post("/nodes/" + net::url_encode(node) + "/vzdump", p);
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<std::string> Client::restore(const std::string& node, const std::string& type, int vmid, const std::string& volid,
                                    const std::string& target_storage, bool force, bool start) {
  Params p = {{"vmid", std::to_string(vmid)}};
  if (type == "lxc") {
    p.emplace_back("ostemplate", volid);
    p.emplace_back("restore", "1");
  } else {
    p.emplace_back("archive", volid);
  }
  if (!target_storage.empty()) p.emplace_back("storage", target_storage);
  if (force) p.emplace_back("force", "1");
  if (start) p.emplace_back("start", "1");
  auto r = post("/nodes/" + net::url_encode(node) + "/" + type, p);
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<std::vector<RrdPoint>> Client::rrd(const std::string& path, const std::string& timeframe, bool max) {
  auto r = get("/" + path + "/rrddata", {{"timeframe", timeframe}, {"cf", max ? "MAX" : "AVERAGE"}});
  if (!r.ok()) return carry<std::vector<RrdPoint>>(r.error);
  return Result<std::vector<RrdPoint>>::of(parse_rrd(r.value));
}

Result<std::vector<Service>> Client::services(const std::string& node) {
  auto r = get("/nodes/" + net::url_encode(node) + "/services");
  if (!r.ok()) return carry<std::vector<Service>>(r.error);
  std::vector<Service> out;
  if (r.value.is_array()) {
    for (const json& it : r.value) {
      Service s;
      s.name = text(it, "service", text(it, "name"));
      s.description = text(it, "desc");
      s.state = text(it, "state");
      s.unit_state = text(it, "unit-state");
      out.push_back(s);
    }
  }
  std::sort(out.begin(), out.end(), [](const Service& a, const Service& b) { return a.name < b.name; });
  return Result<std::vector<Service>>::of(out);
}

Result<std::string> Client::service_action(const std::string& node, const std::string& service, const std::string& action) {
  auto r = post("/nodes/" + net::url_encode(node) + "/services/" + net::url_encode(service) + "/" + action);
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<std::vector<Update>> Client::updates(const std::string& node) {
  auto r = get("/nodes/" + net::url_encode(node) + "/apt/update");
  if (!r.ok()) return carry<std::vector<Update>>(r.error);
  std::vector<Update> out;
  if (r.value.is_array()) {
    for (const json& it : r.value) {
      Update u;
      u.package = text(it, "Package");
      u.old_version = text(it, "OldVersion");
      u.version = text(it, "Version");
      u.title = text(it, "Title");
      out.push_back(u);
    }
  }
  std::sort(out.begin(), out.end(), [](const Update& a, const Update& b) { return a.package < b.package; });
  return Result<std::vector<Update>>::of(out);
}

Result<std::string> Client::refresh_updates(const std::string& node) {
  auto r = post("/nodes/" + net::url_encode(node) + "/apt/update");
  if (!r.ok()) return carry<std::string>(r.error);
  return Result<std::string>::of(upid_of(r.value));
}

Result<std::vector<std::string>> Client::syslog(const std::string& node, int limit) {
  // The newest lines: ask for the tail by starting from a large offset is not possible, so take the
  // journal's last `limit` lines.
  auto r = get("/nodes/" + net::url_encode(node) + "/journal", {{"lastentries", std::to_string(limit)}});
  std::vector<std::string> out;
  if (r.ok() && r.value.is_array()) {
    for (const json& l : r.value) out.push_back(l.is_string() ? l.get<std::string>() : text(l, "t"));
    return Result<std::vector<std::string>>::of(out);
  }
  auto s = get("/nodes/" + net::url_encode(node) + "/syslog", {{"limit", std::to_string(limit)}});
  if (!s.ok()) return carry<std::vector<std::string>>(s.error);
  if (s.value.is_array()) {
    for (const json& l : s.value) out.push_back(text(l, "t"));
  }
  return Result<std::vector<std::string>>::of(out);
}

Result<std::vector<std::string>> Client::cluster_log(int limit) {
  auto r = get("/cluster/log", {{"max", std::to_string(limit)}});
  if (!r.ok()) return carry<std::vector<std::string>>(r.error);
  std::vector<std::string> out;
  if (r.value.is_array()) {
    for (const json& l : r.value) {
      const time_t t = static_cast<time_t>(num(l, "time"));
      char when[32] = "";
      std::tm tm{};
      localtime_r(&t, &tm);
      std::strftime(when, sizeof(when), "%m-%d %H:%M", &tm);
      out.push_back(std::string(when) + " " + text(l, "node") + " " + text(l, "tag") + ": " + text(l, "msg"));
    }
  }
  return Result<std::vector<std::string>>::of(out);
}

Result<ConsoleTicket> Client::termproxy(const std::string& path) {
  auto r = post("/" + path + "/termproxy");
  if (!r.ok()) return carry<ConsoleTicket>(r.error);
  ConsoleTicket t;
  t.port = static_cast<int>(num(r.value, "port"));
  t.ticket = text(r.value, "ticket");
  t.user = text(r.value, "user");
  t.upid = text(r.value, "upid");
  t.path = path;
  return Result<ConsoleTicket>::of(t);
}

Result<ConsoleTicket> Client::vncproxy(const std::string& path) {
  auto r = post("/" + path + "/vncproxy", {{"websocket", "1"}, {"generate-password", "1"}});
  if (!r.ok()) return carry<ConsoleTicket>(r.error);
  ConsoleTicket t;
  t.port = static_cast<int>(num(r.value, "port"));
  t.ticket = text(r.value, "ticket");
  t.user = text(r.value, "user");
  t.upid = text(r.value, "upid");
  t.password = text(r.value, "password");
  t.path = path;
  return Result<ConsoleTicket>::of(t);
}

std::string Client::console_url(const ConsoleTicket& t) const {
  std::string base = base_;
  if (base.rfind("https://", 0) == 0) base = "wss://" + base.substr(8);
  else if (base.rfind("http://", 0) == 0) base = "ws://" + base.substr(7);
  return base + "/api2/json/" + t.path + "/vncwebsocket?port=" + std::to_string(t.port) +
         "&vncticket=" + net::url_encode(t.ticket);
}

}  // namespace proxzero::pve
