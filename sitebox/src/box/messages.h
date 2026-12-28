// Collects the messages of devices (syslog, RFC 3164 and 5424, over UDP and TCP), in memory and in a file per day.
#pragma once

#include <cstdio>
#include <deque>
#include <map>
#include <nlohmann/json.hpp>
#include <string>

#include "net/env.h"
#include "net/loop.h"

namespace sitebox {

struct Message {
  uint64_t id = 0;
  int64_t time = 0;  // when it arrived, by the Zero's clock
  uint32_t from = 0;
  int severity = 5, facility = 1;
  std::string host, app, text;
};
Message parse_syslog(const std::string& packet);

class Messages {
 public:
  Messages(net::Loop& loop, const net::Env& env, std::string dir);
  ~Messages();
  bool start(const std::string& iface, std::string& error);
  void stop();
  void add(uint32_t from, const std::string& packet);
  void tick();  // writes the file now and then
  nlohmann::json after(uint64_t id) const;  // oldest first, at most 300
  uint64_t count() const { return next_ - 1; }
  uint64_t problems() const { return problems_; }

 private:
  struct Client {
    uint64_t io = 0;
    uint32_t ip = 0;
    std::string in;
  };
  void on_client(uint64_t id);
  void write(const Message& m);
  void tidy();
  net::Loop& loop_;
  const net::Env& env_;
  std::string dir_, iface_, day_;
  uint64_t udp_ = 0, tcp_ = 0, next_ = 1, next_client_ = 1, problems_ = 0;
  std::map<uint64_t, Client> clients_;
  std::deque<Message> items_;
  std::FILE* file_ = nullptr;
  uint64_t written_ = 0;
  int part_ = 1;
  bool full_ = false;
  int64_t flushed_ = 0;
};

const char* severity_word(int severity);

}  // namespace sitebox
