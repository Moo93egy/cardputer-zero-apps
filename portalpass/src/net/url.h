#pragma once

#include <string>
#include <utility>
#include <vector>

namespace portalpass::net {

struct Url {
  bool ok = false;
  std::string scheme;  // "http" or "https"
  std::string host;    // lower case, IPv6 without brackets
  int port = 0;
  std::string path;    // starts with '/', with the query, without the #fragment

  bool tls() const { return scheme == "https"; }
  std::string host_port() const;  // "host" or "host:8443"
  std::string origin() const;     // "https://host:8443"
  std::string str() const;
};

Url parse_url(const std::string& text);
// Resolves a link as a browser does ("next.html", "/login", "?a=b", "//host/x", "https://...").
// Returns "" for links that are not http(s) (javascript:, mailto:).
std::string resolve(const std::string& base, const std::string& link);

std::string url_encode(const std::string& value);  // RFC 3986
std::string url_decode(const std::string& value);
using Params = std::vector<std::pair<std::string, std::string>>;
std::string form_encode(const Params& params);  // application/x-www-form-urlencoded
Params parse_query(const std::string& query);

bool is_ipv4(const std::string& host);
bool in_cgnat(const std::string& ip);    // 100.64.0.0/10, the range Tailscale uses too
bool is_private(const std::string& ip);  // 10/8, 172.16/12, 192.168/16, 169.254/16, 127/8, 100.64/10

}  // namespace portalpass::net
