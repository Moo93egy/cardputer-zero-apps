#include "box/box.h"

#include <sys/epoll.h>

#include <algorithm>

#include "core/log.h"
#include "net/sock.h"

namespace sitebox {
using nlohmann::json;
using namespace net;
namespace {
constexpr int64_t kLookMs = 500;
constexpr int64_t kFlapMs = 5000;         // NetworkManager may clear the port for a moment
constexpr int64_t kSearchAgainMs = 600000, kFoundAgainMs = 30000;
}  // namespace

Box::Box(Loop& loop, Env env, const std::string& dir, Config config, Keeper keeper)
    : loop_(loop), env_(std::move(env)), config_(std::move(config)), keeper_(std::move(keeper)), files_(dir + "/files"), tftp_(loop, env_, files_, transfers_),
      ftp_(loop, env_, files_, transfers_), time_(loop, env_), messages_(loop, env_, dir + "/messages") {
  files_.clean();
  dhcp_.neighbours = env_.neighbours;
  dhcp_.changed = [this] { keeper_.state("devices", dhcp_.save()); };
  dhcp_.other_server = [this] { next_search_ = std::min(next_search_, env_.now_ms() + 1000); };
  if (env_.sockets) {
    dhcp_.send = [this](const std::string& p, uint32_t to) { if (dhcp_io_) send_to(loop_.fd(dhcp_io_), p, to, 68, own_); };
    // Any packet makes the system look for the machine (ARP). This one goes to the discard port.
    dhcp_.poke = [this](uint32_t ip) { if (dhcp_io_) send_to(loop_.fd(dhcp_io_), "", ip, 9, own_); };
  }
  apply_config();
}

Box::~Box() {
  *alive_ = false;
  if (!held_.empty() && env_.hold_address) env_.hold_address(held_, 0, 0);
}

void Box::load(const json& devices, const json& run) {
  dhcp_.load(devices);
  if (!run.is_object()) return;
  dhcp_on_ = run.value("dhcp", false), files_on_ = run.value("files", false), time_on_ = run.value("time", false), log_on_ = run.value("log", false);
  time_.set_by_hand(run.value("clock_set", int64_t{0}));
}

void Box::save_run() { keeper_.run("on", {{"dhcp", dhcp_on_}, {"files", files_on_}, {"time", time_on_}, {"log", log_on_}, {"clock_set", time_.by_hand()}}); }

void Box::apply_config() {
  tftp_.configure(config_.store);
  ftp_.configure(config_.store, config_.user, config_.password);
  if (own_) dhcp_.configure(config_, own_, prefix_);
}

// ---------- the port ----------

void Box::look_at_port() {
  const int64_t now = env_.now_ms();
  if (now - last_look_ < kLookMs) return;
  last_look_ = now;
  const auto ports = env_.wired_ports();
  ports_.clear();
  for (const auto& p : ports) ports_.push_back(p.name);
  auto p = std::find_if(ports.begin(), ports.end(), [&](const WiredPort& w) { return w.name == config_.port; });
  // The chosen adapter may be gone; then the first one with a cable, or the first one.
  if (p == ports.end()) p = std::find_if(ports.begin(), ports.end(), [](const WiredPort& w) { return w.cable; });
  if (p == ports.end()) p = ports.begin();
  const std::string name = p == ports.end() ? "" : p->name;
  const bool cable = p != ports.end() && p->cable;
  if (name != port_ || cable != cable_ || (cable && p->changes != changes_)) {
    // Another cable can be another network.
    guard_ = Guard::Idle, own_ = 0, had_address_ = -100000;
    port_ = name, cable_ = cable;
  }
  changes_ = p == ports.end() ? -1 : p->changes;

  uint32_t want = 0, have = 0;
  int prefix = 24, have_prefix = 24;
  address_from_text(config_.address, want, prefix);
  port_error_.clear();
  std::string clash;
  for (const auto& i : env_.interfaces()) {
    if (i.name == port_) {
      if (config_.fixed ? i.address == want && i.prefix == prefix : !have && i.address >> 16 != 0xA9FE) have = i.address, have_prefix = i.prefix;
    } else if (config_.fixed && ((i.address ^ want) & mask_of(std::min(i.prefix, prefix))) == 0) {
      clash = std::string(i.wifi ? "Wi-Fi" : i.name) + " already uses " + ip_to_text(i.address & mask_of(i.prefix)) + "/" + std::to_string(i.prefix) + ". Choose another address";
    }
  }
  const bool hold = config_.fixed && any_on() && cable_ && clash.empty();
  if (!held_.empty() && (!hold || held_ != port_)) {
    if (env_.hold_address) env_.hold_address(held_, 0, 0);
    held_.clear(), have = 0;
  }
  if (hold) {
    held_ = port_;
    if (!have && env_.hold_address) port_error_ = env_.hold_address(port_, want, prefix);
  } else if (config_.fixed && any_on()) port_error_ = clash;

  if (have && cable_ && clash.empty()) {
    if (own_ != have || prefix_ != have_prefix) {
      own_ = have, prefix_ = have_prefix, own_is_fixed_ = config_.fixed;
      guard_ = Guard::Idle;
      dhcp_.configure(config_, own_, prefix_);
      log::info("working on %s as %s/%d", port_.c_str(), ip_to_text(own_).c_str(), prefix_);
    }
    had_address_ = now;
  } else if (now - had_address_ > kFlapMs || !any_on()) own_ = 0;
}

// ---------- services ----------

void Box::close_dhcp() {
  if (dhcp_io_) loop_.remove(dhcp_io_), dhcp_io_ = 0;
  dhcp_.drop_waiting();
}

void Box::search() {
  if (guard_ != Guard::Clear && guard_ != Guard::Found) guard_ = Guard::Searching;  // later searches change nothing until they end
  next_search_ = env_.now_ms() + kSearchAgainMs;
  const uint64_t id = ++search_id_;
  const auto alive = alive_;
  env_.search_dhcp(port_, [this, id, alive](const Search& s) {
    if (!*alive || id != search_id_ || !dhcp_on_ || guard_ == Guard::Idle) return;
    guard_ = !s.error.empty() ? Guard::Failed : s.server ? Guard::Found : Guard::Clear;
    guard_error_ = s.error, other_ = s.server;
    if (guard_ != Guard::Clear) next_search_ = env_.now_ms() + kFoundAgainMs;
    if (s.server) log::warn("dhcp: %s hands out addresses here, so we don't", ip_to_text(s.server).c_str());
  });
}

void Box::run_dhcp() {
  dhcp_error_.clear();
  if (!dhcp_on_ || !own_ || !own_is_fixed_) {
    guard_ = Guard::Idle;
    if (dhcp_on_ && !config_.fixed) dhcp_error_ = "The Zero needs a fixed address for this";
    return close_dhcp();
  }
  if (guard_ == Guard::Idle || env_.now_ms() >= next_search_) search();
  if (guard_ == Guard::Found) dhcp_error_ = "Paused: " + ip_to_text(other_) + " already does it";
  if (guard_ == Guard::Failed) dhcp_error_ = guard_error_;
  if (guard_ != Guard::Clear) return close_dhcp();
  if (dhcp_io_ && dhcp_iface_ != port_) close_dhcp();
  if (!dhcp_io_ && env_.sockets) {
    const int fd = open_udp(port_, 0, 67, dhcp_error_);
    if (fd < 0) return;
    dhcp_iface_ = port_;
    dhcp_io_ = loop_.add(fd, EPOLLIN, [this](uint32_t) {
      Packet p;
      for (int i = 0; i < 64 && dhcp_io_ && receive(loop_.fd(dhcp_io_), p); ++i) dhcp_packet(reinterpret_cast<const uint8_t*>(p.data.data()), p.data.size());
    });
  }
  dhcp_.links = {time_on_ && time_error_.empty(), log_on_ && log_error_.empty(), files_on_ && config_.tftp && files_error_.empty()};
  dhcp_.tick(env_.now_ms(), env_.unix_time());
}

void Box::dhcp_packet(const uint8_t* p, size_t n) { dhcp_.packet(p, n, env_.now_ms(), env_.unix_time()); }

void Box::run_services() {
  const bool up = own_ != 0 && env_.sockets;
  std::string e;
  files_error_.clear();
  if (files_on_ && config_.tftp && up) {
    if (!tftp_.start(port_, e)) files_error_ = "TFTP: " + e;
  } else tftp_.stop();
  if (files_on_ && config_.ftp && up) {
    if (!ftp_.start(port_, e)) files_error_ += (files_error_.empty() ? "" : ". ") + std::string("FTP: ") + e;
  } else ftp_.stop();
  time_error_.clear();
  if (time_on_ && up) time_.start(port_, time_error_);
  else time_.stop();
  log_error_.clear();
  if (log_on_ && up) messages_.start(port_, log_error_);
  else messages_.stop();
  run_dhcp();
  tftp_.tick();
  ftp_.tick();
  messages_.tick();
}

void Box::tick() {
  look_at_port();
  run_services();
}

// ---------- requests ----------

json Box::service(bool on, const std::string& error, const std::string& detail) const {
  std::string state = "off", text;
  if (on) {
    if (port_.empty()) state = "waiting", text = "There is no Ethernet port";
    else if (!cable_) state = "waiting", text = "Waiting for a cable";
    else if (!port_error_.empty()) state = "problem", text = port_error_;
    else if (!own_) state = "waiting", text = config_.fixed ? "Setting the address..." : "The network gave no address yet";
    else if (!error.empty()) state = "problem", text = error;
    else state = "on", text = detail;
  }
  return {{"on", on}, {"state", state}, {"text", text}};
}

json Box::status() const {
  const int64_t now = env_.now_ms();
  const auto many = [](uint64_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); };
  json dhcp = service(dhcp_on_, dhcp_error_, many(static_cast<uint64_t>(dhcp_.active(now)), "device has an address", "devices have an address"));
  if (dhcp["state"] == "on" && guard_ == Guard::Searching) dhcp["state"] = "waiting", dhcp["text"] = "Looking for another DHCP server...";
  if (dhcp["state"] == "on" && dhcp_.full()) dhcp["state"] = "problem", dhcp["text"] = "No free address is left";
  dhcp["other"] = guard_ == Guard::Found ? ip_to_text(other_) : "";
  const int running = transfers_.running();
  json files = service(files_on_, files_error_, running ? many(static_cast<uint64_t>(running), "transfer is running", "transfers are running") : config_.tftp && config_.ftp ? "Ready, TFTP and FTP" : config_.tftp ? "Ready, TFTP" : "Ready, FTP");
  const Quality q = time_.quality();
  json clock = service(time_on_, time_error_, many(time_.asker_count(), "device has asked", "devices have asked"));
  if (clock["state"] == "on" && q.source == "wrong") clock["state"] = "problem", clock["text"] = "Set the clock first";
  json log = service(log_on_, log_error_, many(messages_.count(), "message", "messages") + (messages_.problems() ? ", " + many(messages_.problems(), "problem", "problems") : ""));
  const Range r = own_ ? range_of(config_, own_, prefix_) : Range{};
  return {{"ok", true},
          {"version", SITEBOX_VERSION},
          {"any_on", any_on()},
          {"revision", config_.revision},
          {"port", {{"name", port_}, {"cable", cable_}, {"address", own_ ? ip_to_text(own_) + "/" + std::to_string(prefix_) : ""}, {"error", port_error_}, {"all", ports_}}},
          {"range", own_ ? ip_to_text(r.first) + " - " + ip_to_text(r.last) : ""},
          {"clock", {{"source", q.source}, {"since", q.since}, {"now", env_.unix_time()}}},
          {"files_dir", files_.dir()},
          {"dhcp", dhcp}, {"files", files}, {"time", clock}, {"log", log}};
}

