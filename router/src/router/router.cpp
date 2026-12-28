#include "router/router.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <sstream>

#include "core/log.h"
#include "daemon/store.h"
#include "web/auth.h"

namespace zerorouter {
using nlohmann::json;
using namespace net;
namespace {
#include "router/makers.inc"

// Our routing rules: what comes from a machine follows the normal routes, but never the Zero's own way to the internet.
// Without them, machines would slip out over the Zero's Wi-Fi. The numbers lie before Tailscale's (5210 and up).
constexpr const char *kRuleNear = "5100", *kRuleOut = "5101", *kTable = "2050", *kProto = "186";
constexpr const char* kForward = "/proc/sys/net/ipv4/ip_forward";
constexpr int64_t kCheckMs = 30000;

std::string maker_of(const std::string& mac) {
  uint8_t m[6];
  if (!mac_to_bytes(mac, m)) return "";
  const uint32_t p = static_cast<uint32_t>(m[0]) << 16 | static_cast<uint32_t>(m[1]) << 8 | m[2];
  const auto* end = kPrefixes + sizeof(kPrefixes) / sizeof(kPrefixes[0]);
  const auto* it = std::lower_bound(kPrefixes, end, p, [](const auto& a, uint32_t v) { return a.prefix < v; });
  return it != end && it->prefix == p ? kMakers[it->maker] : "";
}
std::string first_line(const std::string& s) { return s.substr(0, s.find('\n')); }
json bad(const std::string& e) { return {{"ok", false}, {"error", e}}; }

int listen_on(int port) {
  const int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  const int yes = 1;
  sockaddr_in a{};
  a.sin_family = AF_INET, a.sin_port = htons(static_cast<uint16_t>(port));
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
  if (fd >= 0 && bind(fd, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) == 0 && listen(fd, 16) == 0) return fd;
  const int e = errno;
  if (fd >= 0) close(fd);
  errno = e;
  return -1;
}
}  // namespace

Router::Router(Env env, Folders folders) : env_(std::move(env)), dir_(std::move(folders)) {
  try {
    if (const json j = store::load(dir_.state, "config"); j.is_object()) config_ = from_json(j);
    if (const std::string e = check(config_); !e.empty()) throw std::runtime_error(e);
  } catch (const std::exception& e) {
    log::error("config.json: %s", e.what());
    config_ = {};
  }
  const auto was_on = [](const json& j) { return j.is_object() && j.value("on", false); };
  const json now = store::load(dir_.run, "on");
  // After a restart of the Zero the router is off, unless the person wants it to start by itself.
  if (was_on(now) || (config_.boot && !now.is_object() && was_on(store::load(dir_.state, "on")))) {
    live_.forwarding_before = now.is_object() && now.value("forwarding_before", false);
    dyn_undo_ = now.is_object() ? now.value("undo", "") : "";
    if (!now.is_object()) live_.forwarding_before = env_.read(kForward) == "1";
    on_ = true;
  }
}

Router::~Router() {
  if (on_) clean();
}

int Router::run(const std::vector<std::string>& argv, const std::string& in, std::string& out) { return env_.run(argv, in, out); }
bool Router::ran(const std::vector<std::string>& argv, const std::string& in) {
  std::string out;
  return run(argv, in, out) == 0;
}

void Router::save_config() {
  if (!store::save(dir_.state, "config", to_json(config_))) log::error("could not save the settings");
}

void Router::switch_to(bool on) {
  if (on == on_) return;
  on_ = on;
  log::info("switched %s", on ? "on" : "off");
  if (on) {
    live_.forwarding_before = env_.read(kForward) == "1";
    watch_.clear();
  } else {
    clean();
  }
  store::save(dir_.run, "on", {{"on", on}, {"forwarding_before", live_.forwarding_before}});
  store::save(dir_.state, "on", {{"on", on}});
}

// Takes everything back. Passing packets on stops first, the firewall goes last.
void Router::clean() {
  if (!live_.forwarding_before) env_.write(kForward, "0");
  names_server_.stop(), web_.stop();
  if (!dyn_undo_.empty()) {
    std::string out;
    vtysh(dyn_undo_, out);
  }
  if (env_.real) {
    for (const auto* p : {kRuleNear, kRuleOut}) for (int i = 0; i < 40 && ran({"ip", "rule", "del", "pref", p}); ++i) {}
    ran({"ip", "route", "flush", "table", kTable});
    ran({"ip", "route", "flush", "proto", kProto});
    const std::string out = iface_of(config_.out.port, names_);
    for (const uint32_t a : extra_) ran({"ip", "addr", "del", ip_to_text(a) + "/32", "dev", out});
    for (const auto& n : config_.networks) if (n.limit) ran({"tc", "qdisc", "del", "dev", bridge_of(n), "root"});
    ran({"nft", "-f", "-"}, "table inet zerorouter\ndelete table inet zerorouter\n");
  }
  extra_.clear(), routes_.clear(), watch_.clear(), rate_.clear();
  for (std::string* s : {&rules_, &dnsmasq_, &routes_token_, &limits_token_, &addresses_token_, &dyn_set_, &dyn_undo_, &dns_token_, &web_token_, &rules_error_, &address_error_, &dyn_error_, &web_error_,
                         &route_error_, &ports_error_, &dhcp_error_})
    s->clear();
  live_.dns.clear();
}

void Router::tick() {
  const int64_t now = env_.now_ms();
  ports_ = env_.ports();
  names_.clear();
  for (const auto& p : ports_) names_.emplace(p.key, p.iface);
  if (on_) apply();
  answer_plan();
  if (now - rate_at_ >= 1000) rate_at_ = now, rates();
}

void Router::apply() {
  const int64_t now = env_.now_ms();
  const std::string out = iface_of(config_.out.port, names_);
  out_ = out.empty() ? Address{} : env_.address(out);
  gateway_ = 0;
  if (!out.empty() && out_.ip) {
    if (config_.out.fixed) ip_from_text(config_.out.gateway, gateway_);
    else gateway_ = env_.gateway(out);
  }
  live_.ports = names_, live_.out_ip = out_.ip, live_.out_prefix = out_.prefix;
  if (now >= check_at_) {
    // Somebody may have flushed what we set, a firewall service for example.
    check_at_ = now + kCheckMs;
    routes_token_.clear(), addresses_token_.clear(), limits_token_.clear();
    if (env_.real && !rules_.empty() && !ran({"nft", "list", "table", "inet", "zerorouter"})) rules_.clear();
  }
  read_dns(out, gateway_);

  for (const auto& n : config_.networks) {
    const Port* cable = nullptr;
    int64_t token = 0;
    for (const auto& k : n.ports) {
      for (const auto& p : ports_) {
        if (p.key != split_key(k).base || p.wifi) continue;
        token = token * 31 + p.changes + 1;
        if (p.cable) cable = &p;
      }
    }
    look_for_dhcp(cable, n, token);
  }
  live_.dhcp_paused.clear();
  for (const auto& [id, w] : watch_) if (!w.clear) live_.dhcp_paused.insert(id);

  if (const std::string r = nft_rules(config_, live_); r != rules_ && env_.real) {
    std::string said;
    if (run({"nft", "-f", "-"}, r, said) == 0) rules_ = r, rules_error_.clear();
    else if (rules_error_.empty()) rules_error_ = first_line(said).empty() ? "nft is missing" : first_line(said), log::error("nft: %s", said.c_str());
  }
  // No firewall, no router.
  if (env_.real) {
    const std::string want = rules_error_.empty() || live_.forwarding_before ? "1" : "0";
    if (env_.read(kForward) != want) env_.write(kForward, want);
    if (!out.empty() && env_.read("/proc/sys/net/ipv4/conf/" + out + "/rp_filter") == "1") env_.write("/proc/sys/net/ipv4/conf/" + out + "/rp_filter", "2");
    apply_addresses(out);
    apply_routes(out, gateway_);
    apply_limits();
    apply_dynamic();
    run_helpers();
  }
}

void Router::look_for_dhcp(const Port* cable, const Network& n, int64_t token) {
  if (!n.dhcp) {
    watch_.erase(n.id);
    return;
  }
  Watch& w = watch_[n.id];
  if (!cable) {  // nobody there who could be disturbed
    if (!w.busy) w.clear = true, w.token = -1, w.server = 0;
    return;
  }
  const std::string br = bridge_of(n);
  const int64_t now = env_.now_ms();
  if (w.busy || now < w.again || (w.token == token && w.clear)) return;
  for (const auto& [id, other] : watch_) if (other.busy) return;  // one at a time
  if (w.token != token) w.clear = false;
  uint32_t own = 0;
  int prefix = 0;
  address_from_text(n.address, own, prefix);
  if (env_.address(br).ip != own) return;  // the bridge isn't up yet
  w.busy = true, w.token = token;
  env_.search_dhcp(br, [this, id = n.id](const Search& s) {
    const auto it = watch_.find(id);
    if (it == watch_.end()) return;
    Watch& x = it->second;
    x.busy = false, x.clear = s.error.empty() && !s.server, x.server = s.server;
    x.again = x.clear ? 0 : env_.now_ms() + 15000;
    dhcp_error_ = s.error;
    if (s.server) log::warn("network %d: %s already hands out addresses", id, ip_to_text(s.server).c_str());
  });
}

void Router::read_dns(const std::string& out, uint32_t gateway) {
  std::vector<std::string> list;
  if (config_.out.fixed) {
    if (!config_.out.dns.empty()) list.push_back(config_.out.dns);
    live_.dns = list;
    return;
  }
  const int64_t now = env_.now_ms();
  const std::string token = out + ip_to_text(out_.ip) + ip_to_text(gateway);
  if (out.empty() || !out_.ip) {
    live_.dns.clear(), dns_token_.clear();
    return;
  }
  // The name servers come a moment after the address, so ask again soon, and then once a minute.
  if (token == dns_token_ && now < dns_at_) return;
  dns_token_ = token;
  std::string text;
  if (run({"nmcli", "-g", "IP4.DNS", "device", "show", out}, "", text) == 0) {
    std::stringstream ss(text);
    uint32_t v = 0;
    for (std::string w; ss >> w;) if (ip_from_text(w, v) && list.size() < 4) list.push_back(w);
  }
  dns_at_ = now + (list.empty() ? 3000 : 60000);
  live_.dns = list;
}

void Router::apply_addresses(const std::string& out) {
  const std::vector<uint32_t> want = extra_addresses(config_, live_);
  std::string token = out;
  for (const uint32_t a : want) token += " " + ip_to_text(a);
  if (token == addresses_token_) return;
  const bool again = extra_ == want && !want.empty();
  addresses_token_ = token;
  for (const uint32_t a : extra_) if (std::find(want.begin(), want.end(), a) == want.end()) ran({"ip", "addr", "del", ip_to_text(a) + "/32", "dev", out});
  address_error_.clear();
  std::set<uint32_t> taken;
  if (!want.empty() && !again) taken = env_.taken(out, want);
  extra_.clear();
  for (const uint32_t a : want) {
    if (taken.count(a)) {
      address_error_ = "Another machine already uses " + ip_to_text(a) + ", so its 1:1 mapping doesn't work";
      continue;
    }
    ran({"ip", "addr", "add", ip_to_text(a) + "/32", "dev", out});
    extra_.push_back(a);
  }
  if (!taken.empty()) addresses_token_.clear(), check_at_ = std::max(check_at_, env_.now_ms() + 5000);
}

void Router::apply_routes(const std::string& out, uint32_t gateway) {
  std::string token = out + ip_to_text(gateway) + ip_to_text(out_.ip);
  std::vector<std::string> up;
  for (const auto& n : config_.networks) {
    const std::string br = bridge_of(n);
    if (env_.address(br).ip) up.push_back(br), token += br;
  }
  for (const auto& r : config_.routes) token += r.to + r.via;
  if (token == routes_token_) return;
  routes_token_ = token;
  // Loose ends of before.
  for (const auto* p : {kRuleNear, kRuleOut}) for (int i = 0; i < 40 && ran({"ip", "rule", "del", "pref", p}); ++i) {}
  std::string lines;
  for (const auto& br : up) {
    lines += "rule add pref " + std::string(kRuleNear) + " iif " + br + " lookup main suppress_prefixlength 0\n";
    lines += "rule add pref " + std::string(kRuleOut) + " iif " + br + " lookup " + kTable + "\n";
  }
  lines += "route replace unreachable default metric 4000000000 table " + std::string(kTable) + "\n";
  ran({"ip", "-force", "-batch", "-"}, lines);
  if (gateway && !out.empty()) ran({"ip", "route", "replace", "default", "via", ip_to_text(gateway), "dev", out, "metric", "10", "table", kTable});
  else ran({"ip", "route", "del", "default", "metric", "10", "table", kTable});

  std::vector<std::string> now;
  route_error_.clear();
  for (const auto& r : config_.routes) {
    std::string said;
    if (run({"ip", "route", "replace", r.to, "via", r.via, "proto", kProto}, "", said) == 0) now.push_back(r.to);
    else if (route_error_.empty()) route_error_ = "Route to " + r.to + ": " + r.via + " is not in a network the Zero is connected to";
  }
  for (const auto& old : routes_) if (std::find(now.begin(), now.end(), old) == now.end()) ran({"ip", "route", "del", old, "proto", kProto});
  routes_ = now;
}

void Router::apply_limits() {
  std::string token;
  for (const auto& n : config_.networks) token += bridge_of(n) + (env_.address(bridge_of(n)).ip ? "+" : "-") + std::to_string(n.limit) + " ";
  if (token == limits_token_) return;
  limits_token_ = token;
  for (const auto& n : config_.networks) {
    const std::string br = bridge_of(n);
    if (!env_.address(br).ip) continue;
    if (n.limit) ran({"tc", "qdisc", "replace", "dev", br, "root", "tbf", "rate", std::to_string(n.limit) + "mbit", "burst", std::to_string(std::max(32000, n.limit * 1250)), "latency", "50ms"});
    else ran({"tc", "qdisc", "del", "dev", br, "root"});
  }
}

bool Router::vtysh(const std::string& commands, std::string& out) {
  store::save(dir_.run, "on", {{"on", on_}, {"forwarding_before", live_.forwarding_before}, {"undo", dyn_undo_}});
  env_.write(dir_.run + "/vtysh.conf", "");
  const std::string file = dir_.run + "/frr.commands";
  if (!env_.write(file, commands)) return false;
  const int code = run({"vtysh", "--config_dir", dir_.run, "-f", file}, "", out);
  unlink(file.c_str());
  return code == 0;
}

void Router::apply_dynamic() {
  const int64_t now = env_.now_ms();
  const FrrText want = frr_conf(config_, live_);
  if (want.set == dyn_set_ && now < dyn_at_) return;
  dyn_at_ = now + 15000;
  std::string said;
  if (want.set != dyn_set_ && !dyn_undo_.empty()) {
    vtysh(dyn_undo_, said);
    dyn_undo_.clear();
  }
  dyn_set_ = want.set;
  dyn_error_.clear();
  if (want.set.empty()) return;
  const std::string how = ". In a terminal: sudo " + dir_.programs + "/setup-frr";
  const auto active = [&](bool& reached) {
    std::string text;
    reached = run({"vtysh", "--config_dir", dir_.run, "-c", "show running-config"}, "", text) == 0;
    return reached && ("\n" + text).find("\n" + want.mark + "\n") != std::string::npos;
  };
  bool reached = false;
  env_.write(dir_.run + "/vtysh.conf", "");
  if (!dyn_undo_.empty() && active(reached)) return;
  dyn_undo_ = want.undo;
  vtysh(want.set, said);
  if (active(reached)) return;
  dyn_undo_.clear();
  dyn_error_ = std::string(reached ? "FRRouting's part for " + config_.dyn.protocol + " is not running" : "FRRouting is not installed or not ready") + how;
}

void Router::run_helpers() {
  const int64_t now = env_.now_ms();
  // dnsmasq hands out the addresses and answers for names.
  const std::string conf = config_.networks.empty() ? "" : dnsmasq_conf(config_, live_, dir_.state + "/leases");
  if (conf != dnsmasq_ || (!conf.empty() && !names_server_.running() && now >= dns_retry_)) {
    dnsmasq_ = conf, dns_retry_ = now + 5000;
    names_server_.stop();
    if (!conf.empty()) {
      env_.write(dir_.run + "/dnsmasq.conf", conf);
      names_server_.start({"dnsmasq", "--keep-in-foreground", "--conf-file=" + dir_.run + "/dnsmasq.conf", "--pid-file"});
    }
  }
  // The web page runs in a program of its own that has none of our rights.
  const std::string web = config_.web.on ? std::to_string(config_.web.port) : "";
  if (web != web_token_ || (!web.empty() && !web_.running() && now >= web_retry_)) {
    web_token_ = web, web_retry_ = now + 5000, web_error_.clear();
    web_.stop();
    if (web.empty()) return;
    const int fd = listen_on(config_.web.port);
    if (fd < 0) {
      web_error_ = errno == EADDRINUSE ? "Another app uses port " + web + ". Choose another one for the web page, like 8080" : std::string("Web page: ") + std::strerror(errno);
      return;
    }
    web_.start({dir_.programs + "/zerorouter-web", dir_.socket}, fd, true);
    close(fd);
  }
}

void Router::rates() {
  const int64_t now = env_.now_ms();
  std::vector<std::string> all;
  if (on_) {
    if (const std::string o = iface_of(config_.out.port, names_); !o.empty()) all.push_back(o);
    for (const auto& n : config_.networks) all.push_back(bridge_of(n));
  }
  for (const auto& i : all) {
    Rate& r = rate_[i];
    const Counters c = env_.counters(i);
    if (r.at && now > r.at && c.in >= r.last.in && c.out >= r.last.out) {
      const double s = static_cast<double>(now - r.at) / 1000;
      r.in = static_cast<double>(c.in - r.last.in) / s, r.out = static_cast<double>(c.out - r.last.out) / s;
    } else r.in = r.out = 0;
    r.last = c, r.at = now;
  }
}

// ---------- for the helper that talks to NetworkManager ----------

json Router::plan() const {
  json j = {{"ok", true}, {"on", on_}, {"add", json::array()}, {"up", json::array()}};
  j["boot"] = on_ && config_.boot;
  if (on_) {
    const NmPlan p = nm_plan(config_, names_);
    j["add"] = p.add, j["up"] = p.up;
  }
  j["hash"] = std::to_string(std::hash<std::string>{}(j.dump()));
  return j;
}

void Router::answer_plan() {
  if (waiting_.empty()) return;
  const json p = plan();
  auto list = std::move(waiting_);
  waiting_.clear();
  agent_seen_ = env_.now_ms();
  for (auto& [have, reply] : list) {
    if (have != p["hash"].get<std::string>()) reply(p);
    else waiting_.emplace_back(have, reply);
  }
}

// ---------- requests ----------

std::string Router::label(const std::string& key) const {
  const PortKey k = split_key(key);
  std::string t;
  const auto it = std::find_if(ports_.begin(), ports_.end(), [&](const Port& p) { return p.key == k.base; });
  if (is_wifi_key(k.base)) t = it != ports_.end() && !it->built_in ? "Wi-Fi dongle" : k.base == "wlan0" || it != ports_.end() ? "Wi-Fi" : "Wi-Fi dongle";
  else if (it != ports_.end() && it->built_in) t = "Built-in port";
  else t = "USB adapter " + (k.base.size() == 17 ? k.base.substr(12) : k.base);
  return k.vlan ? t + ", VLAN " + std::to_string(k.vlan) : t;
}

json Router::set(const json& j) {
  Config c;
  try {
    c = from_json(j);
  } catch (const std::exception&) {
    return bad("The settings can't be read");
  }
  if (c.revision != config_.revision) return {{"ok", false}, {"stale", true}, {"error", "Somebody else changed the settings. Try again"}};
  c.web.password = config_.web.password;  // has its own request
  if (const std::string e = check(c); !e.empty()) return bad(e);
  ++c.revision;
  // What is gone from the settings has to be taken back while we still know it.
  if (on_ && env_.real && config_.out.port != c.out.port) {
    const std::string out = iface_of(config_.out.port, names_);
    for (const uint32_t a : extra_) ran({"ip", "addr", "del", ip_to_text(a) + "/32", "dev", out});
    extra_.clear(), addresses_token_.clear();
  }
  config_ = c;
  std::map<int, Watch> keep;
  for (const auto& n : c.networks) if (const auto it = watch_.find(n.id); it != watch_.end()) keep[n.id] = it->second;
  watch_ = keep;
  save_config();
  tick();
  return {{"ok", true}, {"config", to_json(config_)}};
}

json Router::machines() {
  struct M {
    std::string mac, ip, own_name;
    bool here = false, lease = false;
    int network = 0;
  };
  std::map<std::string, M> all;
  const auto add = [&](const std::string& mac) -> M& {
    M& m = all[mac];
    m.mac = mac;
    return m;
  };
  for (const auto& m : config_.machines) add(m.mac).ip = m.ip;
  const int64_t now = env_.unix_time();
  std::stringstream ss(env_.read(dir_.state + "/leases"));
  for (std::string line; std::getline(ss, line);) {
    std::stringstream l(line);
    int64_t until = 0;
    std::string mac, ip, name;
    if (!(l >> until >> mac >> ip >> name) || mac_from_text(mac).empty() || (until && until < now)) continue;
    M& m = add(lower(mac));
    m.ip = ip, m.lease = true, m.own_name = name == "*" ? "" : name;
  }
  for (const auto& [ip, n] : env_.neighbours()) {
    if (n.iface.rfind("zr", 0) != 0 || mac_from_text(n.mac).empty()) continue;
    M& m = add(n.mac);
    if (m.ip.empty() || !m.lease) m.ip = ip_to_text(ip);
    m.here = true, m.network = std::atoi(n.iface.c_str() + 2);
  }
  json list = json::array();
  for (auto& [mac, m] : all) {
    const auto it = std::find_if(config_.machines.begin(), config_.machines.end(), [&, k = mac](const Machine& x) { return x.mac == k; });
    const bool known = it != config_.machines.end();
    uint32_t v = 0;
    if (!m.network && ip_from_text(m.ip, v)) if (const Network* n = network_of(config_, v)) m.network = n->id;
    list.push_back({{"mac", mac}, {"ip", m.ip}, {"own_name", m.own_name}, {"maker", maker_of(mac)}, {"here", on_ && m.here}, {"network", m.network},
                    {"known", known}, {"name", known ? it->name : ""}, {"fixed", known ? it->ip : ""}, {"blocked", known && it->blocked}});
  }
  return list;
}

json Router::neighbours_of_protocol(std::string& note) {
  json list = json::array();
  const std::string& p = config_.dyn.protocol;
  if (!on_ || p == "off") return list;
  const std::string ask = p == "ospf" ? "show ip ospf neighbor json" : p == "rip" ? "show ip rip status" : "show bgp ipv4 unicast summary json";
  std::string text;
  if (run({"vtysh", "--config_dir", dir_.run, "-c", ask}, "", text) != 0) return note = "FRRouting does not answer", list;
  if (p == "rip") {
    // A table at the end: gateway, bad packets, bad routes, distance, last update.
    std::stringstream ss(text.substr(std::min(text.find("Gateway"), text.size())));
    std::string line;
    std::getline(ss, line);
    while (std::getline(ss, line)) {
      std::stringstream l(line);
      std::string who, a, b, c, last;
      uint32_t v = 0;
      if (l >> who >> a >> b >> c && ip_from_text(who, v)) l >> last, list.push_back({{"who", who}, {"state", "heard " + last + " ago"}, {"good", true}});
    }
    return list;
  }
  const json j = json::parse(text.substr(std::min(text.find('{'), text.size())), nullptr, false);
  if (!j.is_object()) return list;
  if (p == "ospf") {
    const json all = j.value("neighbors", json::object());
    for (const auto& [id, entries] : all.items()) {
      for (const auto& e : entries) {
        const std::string s = e.value("nbrState", e.value("state", ""));
        list.push_back({{"who", e.value("ifaceAddress", e.value("address", id))}, {"state", s}, {"good", s.rfind("Full", 0) == 0 || s.rfind("2-Way", 0) == 0}});
      }
    }
  } else {
    const json peers = j.contains("ipv4Unicast") ? j["ipv4Unicast"].value("peers", json::object()) : j.value("peers", json::object());
    for (const auto& [who, e] : peers.items()) {
      const std::string s = e.value("state", "");
      list.push_back({{"who", who}, {"state", s == "Established" ? "connected, " + std::to_string(e.value("pfxRcd", 0)) + " routes" : s}, {"good", s == "Established"}});
    }
  }
  return list;
}

json Router::routes() {
  json list = json::array();
  std::string note = dyn_error_, text;
  if (on_ && run({"ip", "-j", "route", "show"}, "", text) == 0) {
    const json all = json::parse(text, nullptr, false);
    if (all.is_array()) {
      for (const auto& r : all) {
        const std::string proto = r.value("protocol", ""), dev = r.value("dev", "");
        const bool learned = proto == "ospf" || proto == "rip" || proto == "bgp";
        const bool ours = dev.rfind("zr", 0) == 0 || dev == iface_of(config_.out.port, names_);
        if (!learned && proto != kProto && !ours) continue;
        std::string via = r.value("gateway", "");
        if (via.empty() && r.contains("nexthops") && !r["nexthops"].empty()) via = r["nexthops"][0].value("gateway", "");
        list.push_back({{"to", r.value("dst", "")}, {"via", via}, {"dev", dev}, {"how", learned ? proto : proto == kProto ? "yours" : via.empty() ? "connected" : "internet"}});
        if (list.size() >= 500) break;
      }
    }
  }
  const json near = neighbours_of_protocol(note);
  return {{"ok", true}, {"routes", list}, {"neighbours", near}, {"note", note}};
}

json Router::status() {
  std::vector<std::string> problems;
  const auto job = [&](const std::string& k) -> std::string {
    if (k == config_.out.port) return "out";
    for (const auto& n : config_.networks) if (std::find(n.ports.begin(), n.ports.end(), k) != n.ports.end()) return std::to_string(n.id);
    return "";
  };
  json ports = json::array();
  std::set<std::string> listed;
  const auto add_port = [&](const std::string& key, const Port* p) {
    if (!listed.insert(key).second) return;
    ports.push_back({{"key", key}, {"label", label(key)}, {"iface", p ? iface_of(key, names_) : ""}, {"model", p ? p->model : ""}, {"wifi", is_wifi_key(split_key(key).base)}, {"here", p != nullptr},
                     {"built_in", p && p->built_in}, {"cable", p && p->cable}, {"speed", p ? p->speed : 0}, {"vlan", split_key(key).vlan}, {"job", job(key)}});
  };
  const auto find = [&](const std::string& key) -> const Port* {
    const auto it = std::find_if(ports_.begin(), ports_.end(), [&](const Port& p) { return p.key == split_key(key).base; });
    return it == ports_.end() ? nullptr : &*it;
  };
  for (const auto& p : ports_) {
    add_port(p.key, &p);
    for (const auto& v : config_.vlans) if (split_key(v).base == p.key) add_port(v, &p);
  }
  if (!config_.out.port.empty()) add_port(config_.out.port, find(config_.out.port));
  for (const auto& n : config_.networks) for (const auto& k : n.ports) add_port(k, find(k));
  for (const auto& v : config_.vlans) add_port(v, find(v));

  const std::string out = iface_of(config_.out.port, names_);
  const Port* op = config_.out.port.empty() ? nullptr : find(config_.out.port);
  const auto rate = [&](const std::string& i) {
    const auto it = rate_.find(i);
    return it == rate_.end() ? std::pair<double, double>{0, 0} : std::pair<double, double>{it->second.in, it->second.out};
  };
  const auto [oin, oout] = rate(out);
  json o = {{"port", config_.out.port}, {"label", config_.out.port.empty() ? "" : label(config_.out.port)}, {"here", op != nullptr}, {"cable", op && op->cable}, {"speed", op ? op->speed : 0},
            {"address", on_ && out_.ip ? ip_to_text(out_.ip) + "/" + std::to_string(out_.prefix) : ""}, {"gateway", on_ && gateway_ ? ip_to_text(gateway_) : ""}, {"dns", on_ ? live_.dns : std::vector<std::string>{}}, {"in", oin}, {"out", oout}};
  const json people = machines();
  json nets = json::array();
  for (const auto& n : config_.networks) {
    int here = 0, members = 0, cables = 0;
    for (const auto& m : people) here += m["network"] == n.id && m["here"] == true;
    for (const auto& k : n.ports) if (const Port* p = find(k)) ++members, cables += p->cable;
    const Address a = on_ ? env_.address(bridge_of(n)) : Address{};
    uint32_t own = 0;
    int prefix = 0;
    address_from_text(n.address, own, prefix);
    const bool up = a.ip == own && on_;
    std::string dhcp = !n.dhcp ? "off" : "on";
    if (const auto it = watch_.find(n.id); on_ && n.dhcp && it != watch_.end() && !it->second.clear) {
      dhcp = it->second.server ? "other" : "looking";
      if (it->second.server) problems.push_back(n.name + ": " + ip_to_text(it->second.server) + " already hands out addresses there, so the Zero doesn't");
    }
    const auto [in, sent] = rate(bridge_of(n));
    nets.push_back({{"id", n.id}, {"name", n.name}, {"address", n.address}, {"up", up}, {"ports", n.ports.size()}, {"here", members}, {"cables", cables}, {"dhcp", dhcp}, {"machines", here},
                    {"in", in}, {"out", sent}, {"internet", n.internet}});
    if (on_ && out_.ip && a.ip && ((a.ip ^ out_.ip) & mask_of(std::min(a.prefix, out_.prefix))) == 0)
      problems.insert(problems.begin(), n.name + " and the internet side use the same addresses (" + net_text(out_.ip, out_.prefix) + "). Give " + n.name + " another one");
  }
  std::string state = "off", text = "Off";
  const std::string todo = config_.networks.empty() ? "Choose which port is which first" : config_.out.port.empty() ? "No internet side: only your own networks" : "";
  if (on_) {
    if (env_.real && env_.now_ms() - agent_seen_ > 8000) problems.insert(problems.begin(), "The ports' helper is not running. Switch the router off and on again");
    for (const auto* e : {&rules_error_, &ports_error_, &address_error_, &route_error_, &dyn_error_, &web_error_}) if (!e->empty()) problems.push_back((e == &rules_error_ ? "Firewall: " : "") + *e);
    if (!dhcp_error_.empty()) problems.push_back("Can't look for another DHCP server: " + dhcp_error_);
    for (const auto& m : config_.maps) {
      Address x;
      if (out_.ip && address_from_text(m.outside, x.ip, x.prefix) && m.outside.find('/') != std::string::npos && x.prefix < 27 && ((x.ip ^ out_.ip) & mask_of(std::max(out_.prefix, 1))) == 0)
        problems.push_back(m.outside + " lies in the network on the internet side. Map at most 32 addresses there, or use other ones");
    }
    state = "on", text = "Working";
    if (!problems.empty()) state = "problem", text = problems[0];
    else if (config_.networks.empty()) state = "waiting", text = todo;
    else if (!config_.out.port.empty() && !op) state = "waiting", text = label(config_.out.port) + " is not plugged in";
    else if (op && !op->cable && !op->wifi) state = "waiting", text = "No cable on the internet side";
    else if (op && !out_.ip) state = "waiting", text = op->wifi ? "Wi-Fi is not connected" : "Waiting for an address from the internet side";
    else if (config_.out.port.empty()) text = todo;
  } else if (!todo.empty()) text = todo;
  std::vector<std::string> urls;
  if (config_.web.on) {
    const std::string tail = config_.web.port == 80 ? "" : ":" + std::to_string(config_.web.port);
    for (const auto& n : config_.networks) urls.push_back("http://" + n.address.substr(0, n.address.find('/')) + tail);
    if (config_.web.outside && on_ && out_.ip) urls.push_back("http://" + ip_to_text(out_.ip) + tail);
  }
  return {{"ok", true}, {"on", on_}, {"state", state}, {"text", text}, {"problems", problems}, {"ports", ports}, {"outside", o}, {"networks", nets},
          {"web", {{"on", config_.web.on}, {"password", !config_.web.password.empty()}, {"urls", urls}}}, {"dynamic", config_.dyn.protocol}, {"revision", config_.revision}, {"version", ZEROROUTER_VERSION}};
}

void Router::request(const json& r, const Reply& reply) {
  try {
    const std::string what = r.value("do", "");
    if (what == "status") return reply(status());
    if (what == "config") return reply({{"ok", true}, {"config", to_json(config_)}});
    if (what == "set") return reply(set(r.value("config", json::object())));
    if (what == "machines") return reply({{"ok", true}, {"machines", machines()}});
    if (what == "routes") return reply(routes());
    if (what == "rules") return reply({{"ok", true}, {"text", nft_rules(config_, live_)}});
    if (what == "switch") {
      const bool on = r.value("on", false);
      if (on && config_.networks.empty()) return reply(bad("Choose which port is which first"));
      switch_to(on);
      tick();
      return reply(status());
    }
    if (what == "password") {
      const std::string p = r.value("password", "");
      if (p.size() < 8 || p.size() > 100) return reply(bad("The password needs at least 8 characters"));
      config_.web.password = web::hash_password(p);
      ++config_.revision;
      save_config();
      return reply({{"ok", true}, {"config", to_json(config_)}});
    }
    if (what == "plan") {
      waiting_.emplace_back(r.value("have", ""), reply);
      return answer_plan();
    }
    if (what == "plan_done") {
      ports_error_ = r.value("error", "");
      return reply({{"ok", true}});
    }
    reply(bad("Unknown request"));
  } catch (const std::exception& e) {
    reply(bad(std::string("Bad request: ") + e.what()));
  }
}

}  // namespace zerorouter
