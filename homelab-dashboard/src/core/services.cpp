#include "core/services.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <sys/random.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/format.h"
#include "core/truenas_api.h"
#include "core/widget.h"

namespace labdash {

// ---------------------------------------------------------------- storage

std::string services_path() {
  if (const char* env = std::getenv("LABDASH_SERVICES"); env && *env) return env;
  if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) return std::string(xdg) + "/labdash/services.json";
  if (const char* home = std::getenv("HOME"); home && *home) return std::string(home) + "/.config/labdash/services.json";
  return "/tmp/labdash-services.json";
}

bool load_services(const std::string& path, std::vector<json>& out, std::string& error) {
  out.clear();
  std::ifstream in(path);
  if (!in) return true;  // none yet
  std::stringstream ss;
  ss << in.rdbuf();
  const json j = json::parse(ss.str(), nullptr, false, /*ignore_comments=*/true);
  if (j.is_discarded()) {
    error = "services.json is not valid JSON";
    return false;
  }
  const json list = j.is_object() ? j.value("widgets", json::array()) : j;
  if (!list.is_array()) {
    error = "services.json needs a \"widgets\" list";
    return false;
  }
  for (const json& w : list)
    if (w.is_object()) out.push_back(w);
  return true;
}

bool save_services(const std::string& path, const std::vector<json>& services, std::string& error) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path p(path);
  if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
  json doc = {{"_note", "Written by LabDash's Services screen. Services you add by hand go in config.json."},
              {"widgets", services}};
  const std::string text = doc.dump(2) + "\n";
  const std::string tmp = path + ".tmp";
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) {
    error = "Cannot write " + tmp;
    return false;
  }
  ::fchmod(fd, 0600);
  size_t off = 0;
  while (off < text.size()) {
    const ssize_t n = ::write(fd, text.data() + off, text.size() - off);
    if (n <= 0) {
      ::close(fd);
      error = "Cannot write " + tmp;
      return false;
    }
    off += static_cast<size_t>(n);
  }
  ::fsync(fd);
  ::close(fd);
  if (std::rename(tmp.c_str(), path.c_str()) != 0) {
    error = "Cannot replace " + path;
    return false;
  }
  return true;
}

std::string normalize_url(const std::string& typed, const std::string& default_scheme, int default_port) {
  std::string s;
  for (char c : typed)
    if (!std::isspace(static_cast<unsigned char>(c))) s += c;
  if (s.empty()) return s;
  std::string scheme = default_scheme;
  const auto sep = s.find("://");
  if (sep != std::string::npos) {
    scheme = s.substr(0, sep);
    for (char& c : scheme) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    s = s.substr(sep + 3);
  }
  const auto slash = s.find('/');
  std::string host = s.substr(0, slash);
  std::string path = slash == std::string::npos ? "" : s.substr(slash);
  while (!path.empty() && path.back() == '/') path.pop_back();
  const bool v6 = !host.empty() && host.front() == '[';
  const bool has_port = v6 ? host.find("]:") != std::string::npos : host.find(':') != std::string::npos;
  if (!has_port && default_port > 0 && sep == std::string::npos) host += ":" + std::to_string(default_port);
  return scheme + "://" + host + path;
}

std::string field_value(const std::vector<FormField>& form, const std::string& key) {
  for (const FormField& f : form)
    if (f.key == key) return f.value;
  return "";
}

bool field_visible(const std::vector<FormField>& form, const FormField& f) {
  if (f.only_when.empty()) return true;
  const auto eq = f.only_when.find('=');
  return field_value(form, f.only_when.substr(0, eq)) == f.only_when.substr(eq + 1);
}

const std::vector<ServiceKind>& service_kinds() {
  static const std::vector<ServiceKind> k = {
      {"proxmox", "Proxmox VE", "nodes, VMs, containers, storage"},
      {"homeassistant", "Home Assistant", "doors, locks, lights, climate, updates"},
      {"truenas", "TrueNAS", "apps, pools, alerts"},
      {"jellyfin", "Jellyfin", "streams, library, disks"},
      {"wazuh", "Wazuh", "agents, security alerts"},
      {"hermes", "Hermes Agent", "health, chats, jobs"},
  };
  return k;
}

// ---------------------------------------------------------------- shared helpers

namespace {

constexpr const char* kCertAny = "Accept self-signed";
constexpr const char* kCertValid = "Must be valid";

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

// A short name for this device, for naming tokens: "labdash-cardputer".
std::string device_tag() {
  char host[64] = {};
  gethostname(host, sizeof(host) - 1);
  std::string out = "labdash";
  std::string h;
  for (char c : std::string(host))
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '-') h += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (!h.empty()) out += "-" + h.substr(0, 20);
  return out;
}

std::string today() {
  const std::time_t now = std::time(nullptr);
  std::tm t{};
  localtime_r(&now, &t);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &t);
  return buf;
}

