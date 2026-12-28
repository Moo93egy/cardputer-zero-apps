// Everything together: which services are on, the Ethernet port they work on, and the requests of the app.
#pragma once

#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>

#include "box/clock.h"
#include "box/config.h"
#include "box/dhcp.h"
#include "box/files.h"
#include "box/ftp.h"
#include "box/messages.h"
#include "box/tftp.h"
#include "net/env.h"
#include "net/loop.h"

namespace sitebox {

// What the box keeps. `state` stays; `run` is forgotten when the Zero restarts, so every service is off then.
struct Keeper {
  std::function<bool(const std::string& name, const nlohmann::json&)> state, run;
};

class Box {
 public:
  // `dir`: the folder for "files" and "messages".
  Box(net::Loop& loop, net::Env env, const std::string& dir, Config config, Keeper keeper);
  ~Box();
  void load(const nlohmann::json& devices, const nlohmann::json& run);

  void tick();
  bool any_on() const { return dhcp_on_ || files_on_ || time_on_ || log_on_; }
  bool busy() const { return dhcp_.busy() || tftp_.busy(); }
  // `answer` is called once, for the clock a little later.
  void request(const nlohmann::json& j, const std::function<void(nlohmann::json)>& answer);

  // For the demo and the tests: as if it came from the network.
  void dhcp_packet(const uint8_t* p, size_t n);
  Dhcp& dhcp() { return dhcp_; }
  Messages& messages() { return messages_; }
  Transfers& transfers() { return transfers_; }
  TimeServer& time_server() { return time_; }

 private:
  enum class Guard { Idle, Searching, Clear, Found, Failed };  // is there another DHCP server?
  void look_at_port();
  void run_services();
  void run_dhcp();
  void search();
  void close_dhcp();
  void apply_config();
  void save_run();
  nlohmann::json status() const;
  nlohmann::json service(bool on, const std::string& error, const std::string& detail) const;

  net::Loop& loop_;
  net::Env env_;
  Config config_;
  Keeper keeper_;
  Files files_;
  Transfers transfers_;
  Dhcp dhcp_;
  Tftp tftp_;
  Ftp ftp_;
  TimeServer time_;
  Messages messages_;
  bool dhcp_on_ = false, files_on_ = false, time_on_ = false, log_on_ = false;

  // the port
  std::string port_;       // "eth0"; "": there is none
  bool cable_ = false;
  int64_t changes_ = -1;
  uint32_t own_ = 0;       // the address the services answer from; 0: none yet
  int prefix_ = 24;
  bool own_is_fixed_ = false;
  std::string port_error_, held_;
  std::vector<std::string> ports_;
  int64_t had_address_ = -100000, last_look_ = -100000;

  Guard guard_ = Guard::Idle;
  uint32_t other_ = 0;
  std::string guard_error_;
  int64_t next_search_ = 0;
  uint64_t search_id_ = 0;
  uint64_t dhcp_io_ = 0;
  std::string dhcp_iface_;
  std::string dhcp_error_, files_error_, time_error_, log_error_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace sitebox
