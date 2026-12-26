#include "net/url.h"

#include <arpa/inet.h>

#include <cctype>
#include <cstdlib>

namespace portalpass::net {
namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// Browsers drop tabs and line breaks inside links and spaces around them.
std::string clean(const std::string& s) {
  std::string out;
  for (char c : s) if (c != '\t' && c != '\n' && c != '\r') out += c;
  const size_t a = out.find_first_not_of(' ');
  if (a == std::string::npos) return "";
  return out.substr(a, out.find_last_not_of(' ') - a + 1);
}

std::string escape_spaces(const std::string& s) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (c <= 0x20 || c >= 0x7F || c == '"' || c == '<' || c == '>') {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    } else {
      out += static_cast<char>(c);
    }
  }
  return out;
}

std::string remove_dots(const std::string& path) {
  const size_t q = path.find('?');
  const std::string query = q == std::string::npos ? "" : path.substr(q);
  const std::string p = path.substr(0, q);
  std::vector<std::string> parts;
  bool dir = false;
  size_t i = 1;
  while (i <= p.size()) {
    size_t e = p.find('/', i);
    if (e == std::string::npos) e = p.size();
    const std::string seg = p.substr(i, e - i);
    dir = e < p.size();
    if (seg == "..") {
      if (!parts.empty()) parts.pop_back();
      dir = true;
    } else if (seg == ".") {
      dir = true;
    } else if (seg.empty() && e == p.size()) {
      dir = true;  // "/a/"
    } else {
      parts.push_back(seg);
    }
    i = e + 1;
  }
  std::string out;
  for (const auto& s : parts) out += "/" + s;
  if (dir || out.empty()) out += "/";
  return out + query;
}

bool in_net(const std::string& ip, uint32_t net, int bits) {
  in_addr a{};
  if (inet_pton(AF_INET, ip.c_str(), &a) != 1) return false;
  return (ntohl(a.s_addr) >> (32 - bits)) == (net >> (32 - bits));
}

}  // namespace

std::string Url::host_port() const {
  const std::string h = host.find(':') != std::string::npos ? "[" + host + "]" : host;
  const bool standard = port == (tls() ? 443 : 80);
  return standard ? h : h + ":" + std::to_string(port);
}
std::string Url::origin() const { return scheme + "://" + host_port(); }
std::string Url::str() const { return origin() + path; }

Url parse_url(const std::string& text) {
  Url u;
  std::string s = clean(text);
  const size_t sep = s.find("://");
  if (sep == std::string::npos) return u;
  u.scheme = lower(s.substr(0, sep));
  if (u.scheme != "http" && u.scheme != "https") return u;
  s = s.substr(sep + 3);
  if (const size_t h = s.find('#'); h != std::string::npos) s = s.substr(0, h);
  const size_t end = s.find_first_of("/?");
  std::string auth = s.substr(0, end);
  u.path = end == std::string::npos ? "/" : s.substr(end);
  if (u.path[0] == '?') u.path = "/" + u.path;
  u.path = escape_spaces(u.path);
  if (const size_t at = auth.rfind('@'); at != std::string::npos) auth = auth.substr(at + 1);
  u.port = u.scheme == "https" ? 443 : 80;
  std::string port;
  if (!auth.empty() && auth[0] == '[') {
    const size_t close = auth.find(']');
    if (close == std::string::npos) return u;
    u.host = lower(auth.substr(1, close - 1));
    if (close + 1 < auth.size() && auth[close + 1] == ':') port = auth.substr(close + 2);
  } else {
    const size_t colon = auth.find(':');
    u.host = lower(auth.substr(0, colon));
    if (colon != std::string::npos) port = auth.substr(colon + 1);
  }
  if (!port.empty()) {
    for (char c : port) if (!std::isdigit(static_cast<unsigned char>(c))) return u;
    u.port = port.size() > 5 ? 0 : std::atoi(port.c_str());
  }
  if (u.port < 1 || u.port > 65535 || u.host.empty()) return u;
  for (char c : u.host) {
    const auto uc = static_cast<unsigned char>(c);
    if (!(std::isalnum(uc) || c == '.' || c == '-' || c == '_' || c == ':')) return u;
  }
  u.ok = true;
  return u;
}

std::string resolve(const std::string& base, const std::string& link) {
  const std::string l = clean(link);
  const Url b = parse_url(base);
  if (l.empty() || l[0] == '#') return b.ok ? b.str() : "";
  // A scheme: letters, then ':' before any '/', '?' or '#'.
  const size_t colon = l.find(':');
  if (colon != std::string::npos && colon < l.find_first_of("/?#") && std::isalpha(static_cast<unsigned char>(l[0]))) {
    const Url u = parse_url(l);
    return u.ok ? u.str() : "";
  }
  if (!b.ok) return "";
  if (l.rfind("//", 0) == 0) {
    const Url u = parse_url(b.scheme + ":" + l);
    return u.ok ? u.str() : "";
  }
  const std::string base_path = b.path.substr(0, b.path.find('?'));
  std::string path;
  if (l[0] == '/') path = l;
  else if (l[0] == '?') path = base_path + l;
  else path = base_path.substr(0, base_path.rfind('/') + 1) + l;
  if (const size_t h = path.find('#'); h != std::string::npos) path = path.substr(0, h);
  Url u = b;
  u.path = escape_spaces(remove_dots(path));
  return u.str();
}

std::string url_encode(const std::string& value) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : value) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += static_cast<char>(c);
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out;
}

std::string url_decode(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
        std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
      out += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
      i += 2;
    } else {
      out += s[i] == '+' ? ' ' : s[i];
    }
  }
  return out;
}

std::string form_encode(const Params& params) {
  std::string out;
  for (const auto& [k, v] : params) out += (out.empty() ? "" : "&") + url_encode(k) + "=" + url_encode(v);
  return out;
}

Params parse_query(const std::string& query) {
  Params out;
  size_t pos = 0;
  while (pos < query.size()) {
    size_t e = query.find('&', pos);
    if (e == std::string::npos) e = query.size();
    const std::string part = query.substr(pos, e - pos);
    const size_t eq = part.find('=');
    if (!part.empty()) {
      out.emplace_back(url_decode(part.substr(0, eq)), eq == std::string::npos ? "" : url_decode(part.substr(eq + 1)));
    }
    pos = e + 1;
  }
  return out;
}

bool is_ipv4(const std::string& host) {
  in_addr a{};
  return inet_pton(AF_INET, host.c_str(), &a) == 1;
}
bool in_cgnat(const std::string& ip) { return in_net(ip, 0x64400000u, 10); }
bool is_private(const std::string& ip) {
  return in_net(ip, 0x0A000000u, 8) || in_net(ip, 0xAC100000u, 12) || in_net(ip, 0xC0A80000u, 16) ||
         in_net(ip, 0xA9FE0000u, 16) || in_net(ip, 0x7F000000u, 8) || in_cgnat(ip);
}

}  // namespace portalpass::net