FormField text(const std::string& key, const std::string& label, const std::string& value, const std::string& hint,
               const std::string& when = "") {
  FormField f;
  f.key = key, f.label = label, f.value = value, f.hint = hint, f.only_when = when;
  return f;
}
FormField secret(const std::string& key, const std::string& label, const std::string& value, const std::string& when) {
  FormField f = text(key, label, value, "", when);
  f.kind = FormField::Kind::Secret;
  return f;
}
FormField choice(const std::string& key, const std::string& label, std::vector<std::string> options,
                 const std::string& value) {
  FormField f;
  f.key = key, f.label = label, f.kind = FormField::Kind::Choice, f.options = std::move(options);
  f.value = value.empty() ? f.options.front() : value;
  return f;
}
FormField cert_field(const json& existing) {
  return choice("cert", "Certificate", {kCertAny, kCertValid},
                existing.value("verify_tls", false) ? kCertValid : kCertAny);
}

SetupResult failed(const std::string& message) {
  SetupResult r;
  r.status = SetupResult::Status::Failed;
  r.message = message;
  return r;
}

// "user@pam" from "root", keeps a realm the user typed.
std::string pve_user(const std::string& typed) {
  const std::string u = trim(typed);
  return u.find('@') == std::string::npos ? u + "@pam" : u;
}

std::string form_body(const std::vector<std::pair<std::string, std::string>>& kv) {
  std::string out;
  for (const auto& [k, v] : kv) out += (out.empty() ? "" : "&") + k + "=" + url_encode(v);
  return out;
}

// Runs a fresh widget once to see that the saved settings work and to describe what it found.
bool try_widget(Http& http, const json& widget, std::string& summary) {
  WidgetConfig wc;
  wc.type = widget.value("type", std::string());
  wc.name = widget.value("name", wc.type);
  wc.opts = widget;
  std::string err;
  auto w = make_widget(wc, err);
  if (!w) {
    summary = err;
    return false;
  }
  WidgetState s;
  try {
    s = w->fetch(http);
  } catch (const std::exception&) {
    s = error_state("Unexpected answer from the server");
  }
  if (!s.error.empty()) {
    summary = s.error;
    return false;
  }
  summary = s.value + (s.caption.empty() ? "" : " · " + s.caption);
  return true;
}

// The last step of a flow: try the widget, then hand it over.
SetupResult finish_widget(Http& http, const json& widget, const std::string& note) {
  SetupResult res;
  std::string summary;
  if (!try_widget(http, widget, summary)) return failed(summary);
  res.status = SetupResult::Status::Done;
  res.widget = widget;
  res.message = summary + note;
  return res;
}

std::string fmt_value(const json& v) { return v.is_string() ? trim(v.get<std::string>()) : v.dump(); }

std::string pve_message(const HttpResponse& r) {
  if (r.status == 0) return r.error.empty() ? "No answer" : r.error;
  const json j = json::parse(r.body, nullptr, false);
  if (!j.is_discarded() && j.is_object()) {
    if (j.contains("errors") && j["errors"].is_object() && !j["errors"].empty()) {
      return j["errors"].begin().key() + ": " + fmt_value(j["errors"].begin().value());
    }
    if (j.contains("message") && j["message"].is_string()) return trim(j["message"].get<std::string>());
  }
  return describe_failure(r);
}


// ---------------------------------------------------------------- Proxmox

class ProxmoxFlow : public SetupFlow {
 public:
  explicit ProxmoxFlow(Http& http) : http_(http) {}

  std::vector<FormField> fields(const json& e) const override {
    const bool has_token = !e.value("token_id", std::string()).empty();
    return {
        text("url", "Address", e.value("url", std::string()), "192.168.1.10 or pve.lan"),
        choice("mode", "Sign in with", {"Password", "API token"}, has_token ? "API token" : "Password"),
        text("user", "User", "root", "root, or user@pve", "mode=Password"),
        secret("password", "Password", "", "mode=Password"),
        text("token_id", "Token ID", e.value("token_id", std::string()), "user@pam!name", "mode=API token"),
        secret("token_secret", "Secret", e.value("token_secret", std::string()), "mode=API token"),
        cert_field(e),
        text("name", "Name", e.value("name", std::string()), "automatic"),
    };
  }

  SetupResult start(const std::vector<FormField>& form) override {
    url_ = normalize_url(field_value(form, "url"), "https", 8006);
    if (url_.empty()) return failed("Enter the address of your Proxmox server");
    verify_ = field_value(form, "cert") == kCertValid;
    name_ = trim(field_value(form, "name"));
    if (field_value(form, "mode") == "API token") {
      const std::string id = trim(field_value(form, "token_id")), secret = trim(field_value(form, "token_secret"));
      if (id.empty() || secret.empty()) return failed("Enter the token ID and its secret");
      return finish(id, secret, "");
    }
    user_ = pve_user(field_value(form, "user"));
    const std::string password = field_value(form, "password");
    if (user_ == "@pam" || password.empty()) return failed("Enter your Proxmox user and password");

    const HttpResponse r = post("/api2/json/access/ticket", form_body({{"username", user_}, {"password", password}}));
    if (r.status == 401) return failed("Wrong user or password (realm: " + user_.substr(user_.find('@') + 1) + ")");
    json j;
    std::string err;
    if (!parse_json(r, j, err)) return failed(r.status ? pve_message(r) : err);
    const json d = j.value("data", json::object());
    if (d.value("NeedTFA", 0) == 1) {
      challenge_ = d.value("ticket", std::string());
      SetupResult res;
      res.status = SetupResult::Status::NeedCode;
      res.message = "Enter the code from your authenticator app";
      return res;
    }
    return signed_in(d);
  }

