// Gives the Zero's own clock to devices (SNTP, RFC 4330 and 5905), and says honestly how good it is.
#pragma once

#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <string>

#include "net/env.h"
#include "net/loop.h"

namespace sitebox {

struct Quality {
  std::string source;  // "internet", "hand", "unknown", "wrong"
  int64_t since = 0;   // when it was set
};

class TimeServer {
 public:
  struct Asker {
    int64_t last = 0;
    uint64_t count = 0;
    bool set = false;  // false: it asked while the clock was wrong and got no time
  };
  TimeServer(net::Loop& loop, const net::Env& env) : loop_(loop), env_(env) {}
  ~TimeServer() { stop(); }
  bool start(const std::string& iface, std::string& error);
  void stop();
  Quality quality() const;
  void set_by_hand(int64_t unix_time) { by_hand_ = unix_time; }
  int64_t by_hand() const { return by_hand_; }
  // The answer to a question, "" for something else.
  std::string answer(const std::string& question, uint32_t from, uint64_t received, uint64_t now);
  nlohmann::json askers() const;
  size_t asker_count() const { return askers_.size(); }

 private:
  net::Loop& loop_;
  const net::Env& env_;
  std::string iface_;
  uint64_t io_ = 0;
  int64_t by_hand_ = 0;
  std::map<uint32_t, Asker> askers_;
};

uint64_t ntp_now();  // seconds since 1900 and their fraction

}  // namespace sitebox
