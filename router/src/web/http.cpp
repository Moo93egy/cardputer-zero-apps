#include "web/http.h"

#include <cctype>
#include <cstdlib>

namespace zerorouter::web {
namespace {
std::string trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
}  // namespace

std::string Request::cookie(const std::string& name) const {
  const auto it = headers.find("cookie");
  if (it == headers.end()) return "";
  const std::string& all = it->second;
  for (size_t at = 0; at < all.size();) {
    const size_t end = std::min(all.find(';', at), all.size()), eq = all.find('=', at);
    if (eq < end && trim(all.substr(at, eq - at)) == name) return trim(all.substr(eq + 1, end - eq - 1));
    at = end + 1;
  }
  return "";
}

Parsed parse(const std::string& in, Request& out) {
  constexpr size_t kHead = 16384, kBody = 256 * 1024;
  const size_t end = in.find("\r\n\r\n");
  if (end == std::string::npos) return in.size() > kHead ? Parsed::Bad : Parsed::More;
  if (end > kHead) return Parsed::Bad;
  Request r;
  const size_t first = in.find("\r\n"), a = in.find(' '), b = a == std::string::npos ? a : in.find(' ', a + 1);
  if (b == std::string::npos || b > first || in.compare(b + 1, 7, "HTTP/1.") != 0) return Parsed::Bad;
  r.method = in.substr(0, a), r.path = in.substr(a + 1, b - a - 1);
  for (size_t at = first + 2; at < end;) {
    const size_t stop = in.find("\r\n", at), colon = in.find(':', at);
    if (colon == std::string::npos || colon > stop) return Parsed::Bad;
    std::string name = in.substr(at, colon - at);
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!r.headers.emplace(name, trim(in.substr(colon + 1, stop - colon - 1))).second && name == "content-length") return Parsed::Bad;
    at = stop + 2;
  }
  if (r.headers.count("transfer-encoding")) return Parsed::Bad;
  size_t length = 0;
  if (const auto it = r.headers.find("content-length"); it != r.headers.end()) {
    if (it->second.empty() || it->second.size() > 7 || it->second.find_first_not_of("0123456789") != std::string::npos) return Parsed::Bad;
    length = static_cast<size_t>(std::atol(it->second.c_str()));
  }
  if (length > kBody) return Parsed::Bad;
  if (in.size() < end + 4 + length) return Parsed::More;
  r.body = in.substr(end + 4, length);
  out = std::move(r);
  return Parsed::Done;
}

std::string answer(int code, const std::string& type, const std::string& body, const std::string& more) {
  const char* t = code == 200 ? "OK" : code == 401 ? "Unauthorized" : code == 403 ? "Forbidden" : code == 404 ? "Not Found" : code == 429 ? "Too Many Requests" : "Bad Request";
  return "HTTP/1.1 " + std::to_string(code) + " " + t + "\r\nContent-Type: " + type + "\r\nContent-Length: " + std::to_string(body.size()) +
         "\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\n"
         "Content-Security-Policy: default-src 'none'; style-src 'self'; script-src 'self'; connect-src 'self'; img-src 'self' data:; base-uri 'none'; form-action 'none'; frame-ancestors 'none'\r\n" + more + "\r\n" + body;
}

}  // namespace zerorouter::web