  SetupResult submit_code(const std::string& code) override {
    const HttpResponse r = post("/api2/json/access/ticket",
                                form_body({{"username", user_}, {"tfa-challenge", challenge_},
                                           {"password", "totp:" + trim(code)}}));
    if (r.status == 401) return failed("Wrong code");
    json j;
    std::string err;
    if (!parse_json(r, j, err)) return failed(r.status ? pve_message(r) : err);
    return signed_in(j.value("data", json::object()));
  }

 private:
  HttpRequest request(const std::string& method, const std::string& path, const std::string& body) const {
    HttpRequest q;
    q.method = method;
    q.url = join_url(url_, path);
    q.body = body;
    q.verify_tls = verify_;
    q.timeout_ms = 10000;
    if (!body.empty()) q.headers.push_back({"Content-Type", "application/x-www-form-urlencoded"});
    if (!ticket_.empty()) {
      q.headers.push_back({"Cookie", "PVEAuthCookie=" + ticket_});
      q.headers.push_back({"CSRFPreventionToken", csrf_});
    }
    return q;
  }
  HttpResponse post(const std::string& path, const std::string& body) { return http_.request(request("POST", path, body)); }

  SetupResult signed_in(const json& d) {
    ticket_ = d.value("ticket", std::string());
    csrf_ = d.value("CSRFPreventionToken", std::string());
    if (ticket_.empty()) return failed("Proxmox did not sign in");

    // A read-only API token for this device: privilege separated, with the PVEAuditor role.
    const std::string token_name = device_tag();
    const std::string token_path = "/api2/json/access/users/" + url_encode(user_) + "/token/" + token_name;
    std::string full_id, secret, note;
    std::string err;
    if (!create_token(token_path, true, full_id, secret, err)) return failed("Could not create a token: " + err);
    HttpRequest acl = request("PUT", "/api2/json/access/acl",
                              form_body({{"path", "/"}, {"roles", "PVEAuditor"}, {"tokens", full_id}, {"propagate", "1"}}));
    const HttpResponse ar = http_.request(acl);
    if (!ar.ok()) {
      // The user may not hand out roles: give the token the user's own rights instead.
      http_.request(request("DELETE", token_path, ""));
      if (!create_token(token_path, false, full_id, secret, err)) return failed("Could not create a token: " + err);
      note = " (token has your user's rights)";
    }
    SetupResult res = finish(full_id, secret, note);
    if (res.status != SetupResult::Status::Done) http_.request(request("DELETE", token_path, ""));
    return res;
  }

  bool create_token(const std::string& path, bool privsep, std::string& full_id, std::string& secret, std::string& err) {
    const std::string body =
        form_body({{"privsep", privsep ? "1" : "0"}, {"comment", "LabDash on the Cardputer Zero, " + today()}});
    HttpResponse r = post(path, body);
    if (!r.ok() && r.body.find("exists") != std::string::npos) {
      http_.request(request("DELETE", path, ""));  // set up again from this device: replace it
      r = post(path, body);
    }
    json j;
    if (!parse_json(r, j, err)) {
      if (r.status) err = pve_message(r);
      return false;
    }
    const json d = j.value("data", json::object());
    full_id = d.value("full-tokenid", std::string());
    secret = d.value("value", std::string());
    if (full_id.empty() || secret.empty()) {
      err = "unexpected answer";
      return false;
    }
    return true;
  }

  SetupResult finish(const std::string& token_id, const std::string& secret, const std::string& note) {
    json w = {{"type", "proxmox"}, {"url", url_}, {"token_id", token_id}, {"token_secret", secret},
              {"verify_tls", verify_}};
    if (name_.empty()) name_ = cluster_name(token_id, secret);
    w["name"] = name_;
    std::string summary;
    if (!try_widget(http_, w, summary)) return failed(summary);
    SetupResult res;
    res.status = SetupResult::Status::Done;
    res.widget = w;
    res.message = summary + note;
    return res;
  }

  std::string cluster_name(const std::string& token_id, const std::string& secret) {
    HttpRequest q;
    q.url = join_url(url_, "/api2/json/cluster/status");
    q.verify_tls = verify_;
    q.headers.push_back({"Authorization", "PVEAPIToken=" + token_id + "=" + secret});
    json j;
    std::string err;
    if (parse_json(http_.request(q), j, err)) {
      std::string node;
      for (const json& it : j.value("data", json::array())) {
        if (it.value("type", std::string()) == "cluster") return it.value("name", std::string("Proxmox"));
        if (node.empty() && it.value("type", std::string()) == "node") node = it.value("name", std::string());
      }
      if (!node.empty()) return "Proxmox " + node;
    }
    return "Proxmox";
  }

  Http& http_;
  std::string url_, user_, name_, challenge_, ticket_, csrf_;
  bool verify_ = false;
};

// ---------------------------------------------------------------- Home Assistant

class HomeAssistantFlow : public SetupFlow {
 public:
  explicit HomeAssistantFlow(Http& http) : http_(http) {}

