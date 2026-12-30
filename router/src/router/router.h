// The router: compares what the settings ask for with what is there, twice a second, and changes what differs.
#pragma once

#include <deque>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "net/env.h"
#include "router/config.h"
#include "router/plan.h"

namespace zerorouter {

struct Folders {
  std::string state;  // kept
  std::string run;    // empty after a restart of the Zero
  std::string programs = "/usr/share/zerorouter";
  std::string socket = "/run/zerorouter.sock";
};

class Router {
 public:
  using json = nlohmann::json;
  using Reply = std::function<void(const json&)>;
  Router(net::Env env, Folders folders);
  ~Router();
  void tick();
  void request(const json& r, const Reply& reply);
  bool on() const { return on_; }
  // Nothing left to do. What Tailscale was told is taken back first, but a Tailscale that is gone is not waited for.
  bool idle() const { return !on_ && (remote_.ours.empty() || env_.now_ms() - off_since_ > 120000); }

 private:
  struct Watch {  // looking for another DHCP server in one network
    int64_t token = -1, again = 0;
    bool clear = false, busy = false;
    uint32_t server = 0;
  };
  struct Rate {
    net::Counters last;
    int64_t at = 0;
    double in = 0, out = 0;  // bytes per second
    std::deque<std::pair<float, float>> past;  // one per second, the newest last
  };
  struct Reach {  // does the internet answer on this port?
    int ms = -1, failed = 0;
    int64_t next = 0, since = 0;
    bool known = false, busy = false;
    std::deque<int> past;  // the last answers in ms, -1: none
  };
  struct Radio {  // what NetworkManager says about a Wi-Fi port
    int ap = -1;  // can be a hotspot: 1 yes, 0 no, -1 not known
    bool five = false;
    std::string network;  // the profile in use
  };
  struct Usage {  // of one machine, by its address
    uint64_t up = 0, down = 0, last_up = 0, last_down = 0;
    double up_rate = 0, down_rate = 0;
  };
  struct Event {
    int64_t at;
    std::string kind, text;
  };
  struct Seen {
    int64_t first = 0, last = 0;
  };
  struct Access {  // from home
    bool on = false;
    int64_t since = 0, until = 0;   // unix time; until 0: no end
    std::vector<std::string> ours;  // routes that we told Tailscale, to take back
    int64_t next = 0;
    std::string token, error, command;
    bool denied = false;  // Tailscale lets only its operator change something
  };
  struct Tail {  // what Tailscale says about itself
    std::string state, name, ip, ends;
    bool port = true;  // it has a network port of its own, tailscale0
    std::vector<std::string> led;  // addresses that lead here now
  };
  void load_remote(bool same_start);
  void save_remote();
  bool remote_open() const;
  void switch_remote(bool on, const std::string& why);
  void look_at_tailscale();
  bool tell_tailscale(const std::vector<std::string>& want);
  void apply_remote();
  json remote_short() const;
  json remote_state();
  void switch_to(bool on);
  void clean();
  void apply();
  void look_for_dhcp(const net::Port* cable, const Network& n, int64_t token);
  void apply_addresses(const std::string& out);
  void apply_routes(const std::string& out, uint32_t gateway);
  void apply_limits();
  void apply_dynamic();
  void run_helpers();
  void read_dns(const std::string& out, uint32_t gateway);
  void answer_plan();
  json plan() const;
  json status();
  json machines();
  json routes();
  json neighbours_of_protocol(std::string& note);
  std::string label(const std::string& key) const;
  json set(const json& c);
  void save_config();
  int run(const std::vector<std::string>& argv, const std::string& in, std::string& out);
  bool ran(const std::vector<std::string>& argv, const std::string& in = "");
  bool vtysh(const std::string& commands, std::string& out);
  void rates();
  void choose_outside();     // the main port or its backup
  void check_internet();
  void take(const Config& c);  // the settings from now on
  bool usable(const std::string& key) const;
  void read_radios();
  void read_usage(bool force);
  void watch();              // notes what changed, for the list of events
  void note(const std::string& kind, const std::string& text);
  json hints(const json& networks) const;
  json suggestion() const;
  json fix(const std::string& id);
  json setup(const json& how);
  json scan(const std::string& key);
  const net::Port* find(const std::string& key) const;
  json internet_state(const std::string& key) const;
  json history() const;
  const Config& active() const { return on_backup_ ? standby_ : config_; }

  net::Env env_;
  Folders dir_;
  Config config_;
  bool on_ = false;
  std::vector<net::Port> ports_;
  std::vector<net::Asleep> asleep_;
  std::map<std::string, std::string> names_;  // key -> interface
  Live live_;
  net::Address out_;
  uint32_t gateway_ = 0;
  int64_t dns_at_ = 0, check_at_ = 0, dns_retry_ = 0, web_retry_ = 0, dyn_at_ = 0, rate_at_ = 0;
  std::string dns_token_, rules_, dnsmasq_, routes_token_, limits_token_, addresses_token_, dyn_set_, dyn_undo_, web_token_;
  std::string rules_error_, address_error_, dyn_error_, web_error_, route_error_, ports_error_, dhcp_error_;
  std::vector<uint32_t> extra_;
  std::vector<std::string> routes_;
  std::map<int, Watch> watch_;
  std::map<std::string, Rate> rate_;
  net::Child names_server_, web_;
  std::string ports_hash_;  // the plan that NetworkManager has
  int64_t agent_seen_ = 0;
  std::vector<std::pair<std::string, Reply>> waiting_;
  bool on_backup_ = false;
  Config standby_;  // the settings with the backup as the internet side
  int64_t main_bad_ = 0, main_good_ = 0, radios_at_ = 0, usage_at_ = 0, watch_at_ = 0, on_since_ = 0;
  std::map<std::string, Reach> reach_;
  std::map<std::string, Radio> radios_;
  std::map<std::string, Usage> usage_;
  std::deque<Event> events_;
  std::map<std::string, Seen> seen_;
  std::map<std::string, std::pair<bool, bool>> ports_before_;  // plugged in, cable
  std::string internet_before_;
  bool watched_ = false;
  Access remote_;
  Tail tail_;
  int64_t off_since_ = 0;
};

}  // namespace zerorouter
