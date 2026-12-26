#pragma once

#include <memory>
#include <string>
#include <vector>

#include "net/dns.h"
#include "net/url.h"

namespace portalpass::net {

struct Request {
  std::string method = "GET";
  std::string url;
  std::string body;      // POST, form encoded
  std::string referer;
  std::string user_agent;
  std::string pin;       // accept only this key instead of a trusted certificate (the person agreed)
  bool cookies = true;   // off for the internet check, which must not touch the portal's session
  long timeout_ms = 12000;
};

struct Response {
  long status = 0;  // 0: no answer, see `problem` and `error`
  enum class Problem { None, Name, Connect, Timeout, Certificate, OldTls, Other };
  Problem problem = Problem::None;
  std::string error;     // in plain words
  std::string body;
  std::string location;  // Location header, made absolute
  std::string type;      // Content-Type
  std::string server;    // Server header
  long long date = 0;    // Date header, unix time
  std::string ip;
  int ms = 0;
  bool old_tls = false;  // only worked with outdated encryption
  std::vector<std::string> cookie_names;
  std::string certificate_pem;  // set with Problem::Certificate
};

// One request, no redirects followed: the caller records every step.
class Fetcher {
 public:
  virtual ~Fetcher() = default;
  virtual Response fetch(const Request& r) = 0;
  virtual void forget_cookies() = 0;
};

// libcurl over the given interface with our own name lookups. Not thread safe: one thread owns it.
std::unique_ptr<Fetcher> make_fetcher(Dns& dns);

void global_init();
void global_cleanup();

}  // namespace portalpass::net