  std::vector<FormField> fields(const json& e) const override {
    return {
        text("url", "Address", e.value("url", std::string()), "homeassistant.local"),
        choice("mode", "Sign in with", {"Password", "Token"}, e.contains("token") ? "Token" : "Password"),
        text("user", "User", "", "your HA user name", "mode=Password"),
        secret("password", "Password", "", "mode=Password"),
        secret("token", "Token", e.value("token", std::string()), "mode=Token"),
        cert_field(e),
        text("name", "Name", e.value("name", std::string()), "automatic"),
    };
  }

  SetupResult start(const std::vector<FormField>& form) override {
    url_ = normalize_url(field_value(form, "url"), "http", 8123);
    if (url_.empty()) return failed("Enter the address of Home Assistant");
    verify_ = field_value(form, "cert") == kCertValid;
    name_ = trim(field_value(form, "name"));
    if (field_value(form, "mode") == "Token") {
      const std::string token = trim(field_value(form, "token"));
      if (token.empty()) return failed("Enter a long-lived access token");
      return finish(token);
    }
    const std::string user = trim(field_value(form, "user")), password = field_value(form, "password");
    if (user.empty() || password.empty()) return failed("Enter your Home Assistant user and password");

    // The login flow the HA web page uses.
    json j;
    std::string err;
    const json begin = {{"client_id", kClientId}, {"handler", json::array({"homeassistant", nullptr})},
                        {"redirect_uri", kClientId}};
    HttpResponse r = http_.request(json_post("/auth/login_flow", begin));
    if (!parse_json(r, j, err)) return failed(r.status == 404 ? "No Home Assistant at " + url_ : err);
    flow_id_ = j.value("flow_id", std::string());
    if (flow_id_.empty()) return failed("Home Assistant did not start a sign in");
    return step({{"client_id", kClientId}, {"username", user}, {"password", password}});
  }

  SetupResult submit_code(const std::string& code) override {
    return step({{"client_id", kClientId}, {"code", trim(code)}});
  }

 private:
  static constexpr const char* kClientId = "http://labdash.local/";

  HttpRequest json_post(const std::string& path, const json& body) const {
    HttpRequest q;
    q.method = "POST";
    q.url = join_url(url_, path);
    q.body = body.dump();
    q.verify_tls = verify_;
    q.timeout_ms = 10000;
    q.headers.push_back({"Content-Type", "application/json"});
    return q;
  }

  SetupResult step(const json& body) {
    json j;
    std::string err;
    HttpResponse r = http_.request(json_post("/auth/login_flow/" + flow_id_, body));
    if (!parse_json(r, j, err)) return failed(err);
    const std::string type = j.value("type", std::string());
    if (type == "form") {
      const json errors = j.value("errors", json::object());
      const std::string base = errors.is_object() ? errors.value("base", std::string()) : "";
      if (j.value("step_id", std::string()) == "mfa") {
        SetupResult res;
        res.status = SetupResult::Status::NeedCode;
        res.message = base == "invalid_code" ? "Wrong code, try again" : "Enter the code from your authenticator app";
        return res;
      }
      return failed(base == "invalid_auth" ? "Wrong user name or password" : "Sign in failed: " + base);
    }
    if (type == "abort") return failed("Sign in stopped: " + j.value("reason", std::string("?")));
    if (type != "create_entry") return failed("Unexpected answer from Home Assistant");
    const std::string code = j.value("result", std::string());

    // Code -> short-lived token -> a long-lived token for LabDash.
    HttpRequest q;
    q.method = "POST";
    q.url = join_url(url_, "/auth/token");
    q.verify_tls = verify_;
    q.headers.push_back({"Content-Type", "application/x-www-form-urlencoded"});
    q.body = form_body({{"grant_type", "authorization_code"}, {"code", code}, {"client_id", kClientId}});
    json t;
    if (!parse_json(http_.request(q), t, err)) return failed("Token: " + err);
    const std::string access = t.value("access_token", std::string());
    const std::string refresh = t.value("refresh_token", std::string());
    std::string token;
    const bool made = long_lived_token(access, token, err);
    // The short-lived session is not needed any more.
    q.url = join_url(url_, "/auth/revoke");
    q.body = form_body({{"token", refresh}});
    if (!made) {
      http_.request(q);
      return failed("Could not create a token: " + err);
    }
    http_.request(q);
    return finish(token);
  }

  bool long_lived_token(const std::string& access, std::string& token, std::string& err) {
    auto ws = http_.websocket();
    if (!ws) {
      err = "no websocket";
      return false;
    }
    std::string u = url_;
    if (u.rfind("http", 0) == 0) u = "ws" + u.substr(4);  // http -> ws, https -> wss
    if (!ws->open(join_url(u, "/api/websocket"), verify_, 8000, err)) return false;
    std::string msg;
    auto next = [&](json& out) {
      if (!ws->recv_text(msg, 10000, err)) return false;
      out = json::parse(msg, nullptr, false);
      return !out.is_discarded();
    };
    json m;
    if (!next(m) || m.value("type", std::string()) != "auth_required") {
      if (err.empty()) err = "unexpected websocket answer";
      return false;
    }
    ws->send_text(json({{"type", "auth"}, {"access_token", access}}).dump(), err);
    if (!next(m) || m.value("type", std::string()) != "auth_ok") {
      if (err.empty()) err = "websocket sign in failed";
      return false;
    }
    const json ask = {{"id", 1}, {"type", "auth/long_lived_access_token"},
                      {"client_name", "LabDash (" + device_tag() + ", " + today() + ")"}, {"lifespan", 3650}};
    if (!ws->send_text(ask.dump(), err)) return false;
    for (;;) {
      if (!next(m)) return false;
      if (m.value("id", 0) != 1) continue;
      if (!m.value("success", false)) {
        err = m.contains("error") ? m["error"].value("message", std::string("refused")) : "refused";
        return false;
      }
      token = m.value("result", std::string());
      ws->close();
      return !token.empty();
    }
  }

