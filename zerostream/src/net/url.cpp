#include "net/url.h"

#include <algorithm>
#include <cctype>

namespace zerostream::net {
namespace {

std::string trim(const std::string& s) {
  size_t a = 0;
  size_t b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool looks_like_ipv4(const std::string& host) {
  int dots = 0;
  for (char c : host) {
    if (c == '.') ++dots;
    else if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  }
  return dots == 3;
}

void add_unique(std::vector<std::string>& out, const std::string& v) {
  if (std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
}

}  // namespace

std::string url_encode(const std::string& value) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  out.reserve(value.size() * 3);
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

std::optional<int> parse_port(const std::string& text) {
  if (text.empty() || text.size() > 5) return std::nullopt;
  int v = 0;
  for (char c : text) {
    if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
    v = v * 10 + (c - '0');
  }
  if (v < 1 || v > 65535) return std::nullopt;
  return v;
}

std::string normalize_base(const std::string& url) {
  std::string s = trim(url);
  while (!s.empty() && s.back() == '/') s.pop_back();
  return s;
}

std::vector<std::string> candidate_addresses(const std::string& typed) {
  std::vector<std::string> out;
  std::string s = trim(typed);
  if (s.empty()) return out;

  // A pasted browser address: drop the "#/home.html" part and a "/web" tail.
  if (auto hash = s.find('#'); hash != std::string::npos) s = s.substr(0, hash);
  if (auto q = s.find('?'); q != std::string::npos) s = s.substr(0, q);

  std::string scheme;
  const std::string ls = lower(s);
  if (ls.rfind("http://", 0) == 0) {
    scheme = "http";
    s = s.substr(7);
  } else if (ls.rfind("https://", 0) == 0) {
    scheme = "https";
    s = s.substr(8);
  }

  // host[:port][/path]
  std::string path;
  if (auto slash = s.find('/'); slash != std::string::npos) {
    path = s.substr(slash);
    s = s.substr(0, slash);
  }
  while (!path.empty() && path.back() == '/') path.pop_back();
  for (const char* tail : {"/web/index.html", "/web"}) {
    const std::string t = tail;
    if (path.size() >= t.size() && lower(path.substr(path.size() - t.size())) == t) {
      path = path.substr(0, path.size() - t.size());
    }
  }

  std::string host = s;
  std::optional<int> port;
  if (auto colon = s.rfind(':'); colon != std::string::npos && s.find(']') == std::string::npos) {
    host = s.substr(0, colon);
    port = parse_port(s.substr(colon + 1));
    if (!port) return {};  // "host:abc" or "host:99999" is not an address
  }
  if (host.empty()) return {};
  for (char c : host) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (!(std::isalnum(u) || c == '.' || c == '-' || c == '_' || c == '[' || c == ']' || c == ':')) return {};
  }

  auto make = [&](const std::string& sch, std::optional<int> p) {
    std::string u = sch + "://" + host;
    if (p) u += ":" + std::to_string(*p);
    return u + path;
  };

  const std::string lh = lower(host);
  const bool mdns = lh.size() > 6 && lh.compare(lh.size() - 6, 6, ".local") == 0;
  const bool local = looks_like_ipv4(host) || host.find('.') == std::string::npos || mdns;
  if (!scheme.empty()) {
    add_unique(out, make(scheme, port));
    if (!port) add_unique(out, make(scheme, 8096));
  } else if (port) {
    add_unique(out, make(*port == 443 || *port == 8920 ? "https" : "http", port));
    add_unique(out, make(*port == 443 || *port == 8920 ? "http" : "https", port));
  } else if (local) {
    add_unique(out, make("http", 8096));
    add_unique(out, make("http", std::nullopt));
    add_unique(out, make("https", 8920));
    add_unique(out, make("https", std::nullopt));
  } else {
    add_unique(out, make("https", std::nullopt));
    add_unique(out, make("http", std::nullopt));
    add_unique(out, make("http", 8096));
    add_unique(out, make("https", 8920));
  }
  return out;
}

}  // namespace zerostream::net
