#include "demo/demo.h"

#include <ctime>

namespace portalpass::demo {
namespace {

const char* kLogin = R"HTML(<!doctype html><html><head><title>Riverside Guest Wi-Fi</title></head><body>
<h2>Welcome to Riverside</h2>%MSG%
<form method="post" action="https://wlc.riverside.example/login.html">
<label for="u">User name</label><input type="text" id="u" name="username">
<label for="p">ID</label><input type="password" id="p" name="password">
<label><input type="checkbox" name="terms" value="yes"> I accept the terms of use</label>
<input type="hidden" name="buttonClicked" value="0">
<input type="submit" name="Submit" value="Sign in"></form></body></html>)HTML";

std::string login_page(const std::string& message) {
  std::string h = kLogin;
  h.replace(h.find("%MSG%"), 5, message);
  return h;
}

}  // namespace

net::Response DemoPortal::fetch(const net::Request& q) {
  net::Response r;
  const net::Url u = net::parse_url(q.url);
  r.ip = "10.20.0.1";
  r.ms = 42;
  r.type = "text/html";
  r.date = static_cast<long long>(std::time(nullptr));
  r.status = 200;
  if (u.host == "wlc.riverside.example" && q.method == "POST") {
    std::string user, id, terms;
    for (const auto& [k, v] : net::parse_query(q.body)) {
      if (k == "username") user = v;
      if (k == "password") id = v;
      if (k == "terms") terms = v;
    }
    if (terms.empty()) r.body = login_page("<p class=error>Error: please accept the terms of use.</p>");
    else if (user != "guest" || id != "1234") r.body = login_page("<p class=error>Invalid user name or ID. Please try again.</p>");
    else {
      open = true;
      r.body = "<html><head><title>Signed in</title></head><body>You are signed in.</body></html>";
    }
    return r;
  }
  if (u.host == "portal.riverside.example") {
    r.body = login_page("");
    return r;
  }
  if (open) {
    r.ip = "203.0.113.7";
    if (u.path == "/generate_204") r.status = 204;
    else r.body = "success\n", r.type = "text/plain";
    return r;
  }
  r.status = 302;
  r.location = "https://portal.riverside.example/guest?mac=02-00-00-00-00-01&ssid=Riverside-Work&url=" + net::url_encode(q.url);
  return r;
}

net::NetInfo demo_network() {
  net::NetInfo n;
  n.manager = n.connected = n.wifi = true;
  n.interface = n.default_interface = "wlan0";
  n.connection = n.ssid = "Riverside-Work";
  n.signal = 71;
  n.mac = "02:00:00:00:00:01";
  n.ip = "10.20.3.44/20";
  n.gateway = "10.20.0.1";
  n.dns = {"10.20.0.1"};
  n.system_dns = {"100.100.100.100"};
  n.tailscale = n.tailscale_dns = true;
  return n;
}

portal::Engine::Env demo_env(DemoPortal& portal) {
  portal::Engine::Env e;
  e.netinfo = demo_network;
  e.network_lookup = [](const std::string&) { return net::Dns::Answer{"10.20.0.1", "", "10.20.0.1"}; };
  e.system_lookup = [](const std::string&) { return net::Dns::Answer{"", "no answer from the name server", ""}; };
  e.fetcher = &portal;
  return e;
}

}  // namespace portalpass::demo