  SetupResult finish(const std::string& token) {
    std::vector<std::pair<std::string, std::string>> auth = {{"Authorization", "Bearer " + token}};
    HttpRequest q;
    q.url = join_url(url_, "/api/config");
    q.verify_tls = verify_;
    q.headers = auth;
    json cfg;
    std::string err;
    if (!parse_json(http_.request(q), cfg, err)) return failed(err);
    q.url = join_url(url_, "/api/states");
    q.timeout_ms = 20000;
    json states;
    if (!parse_json(http_.request(q), states, err)) return failed(err);

    SetupResult res;
    res.status = SetupResult::Status::Done;
    if (name_.empty()) name_ = cfg.value("location_name", std::string("Home Assistant"));
    res.widget = {{"type", "homeassistant"}, {"name", name_}, {"url", url_}, {"token", token}, {"verify_tls", verify_}};
    if (states.is_array()) {
      for (const json& e : states) {
        EntityInfo info;
        info.id = e.value("entity_id", std::string());
        const json attrs = e.value("attributes", json::object());
        info.name = attrs.value("friendly_name", info.id);
        info.state = e.value("state", std::string());
        const std::string unit = attrs.value("unit_of_measurement", std::string());
        if (!unit.empty()) info.state += " " + unit;
        res.entities.push_back(info);
      }
    }
    res.message = "Home Assistant " + cfg.value("version", std::string()) + " · " +
                  std::to_string(res.entities.size()) + " entities";
    return res;
  }

  Http& http_;
  std::string url_, name_, flow_id_;
  bool verify_ = false;
};

// ---------------------------------------------------------------- TrueNAS

class TrueNasFlow : public SetupFlow {
 public:
  explicit TrueNasFlow(Http& http) : http_(http) {}

  std::vector<FormField> fields(const json& e) const override {
    return {
        text("url", "Address", e.value("url", std::string()), "truenas.local or 192.168.1.30"),
        choice("mode", "Sign in with", {"Password", "API key"}, e.contains("api_key") ? "API key" : "Password"),
        text("user", "User", e.value("username", std::string("truenas_admin")), "truenas_admin"),
        secret("password", "Password", "", "mode=Password"),
        secret("api_key", "API key", e.value("api_key", std::string()), "mode=API key"),
        cert_field(e),
        text("name", "Name", e.value("name", std::string()), "automatic"),
    };
  }

  SetupResult start(const std::vector<FormField>& form) override {
    url_ = normalize_url(field_value(form, "url"), "https", 0);
    if (url_.empty()) return failed("Enter the address of your TrueNAS");
    verify_ = field_value(form, "cert") == kCertValid;
    name_ = trim(field_value(form, "name"));
    user_ = trim(field_value(form, "user"));
    if (field_value(form, "mode") == "API key") {
      const std::string key = trim(field_value(form, "api_key"));
      if (key.empty()) return failed("Enter the API key");
      return finish(key);
    }
    const std::string password = field_value(form, "password");
    if (user_.empty() || password.empty()) return failed("Enter your TrueNAS user and password");
    api_ = std::make_unique<TrueNasApi>(http_.websocket());
    std::string err;
    if (!api_->connect(url_, verify_, err)) return failed(err);
    const auto login = api_->login_password(user_, password, err);
    if (login == TrueNasApi::Login::NeedOtp) {
      SetupResult res;
      res.status = SetupResult::Status::NeedCode;
      res.message = "Enter the code from your authenticator app";
      return res;
    }
    if (login != TrueNasApi::Login::Ok) return failed(err);
    return make_key();
  }

  SetupResult submit_code(const std::string& code) override {
    std::string err;
    if (!api_ || !api_->connected()) return failed("The connection closed, try again");
    if (api_->login_otp(trim(code), err) != TrueNasApi::Login::Ok) return failed(err.empty() ? "Wrong code" : err);
    return make_key();
  }

 private:
  SetupResult make_key() {
    std::string err;
    json r;
    const json p = json::array({{{"name", "LabDash " + device_tag() + " " + today()}, {"username", user_}}});
    if (!api_->call("api_key.create", p, r, err)) {
      api_->close();
      return failed("Could not create an API key: " + err);
    }
    api_->close();
    const std::string key = r.is_object() ? r.value("key", std::string()) : "";
    if (key.empty()) return failed("TrueNAS did not return a key");
    return finish(key);
  }

