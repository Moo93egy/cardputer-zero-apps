#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "net/dns.h"

namespace portalpass::net {

// A small HTTP proxy on 127.0.0.1 for the browser. The browser then uses the Wi-Fi's own name server and
// interface, whatever a VPN did to the system, and every failed connection has a reason we can show.
class LocalProxy {
 public:
  explicit LocalProxy(Dns& dns) : dns_(dns) {}
  ~LocalProxy() { stop(); }
  bool start();
  void stop();
  int port() const { return port_; }
  // Called from other threads: "login.example.com:443", "" or the reason it failed.
  std::function<void(const std::string& target, const std::string& error)> on_connect;

 private:
  void loop();
  void serve(int client);
  int dial(const std::string& host, int port, std::string& error);
  Dns& dns_;
  int listener_ = -1;
  int port_ = 0;
  std::atomic<bool> stopping_{false};
  std::atomic<int> active_{0};
  std::thread thread_;
};

}  // namespace portalpass::net
