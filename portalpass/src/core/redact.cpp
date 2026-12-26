#include "core/redact.h"

#include <algorithm>
#include <cctype>

#include "net/url.h"

namespace portalpass {
namespace {

bool hex(char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }
bool token_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '+' || c == '='; }

void replace_all(std::string& s, const std::string& what, const std::string& with) {
  for (size_t p = 0; (p = s.find(what, p)) != std::string::npos; p += with.size()) s.replace(p, what.size(), with);
}

// A run of 16 or more token characters that holds digits and letters is an id, not a word.
std::string mask_tokens(const std::string& s) {
  std::string out;
  size_t i = 0;
  while (i < s.size()) {
    if (!token_char(s[i])) {
      out += s[i++];
      continue;
    }
    size_t e = i;
    int digits = 0, letters = 0;
    while (e < s.size() && token_char(s[e])) {
      if (std::isdigit(static_cast<unsigned char>(s[e]))) ++digits;
      else if (std::isalpha(static_cast<unsigned char>(s[e]))) ++letters;
      ++e;
    }
    const size_t n = e - i;
    if ((n >= 16 && digits >= 3 && letters >= 1) || (n >= 12 && digits >= static_cast<int>(n) - 1)) out += "<" + std::to_string(n) + " chars>";
    else out += s.substr(i, n);
    i = e;
  }
  return out;
}

}  // namespace

std::string mask_macs(const std::string& s) {
  std::string out = s;
  for (size_t i = 0; i + 17 <= out.size(); ++i) {
    if (i > 0 && hex(out[i - 1])) continue;
    const char sep = out[i + 2];
    if (sep != ':' && sep != '-') continue;
    bool ok = true;
    for (size_t k = 0; k < 17 && ok; ++k) ok = k % 3 == 2 ? out[i + k] == sep : hex(out[i + k]);
    if (!ok || (i + 17 < out.size() && hex(out[i + 17]))) continue;
    for (size_t k = 9; k < 17; ++k) if (k % 3 != 2) out[i + k] = 'x';
    i += 16;
  }
  return out;
}

void Redactor::add_secret(const std::string& s) {
  // One or two characters would black out ordinary words.
  if (s.size() < 3 || std::find(secrets_.begin(), secrets_.end(), s) != secrets_.end()) return;
  secrets_.push_back(s);
  const std::string enc = net::url_encode(s);
  if (enc != s) secrets_.push_back(enc);
  std::sort(secrets_.begin(), secrets_.end(), [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
}

std::string Redactor::text(const std::string& s) const {
  std::string out = s;
  for (const auto& sec : secrets_) replace_all(out, sec, "***");
  // URLs inside the text lose their query values.
  for (size_t p = 0; (p = out.find("://", p)) != std::string::npos;) {
    size_t a = p;
    while (a > 0 && std::isalpha(static_cast<unsigned char>(out[a - 1]))) --a;
    size_t e = p + 3;
    while (e < out.size() && !std::isspace(static_cast<unsigned char>(out[e])) && out[e] != '"' && out[e] != '\'' && out[e] != '<' && out[e] != ')') ++e;
    const std::string safe = url(out.substr(a, e - a));
    out.replace(a, e - a, safe);
    p = a + std::max<size_t>(safe.size(), 1);
  }
  return mask_tokens(mask_macs(out));
}

std::string Redactor::url(const std::string& full) const {
  std::string s = full;
  if (const size_t h = s.find('#'); h != std::string::npos) s = s.substr(0, h);
  const size_t q = s.find('?');
  std::string path = s.substr(0, q);
  for (const auto& sec : secrets_) replace_all(path, sec, "***");
  if (const size_t semi = path.find(';'); semi != std::string::npos) path = path.substr(0, semi) + ";...";
  path = mask_tokens(mask_macs(path));
  if (q == std::string::npos) return path;
  std::string out = path + "?";
  bool first = true;
  for (const auto& [k, v] : net::parse_query(s.substr(q + 1))) {
    if (!first) out += '&';
    first = false;
    out += mask_tokens(k);
    if (!v.empty()) out += "=<" + std::to_string(v.size()) + ">";
  }
  return out;
}

}  // namespace portalpass