  SetupResult finish(const std::string& key) {
    json w = {{"type", "truenas"}, {"url", url_}, {"username", user_}, {"api_key", key}, {"verify_tls", verify_}};
    if (name_.empty()) {
      // The host name, from one short session.
      TrueNasApi probe(http_.websocket());
      std::string err;
      json info;
      if (probe.connect(url_, verify_, err) && probe.login_api_key(user_, key, err) == TrueNasApi::Login::Ok &&
          probe.call("system.info", json::array(), info, err) && info.is_object()) {
        name_ = info.value("hostname", std::string());
      }
      probe.close();
      if (name_.empty()) name_ = "TrueNAS";
    }
    w["name"] = name_;
    std::string summary;
    if (!try_widget(http_, w, summary)) return failed(summary);
    SetupResult res;
    res.status = SetupResult::Status::Done;
    res.widget = w;
    res.message = summary;
    return res;
  }

  Http& http_;
  std::unique_ptr<TrueNasApi> api_;
  std::string url_, user_, name_;
  bool verify_ = false;
};

// ---------------------------------------------------------------- Jellyfin

class JellyfinFlow : public SetupFlow {
 public:
  explicit JellyfinFlow(Http& http) : http_(http) {}

  std::vector<FormField> fields(const json& e) const override {
    return {
        text("url", "Address", e.value("url", std::string()), "jellyfin.lan or 192.168.1.20"),
        choice("mode", "Sign in with", {"Password", "API key"}, e.contains("token") ? "API key" : "Password"),
        text("user", "User", "", "an administrator", "mode=Password"),
        secret("password", "Password", "", "mode=Password"),
        secret("token", "API key", e.value("token", std::string()), "mode=API key"),
        cert_field(e),
        text("name", "Name", e.value("name", std::string()), "automatic"),
    };
  }

  SetupResult start(const std::vector<FormField>& form) override {
    url_ = normalize_url(field_value(form, "url"), "http", 8096);
    if (url_.empty()) return failed("Enter the address of Jellyfin");
    verify_ = field_value(form, "cert") == kCertValid;
    name_ = trim(field_value(form, "name"));
    if (field_value(form, "mode") == "API key") {
      const std::string key = trim(field_value(form, "token"));
      if (key.empty()) return failed("Enter an API key (Dashboard > API Keys)");
      return finish(key, "");
    }
    const std::string user = trim(field_value(form, "user"));
    if (user.empty()) return failed("Enter your Jellyfin user and password");
    json j;
    std::string err;
    const json login = {{"Username", user}, {"Pw", field_value(form, "password")}};
    const HttpResponse r = http_.request(request("POST", "/Users/AuthenticateByName", "", login.dump()));
    if (r.status == 401) return failed("Wrong user name or password");
    if (!parse_json(r, j, err)) return failed(r.status == 404 ? "No Jellyfin at " + url_ : err);
    const std::string session = fmt::str(j, "AccessToken");
    if (session.empty()) return failed("Jellyfin did not sign in");
    const bool admin = fmt::flag(j.value("User", json::object()).value("Policy", json::object()), "IsAdministrator");
    // Without administrator rights there are no API keys: keep the session of this sign-in.
    if (!admin) return finish(session, " (your own streams only: not an administrator)");

    const std::string app = "LabDash (" + device_tag() + ")";
    std::string key;
    const HttpResponse made = http_.request(request("POST", "/Auth/Keys?app=" + url_encode(app), session, ""));
    if (made.ok()) {
      // Newer versions answer with the key; older ones say nothing, and it is the last in the list.
      if (parse_json(made, j, err)) key = fmt::str(j, "AccessToken");
      if (key.empty() && parse_json(http_.request(request("GET", "/Auth/Keys", session, "")), j, err)) {
        std::string newest;
        for (const json& k : j.value("Items", json::array())) {
          if (fmt::str(k, "AppName") != app || fmt::str(k, "DateCreated") < newest) continue;
          newest = fmt::str(k, "DateCreated");
          key = fmt::str(k, "AccessToken");
        }
      }
    }
    http_.request(request("POST", "/Sessions/Logout", session, ""));
    if (key.empty()) return failed("Could not create an API key: " + (made.ok() ? err : describe_failure(made)));
    return finish(key, "");
  }

  SetupResult submit_code(const std::string&) override { return failed("Jellyfin has no codes"); }

 private:
  HttpRequest request(const std::string& method, const std::string& path, const std::string& token, const std::string& body) const {
    HttpRequest q;
    q.method = method;
    q.url = join_url(url_, path);
    q.body = body;
    q.verify_tls = verify_;
    q.timeout_ms = 10000;
    std::string auth = "MediaBrowser Client=\"LabDash\", Device=\"Cardputer Zero\", DeviceId=\"" + device_tag() + "\", Version=\"1\"";
    if (!token.empty()) auth += ", Token=\"" + token + "\"";
    q.headers.push_back({"Authorization", auth});
    if (!body.empty()) q.headers.push_back({"Content-Type", "application/json"});
    return q;
  }

  SetupResult finish(const std::string& token, const std::string& note) {
    if (name_.empty()) {
      json j;
      std::string err;
      if (parse_json(http_.request(request("GET", "/System/Info/Public", "", "")), j, err)) name_ = fmt::str(j, "ServerName");
      if (name_.empty()) name_ = "Jellyfin";
    }
    return finish_widget(http_, {{"type", "jellyfin"}, {"name", name_}, {"url", url_}, {"token", token}, {"verify_tls", verify_}}, note);
  }

  Http& http_;
  std::string url_, name_;
  bool verify_ = false;
};

// ---------------------------------------------------------------- Wazuh

