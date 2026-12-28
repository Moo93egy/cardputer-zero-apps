// The router: compares what the settings ask for with what is there, twice a second, and changes what differs.
#pragma once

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
  // Nothing left to do when it is off: NetworkManager's profiles are gone too.
  bool idle() const { return !on_; }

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
  };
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

  net::Env env_;
  Folders dir_;
  Config config_;
  bool on_ = false;
  std::vector<net::Port> ports_;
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
};

}  // namespace zerorouter