void Box::request(const json& j, const std::function<void(json)>& answer) {
  const auto no = [&](const std::string& e) { answer({{"ok", false}, {"error", e}}); };
  try {
    const std::string what = j.value("do", "");
    if (what == "status") return answer(status());
    if (what == "config") return answer({{"ok", true}, {"config", to_json(config_)}});
    if (what == "set") {
      Config c = from_json(j.at("config"));
      if (c.revision != config_.revision) return answer({{"ok", false}, {"stale", true}, {"error", "The settings have changed meanwhile. Try again"}});
      if (const std::string e = check(c); !e.empty()) return no(e);
      ++c.revision;
      if (!keeper_.state("config", to_json(c))) return no("The settings can't be saved. Is the card full?");
      const bool port = c.port != config_.port || c.fixed != config_.fixed || c.address != config_.address;
      config_ = std::move(c);
      if (port) own_ = 0, had_address_ = -100000, last_look_ = -100000, guard_ = Guard::Idle;
      apply_config();
      tick();
      return answer({{"ok", true}, {"config", to_json(config_)}});
    }
    if (what == "switch") {
      const std::string s = j.at("service");
      bool* on = s == "dhcp" ? &dhcp_on_ : s == "files" ? &files_on_ : s == "time" ? &time_on_ : s == "log" ? &log_on_ : nullptr;
      if (!on) return no("Unknown service");
      *on = j.at("on");
      log::info("%s switched %s", s.c_str(), *on ? "on" : "off");
      save_run();
      last_look_ = -100000;
      tick();
      return answer(status());
    }
    if (what == "devices") return answer({{"ok", true}, {"devices", dhcp_.devices(env_.now_ms())}, {"now", env_.unix_time()}});
    if (what == "forget") {
      dhcp_.forget(j.at("mac"));
      return answer({{"ok", true}});
    }
    if (what == "transfers") return answer({{"ok", true}, {"transfers", transfers_.json()}});
    if (what == "askers") return answer({{"ok", true}, {"askers", time_.askers()}});
    if (what == "messages") return answer({{"ok", true}, {"messages", messages_.after(j.value("after", uint64_t{0}))}});
    if (what == "files") {
      std::string path;
      std::vector<Files::Item> items;
      if (!Files::resolve(j.value("path", ""), "", path) || !files_.list(path, items)) return no("The folder can't be read");
      json out = json::array();
      for (const auto& i : items) out.push_back({{"name", i.name}, {"folder", i.folder}, {"size", i.size}, {"time", i.time}});
      return answer({{"ok", true}, {"files", out}});
    }
    if (what == "delete") {
      std::string path, e;
      if (!Files::resolve(j.at("path"), "", path) || !files_.remove(path, e)) return no("Not deleted: " + e);
      return answer({{"ok", true}});
    }
    if (what == "clock") {
      const int64_t to = j.at("time");
      if (to < 1767225600 || to > 4102444800) return no("The year must be 2026 or later");
      const auto alive = alive_;
      return env_.set_clock(to, [this, to, alive, answer](const std::string& e) {
        if (!*alive) return;
        if (!e.empty()) return answer({{"ok", false}, {"error", e}});
        time_.set_by_hand(to);
        save_run();
        answer({{"ok", true}});
      });
    }
    no("Unknown request");
  } catch (const std::exception& e) {
    no(std::string("Not understood: ") + e.what());
  }
}

}  // namespace sitebox