// Wazuh has no lasting tokens. LabDash makes its own read-only users instead, with a random
// password: one in the server API (role "readonly") and one in the indexer (it may read the alert
// and vulnerability indices and nothing else). The passwords typed here are not kept.
class WazuhFlow : public SetupFlow {
 public:
  explicit WazuhFlow(Http& http) : http_(http) {}

  std::vector<FormField> fields(const json& e) const override {
    return {
        text("url", "Address", e.value("url", std::string()), "wazuh.lan or 192.168.1.50"),
        choice("mode", "Account", {"Make a read-only one", "Use this one"}, ""),
        text("user", "API user", "wazuh", "wazuh"),
        secret("password", "API passw.", "", ""),
        text("iuser", "Indexer user", "admin", "admin"),
        secret("ipassword", "Indexer pw", "", ""),
        text("iurl", "Indexer", e.value("indexer_url", std::string()), "same address, port 9200"),
        cert_field(e),
        text("name", "Name", e.value("name", std::string()), "automatic"),
    };
  }

  SetupResult start(const std::vector<FormField>& form) override {
    url_ = normalize_url(field_value(form, "url"), "https", 55000);
    if (url_.empty()) return failed("Enter the address of your Wazuh server");
    verify_ = field_value(form, "cert") == kCertValid;
    std::string user = trim(field_value(form, "user")), password = field_value(form, "password");
    std::string iuser = trim(field_value(form, "iuser")), ipassword = field_value(form, "ipassword");
    if (user.empty() || password.empty()) return failed("Enter the user and password of the Wazuh API");
    const bool own = field_value(form, "mode") != "Use this one";
    const bool indexer = !iuser.empty() && !ipassword.empty();
    iurl_ = normalize_url(field_value(form, "iurl"), "https", 9200);
    if (iurl_.empty()) iurl_ = other_port(url_, 9200);

    // Look at both sign-ins before anything is created.
    HttpRequest a = request("POST", url_, "/security/user/authenticate?raw=true", "");
    a.basic_user = user, a.basic_pass = password;
    const HttpResponse r = http_.request(a);
    if (r.status == 401) return failed("Wrong API user or password");
    if (!r.ok()) return failed(describe_failure(r));
    jwt_ = trim(r.body);
    if (indexer) {
      const HttpResponse i = http_.request(indexer_request("GET", "/", iuser, ipassword, ""));
      if (i.status == 401) return failed("Wrong indexer user or password");
      if (!i.ok()) return failed("Indexer: " + describe_failure(i) + ". Empty its password to skip alerts");
    }

    std::string err;
    if (own) {
      const std::string name = device_tag(), secret = random_password();
      if (secret.empty()) return failed("No random numbers");
      if (!make_api_user(name, secret, err)) return failed("Could not create a user: " + err);
      if (indexer && !make_indexer_user(name, secret, iuser, ipassword, err)) return failed("Indexer user: " + err);
      user = iuser = name;
      password = ipassword = secret;
    }
    std::string name = trim(field_value(form, "name"));
    json w = {{"type", "wazuh"}, {"name", name.empty() ? "Wazuh" : name}, {"url", url_}, {"username", user},
              {"password", password}, {"verify_tls", verify_}};
    if (indexer) w["indexer_url"] = iurl_, w["indexer_username"] = iuser, w["indexer_password"] = ipassword;
    return finish_widget(http_, w, indexer ? "" : " (no indexer, so no alerts)");
  }

  SetupResult submit_code(const std::string&) override { return failed("Wazuh has no codes"); }

 private:
  // "https://wazuh.lan:55000/x" -> "https://wazuh.lan:9200"
  static std::string other_port(const std::string& url, int port) {
    const size_t host = url.find("://") + 3;
    std::string h = url.substr(host, url.find('/', host) - host);
    const size_t colon = h.rfind(':');
    if (colon != std::string::npos && h.find(']', colon) == std::string::npos) h = h.substr(0, colon);
    return url.substr(0, host) + h + ":" + std::to_string(port);
  }

  // Wazuh asks for upper and lower case, a digit and a symbol.
  static std::string random_password() {
    static const char kChars[] = "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789-.";
    unsigned char raw[28];
    if (getrandom(raw, sizeof(raw), 0) != static_cast<ssize_t>(sizeof(raw))) return "";
    std::string out;
    for (unsigned char c : raw) out += kChars[c % (sizeof(kChars) - 1)];
    return out + "aZ7.";
  }

  HttpRequest request(const std::string& method, const std::string& base, const std::string& path, const std::string& body) const {
    HttpRequest q;
    q.method = method;
    q.url = join_url(base, path);
    q.body = body;
    q.verify_tls = verify_;
    q.timeout_ms = 15000;
    if (!body.empty()) q.headers.push_back({"Content-Type", "application/json"});
    return q;
  }
  HttpRequest indexer_request(const std::string& method, const std::string& path, const std::string& user,
                              const std::string& password, const std::string& body) const {
    HttpRequest q = request(method, iurl_, path, body);
    q.basic_user = user, q.basic_pass = password;
    return q;
  }

