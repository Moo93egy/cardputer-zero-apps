// Access from home: tells this Zero's Tailscale which networks and machines it leads to, and takes exactly that back.
// Nothing else of Tailscale's settings is ever written, so its own connection stays as it is.
#include <algorithm>

#include "core/log.h"
#include "daemon/store.h"
#include "router/router.h"

namespace zerorouter {
using nlohmann::json;
using namespace net;
namespace {
constexpr int64_t kLookMs = 2000;

std::vector<std::string> texts(const json& j, const char* key) {
  std::vector<std::string> v;
  if (j.contains(key) && j[key].is_array()) for (const auto& s : j[key]) if (s.is_string()) v.push_back(s);
  return v;
}
bool in(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }
std::string joined(const std::vector<std::string>& v) {
  std::string t;
  for (const auto& s : v) t += (t.empty() ? "" : ",") + s;
  return t;
}
std::string time_left(int64_t s) {
  const int64_t m = std::max<int64_t>(1, (s + 59) / 60);
  if (m < 60) return std::to_string(m) + " min";
  if (m >= 48 * 60) return std::to_string((m + 1439) / 1440) + " days";
  return std::to_string(m / 60) + " h" + (m % 60 ? " " + std::to_string(m % 60) + " min" : "");
}
}  // namespace

void Router::load_remote(bool same_start) {
  const json j = store::load(dir_.state, "remote");
  if (!j.is_object()) return;
  remote_.on = j.value("on", false) && on_ && (same_start || config_.remote.keep);
  remote_.since = j.value("since", int64_t{0}), remote_.until = j.value("until", int64_t{0}), remote_.ours = texts(j, "ours");
}

void Router::save_remote() {
  store::save(dir_.state, "remote", {{"on", remote_.on}, {"since", remote_.since}, {"until", remote_.until}, {"ours", remote_.ours}});
}

// A Zero without a clock of its own starts in the past. Until the time is right, a limit can't be kept, so nothing is open.
bool Router::remote_open() const {
  const int64_t now = env_.unix_time();
  return on_ && remote_.on && (!remote_.until || (now >= remote_.since - 60 && now < remote_.until));
}

void Router::switch_remote(bool on, const std::string& why) {
  if (on == remote_.on && !on) return;
  remote_.on = on, remote_.since = env_.unix_time(), remote_.until = on && config_.remote.hours ? remote_.since + config_.remote.hours * int64_t{3600} : 0;
  remote_.next = 0, remote_.error.clear();
  save_remote();
  note("remote", why);
}

void Router::look_at_tailscale() {
  Tail t;
  std::string text;
  const int code = env_.tailscale ? env_.tailscale("GET", "status?peers=false", "", text) : 0;
  const json j = code == 200 ? json::parse(text, nullptr, false) : json();
  if (j.is_object()) {
    const json self = j.value("Self", json::object());
    t.state = j.value("BackendState", ""), t.port = j.value("TUN", true), t.name = self.is_object() ? self.value("DNSName", "") : "";
    while (!t.name.empty() && t.name.back() == '.') t.name.pop_back();
    uint32_t v = 0;
    if (self.is_object()) {
      for (const auto& a : texts(self, "TailscaleIPs")) if (t.ip.empty() && ip_from_text(a, v)) t.ip = a;
      t.led = texts(self, "AllowedIPs"), t.ends = self.value("KeyExpiry", "");
    }
  }
  tail_ = t;
}

// Compares what Tailscale is told with what it should be told. Only the list of routes is written, and in it only our own ones.
bool Router::tell_tailscale(const std::vector<std::string>& want) {
  std::string text;
  const auto prefs = [&](const std::string& body) -> json {
    const int code = env_.tailscale ? env_.tailscale(body.empty() ? "GET" : "PATCH", "prefs", body, text) : 0;
    remote_.denied = code == 403;
    json j = code == 200 ? json::parse(text, nullptr, false) : json();
    if (!j.is_object()) remote_.error = code == 0 ? "Tailscale does not answer" : code == 403 ? "" : "Tailscale: " + text.substr(0, std::min<size_t>(text.find('\n'), 120));
    return j;
  };
  const json have = prefs("");
  if (!have.is_object()) return false;
  const std::vector<std::string> now = texts(have, "AdvertiseRoutes");
  std::vector<std::string> next, ours;
  for (const auto& r : now) if (!in(remote_.ours, r) || in(want, r)) next.push_back(r);
  for (const auto& r : want) {
    // What the person told Tailscale themselves is not ours to take back.
    if (!in(now, r)) next.push_back(r), ours.push_back(r);
    else if (in(remote_.ours, r)) ours.push_back(r);
  }
  remote_.error.clear(), remote_.command = "sudo tailscale set --advertise-routes=" + joined(next);
  if (next == now) {
    if (ours != remote_.ours) remote_.ours = ours, save_remote();
    return true;
  }
  // Written down first, so that a crash can't leave something behind that nobody remembers.
  const std::vector<std::string> before = remote_.ours;
  for (const auto& r : ours) if (!in(remote_.ours, r)) remote_.ours.push_back(r);
  save_remote();
  if (!prefs(json{{"AdvertiseRoutes", next}, {"AdvertiseRoutesSet", true}}.dump()).is_object()) {
    if (remote_.denied) remote_.ours = before, save_remote();
    return false;
  }
  remote_.ours = ours;
  save_remote();
  log::info("Tailscale leads to: %s", joined(next).c_str());
  return true;
}

void Router::apply_remote() {
  const int64_t now = env_.now_ms();
  if (remote_.on && remote_.until && env_.unix_time() >= remote_.until) switch_remote(false, "Access from home closed: the time is up");
  // Nobody is led here before the firewall stands.
  const bool open = remote_open() && rules_error_.empty();
  if (!open && remote_.ours.empty()) return;
  const std::vector<std::string> want = open ? remote_routes(config_) : std::vector<std::string>{};
  const std::string token = joined(want) + (open ? "+" : "-");
  if (token == remote_.token && now < remote_.next) return;
  remote_.token = token, remote_.next = now + kLookMs;
  // Without a route to give and nothing to take back, Tailscale's settings are not even read.
  if (!want.empty() || !remote_.ours.empty()) tell_tailscale(want) || !remote_.denied ? void() : log::warn("Tailscale does not let us change its routes");
  else remote_.denied = false, remote_.error.clear();
  if (open) look_at_tailscale();
}

json Router::remote_short() const {
  const bool open = remote_open();
  const int64_t left = open && remote_.until ? remote_.until - env_.unix_time() : 0;
  return {{"on", remote_.on}, {"open", open}, {"left", left}, {"left_text", !open ? "" : remote_.until ? time_left(left) : "until you switch it off"}};
}

json Router::remote_state() {
  if (!remote_open()) look_at_tailscale();
  json j = remote_short();
  const bool open = j["open"];
  int waiting = 0, ready = 0;
  bool routes = false;
  json list = json::array();
  std::vector<std::string> wanted;
  for (const auto& s : config_.remote.shares) {
    const auto m = std::find_if(config_.machines.begin(), config_.machines.end(), [&](const Machine& x) { return x.ip == s.ip; });
    std::string name = m != config_.machines.end() && !m->name.empty() ? m->name : s.ip, reach, route;
    if (s.port) {
      reach = (tail_.ip.empty() ? "the Zero" : tail_.ip) + ":" + std::to_string(s.at) + (s.udp ? " (UDP)" : "");
      name += ", port " + std::to_string(s.port);
    } else {
      Config one;
      one.networks = config_.networks, one.remote.shares = {s};
      const auto r = remote_routes(one);
      route = r.empty() ? "" : r[0], reach = s.net ? route : route.substr(0, route.find('/')), routes = true;
      if (s.net) for (const auto& n : config_.networks) if (n.id == s.net) name = n.name;
    }
    const bool good = open && tail_.state == "Running" && (route.empty() || in(tail_.led, route));
    (good ? ready : waiting)++;
    list.push_back({{"net", s.net}, {"ip", s.ip}, {"port", s.port}, {"udp", s.udp}, {"at", s.at}, {"name", name}, {"reach", reach}, {"ready", good}});
  }
  std::string step, text;
  if (config_.remote.shares.empty()) step = "choose", text = "Choose what to share first";
  else if (tail_.state.empty()) step = "install", text = "Tailscale is not installed or not running";
  else if (tail_.state != "Running") step = "login", text = tail_.state == "Stopped" ? "Tailscale is switched off" : "Tailscale is not signed in";
  else if (!tail_.port) step = "error", text = "Tailscale runs without a network port of its own";
  else if (!on_) step = "router", text = "The router is off";
  else if (!remote_.on) step = "off", text = "Closed";
  else if (!open) step = "clock", text = rules_error_.empty() ? "Waits until the Zero knows the time" : "Waits for the firewall";
  else if (!remote_.error.empty()) step = "error", text = remote_.error;
  else if (remote_.denied) step = "allow", text = "Tailscale needs one command from you";
  else if (waiting) step = "approve", text = "Approve it on Tailscale's page";
  else step = "ready", text = "Open";
  j.update({{"ok", true}, {"step", step}, {"text", text}, {"shares", list}, {"ready", ready}, {"name", tail_.name}, {"ip", tail_.ip}, {"routes", routes}, {"command", remote_.command}, {"key_ends", tail_.ends.substr(0, 10)}});
  return j;
}

}  // namespace zerorouter