  // The API answers 200 with "error" set when a request did nothing.
  bool api(const std::string& method, const std::string& path, const json& body, json& items, std::string& err) {
    HttpRequest q = request(method, url_, path, body.is_null() ? "" : body.dump());
    q.headers.push_back({"Authorization", "Bearer " + jwt_});
    const HttpResponse r = http_.request(q);
    const json j = json::parse(r.body, nullptr, false);
    items = fmt::at_path(j.is_discarded() ? json() : j, "data.affected_items");
    if (r.ok() && fmt::num(j, "error") == 0) return true;
    const json why = fmt::at_path(j.is_discarded() ? json() : j, "data.failed_items.0.error.message");
    err = why.is_string() ? why.get<std::string>() : fmt::str(j, "detail", r.ok() ? "refused" : describe_failure(r));
    return false;
  }

  bool make_api_user(const std::string& name, const std::string& password, std::string& err) {
    json items;
    std::string role, id;
    if (!api("GET", "/security/roles?limit=500", nullptr, items, err)) return false;
    for (const json& x : items.is_array() ? items : json::array())
      if (fmt::str(x, "name") == "readonly") role = fmt::text(x.value("id", json()));
    if (role.empty()) {
      err = "no role \"readonly\"";
      return false;
    }
    if (!api("GET", "/security/users?limit=500", nullptr, items, err)) return false;
    for (const json& x : items.is_array() ? items : json::array())
      if (fmt::str(x, "username") == name) id = fmt::text(x.value("id", json()));
    if (!id.empty()) {  // set up again from this device: a new password for the same user
      return api("PUT", "/security/users/" + id, {{"password", password}}, items, err);
    }
    if (!api("POST", "/security/users", {{"username", name}, {"password", password}}, items, err)) return false;
    const json new_id = fmt::at_path(items, "0.id");
    if (!new_id.is_number()) {
      err = "unexpected answer";
      return false;
    }
    id = fmt::text(new_id);
    if (api("POST", "/security/users/" + id + "/roles?role_ids=" + role, nullptr, items, err)) return true;
    json ignored;
    std::string e2;
    api("DELETE", "/security/users?user_ids=" + id, nullptr, ignored, e2);
    return false;
  }

  bool make_indexer_user(const std::string& name, const std::string& password, const std::string& admin,
                         const std::string& admin_password, std::string& err) {
    const json role = {{"description", "LabDash: read alerts and vulnerabilities"},
                       {"cluster_permissions", {"cluster_composite_ops_ro"}},
                       {"index_permissions",
                        json::array({{{"index_patterns", {"wazuh-alerts-*", "wazuh-findings-v5-*", "wazuh-states-vulnerabilities*"}},
                                      {"allowed_actions", {"read"}}}})}};
    const json user = {{"password", password}, {"description", "LabDash on the Cardputer Zero"},
                       {"opendistro_security_roles", {"labdash_read"}}};
    HttpResponse r = http_.request(indexer_request("PUT", "/_plugins/_security/api/roles/labdash_read", admin, admin_password, role.dump()));
    if (r.ok()) {
      r = http_.request(indexer_request("PUT", "/_plugins/_security/api/internalusers/" + url_encode(name), admin, admin_password, user.dump()));
      if (r.ok()) return true;
    }
    const json j = json::parse(r.body, nullptr, false);
    err = r.status == 403 ? iurl_ + " needs an administrator" : fmt::str(j, "message", describe_failure(r));
    return false;
  }

  Http& http_;
  std::string url_, iurl_, jwt_;
  bool verify_ = false;
};

// ---------------------------------------------------------------- Hermes Agent

class HermesFlow : public SetupFlow {
 public:
  explicit HermesFlow(Http& http) : http_(http) {}

  std::vector<FormField> fields(const json& e) const override {
    return {
        text("url", "Address", e.value("url", std::string()), "hermes.lan or 192.168.1.60"),
        secret("api_key", "API key", e.value("api_key", std::string()), ""),
        cert_field(e),
        text("name", "Name", e.value("name", std::string()), "automatic"),
    };
  }

  SetupResult start(const std::vector<FormField>& form) override {
    const std::string url = normalize_url(field_value(form, "url"), "http", 8642);
    const std::string key = trim(field_value(form, "api_key"));
    if (url.empty()) return failed("Enter the address of Hermes Agent");
    if (key.empty()) return failed("Enter API_SERVER_KEY from ~/.hermes/.env");
    const std::string name = trim(field_value(form, "name"));
    return finish_widget(http_, {{"type", "hermes"}, {"name", name.empty() ? "Hermes" : name}, {"url", url}, {"api_key", key},
                                 {"verify_tls", field_value(form, "cert") == kCertValid}}, "");
  }

  SetupResult submit_code(const std::string&) override { return failed("Hermes has no codes"); }

 private:
  Http& http_;
};

}  // namespace

std::unique_ptr<SetupFlow> make_setup_flow(const std::string& type, Http& http) {
  if (type == "proxmox") return std::make_unique<ProxmoxFlow>(http);
  if (type == "homeassistant") return std::make_unique<HomeAssistantFlow>(http);
  if (type == "truenas") return std::make_unique<TrueNasFlow>(http);
  if (type == "jellyfin") return std::make_unique<JellyfinFlow>(http);
  if (type == "wazuh") return std::make_unique<WazuhFlow>(http);
  if (type == "hermes") return std::make_unique<HermesFlow>(http);
  return nullptr;
}

}  // namespace labdash
