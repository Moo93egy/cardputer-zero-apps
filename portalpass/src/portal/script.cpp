#include "portal/script.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <regex>

namespace portalpass::portal {
namespace {

using Do = Piece::Step::Do;

bool space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }
bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && space(s[a])) ++a;
  while (b > a && space(s[b - 1])) --b;
  return s.substr(a, b - a);
}

size_t find_word(const std::string& s, const std::string& w, size_t from) {
  for (size_t p = from; !w.empty() && (p = s.find(w, p)) != std::string::npos; ++p) {
    if ((p == 0 || !word_char(s[p - 1])) && (p + w.size() >= s.size() || !word_char(s[p + w.size()]))) return p;
  }
  return std::string::npos;
}

// A '/' starts a regular expression where a value is expected.
bool starts_regex(const std::string& s, size_t i) {
  while (i > 0 && space(s[i - 1])) --i;
  return i == 0 || std::string("(,=:[!&|?{};+").find(s[i - 1]) != std::string::npos;
}

// The position after the string or regular expression that starts at i.
size_t skip_quoted(const std::string& s, size_t i) {
  const char q = s[i++];
  bool in_class = false;
  for (; i < s.size(); ++i) {
    if (s[i] == '\\') ++i;
    else if (q == '/' && s[i] == '[') in_class = true;
    else if (q == '/' && s[i] == ']') in_class = false;
    else if (s[i] == q && !in_class) return i + 1;
    else if (s[i] == '\n' && q != '`') return i;
  }
  return s.size();
}

bool quoted_at(const std::string& s, size_t i) { return s[i] == '"' || s[i] == '\'' || s[i] == '`' || (s[i] == '/' && starts_regex(s, i)); }

std::vector<std::string> split(const std::string& s, char by) {
  std::vector<std::string> out(1);
  int depth = 0;
  for (size_t i = 0; i < s.size();) {
    if (quoted_at(s, i)) {
      const size_t e = skip_quoted(s, i);
      out.back() += s.substr(i, e - i);
      i = e;
      continue;
    }
    if (s[i] == '(' || s[i] == '[' || s[i] == '{') ++depth;
    if (s[i] == ')' || s[i] == ']' || s[i] == '}') --depth;
    if (s[i] == by && depth == 0) out.emplace_back();
    else out.back() += s[i];
    ++i;
  }
  for (auto& p : out) p = trim(p);
  return out;
}

bool literal(const std::string& s, std::string& out) {
  if (s.size() < 2 || (s[0] != '"' && s[0] != '\'') || skip_quoted(s, 0) != s.size() || s.find('\\') != std::string::npos) return false;
  out = s.substr(1, s.size() - 2);
  return true;
}

bool number(const std::string& s, size_t& out) {
  if (s.empty() || s.size() > 6 || !std::all_of(s.begin(), s.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) return false;
  out = static_cast<size_t>(std::atol(s.c_str()));
  return true;
}

bool read_step(const std::string& name, const std::vector<std::string>& args, Piece::Step& st) {
  const bool none = args.size() == 1 && args[0].empty();
  if (name == "trim" && none) return st.what = Do::Trim, true;
  if ((name == "toLowerCase" || name == "toLocaleLowerCase") && none) return st.what = Do::Lower, true;
  if ((name == "toUpperCase" || name == "toLocaleUpperCase") && none) return st.what = Do::Upper, true;
  if (name == "substring" || name == "substr" || name == "slice") {
    st.what = Do::Cut;
    if (args.size() > 2 || !number(args[0], st.from)) return false;
    if (args.size() == 1) return true;
    if (!number(args[1], st.to)) return false;
    if (name == "substr") st.to += st.from;
    if (name == "substring" && st.to < st.from) std::swap(st.from, st.to);
    return true;
  }
  if (name != "replace" || args.size() != 2 || !literal(args[1], st.with) || st.with.find('$') != std::string::npos) return false;
  st.what = Do::Replace;
  if (args[0].empty()) return false;
  if (args[0][0] != '/') {  // a plain text, replaced once
    std::string t;
    if (!literal(args[0], t)) return false;
    for (char c : t) {
      if (!std::isalnum(static_cast<unsigned char>(c)) && !space(c) && static_cast<unsigned char>(c) < 128) st.pattern += '\\';
      st.pattern += c;
    }
    return true;
  }
  const size_t end = args[0].rfind('/');
  if (end < 2) return false;
  st.pattern = args[0].substr(1, end - 1);
  for (char f : args[0].substr(end + 1)) {
    if (f == 'g') st.all = true;
    else if (f == 'i') st.any_case = true;
    else return false;
  }
  try {
    const std::regex test(st.pattern);
  } catch (const std::regex_error&) {
    return false;
  }
  return true;
}

struct Reader {
  const std::string& js;
  const std::map<std::string, std::string>& boxes;

  bool value(const std::string& rhs, size_t at, Recipe& out, int depth) {
    if (depth > 6) return false;
    out.clear();
    for (const auto& term : split(rhs, '+')) {
      Recipe r;
      if (!one(term, at, r, depth)) return false;
      out.insert(out.end(), r.begin(), r.end());
    }
    return out.size() <= 12;
  }

  bool one(std::string s, size_t at, Recipe& out, int depth) {
    if (std::string t; literal(s, t)) {
      out = {{"", t, {}}};
      return true;
    }
    // Take the calls at the end off: base.replace(...).substring(0, 11)
    std::vector<Piece::Step> steps;
    while (!s.empty() && s.back() == ')') {
      size_t open = std::string::npos;
      std::vector<size_t> opened;
      for (size_t i = 0; i < s.size();) {
        if (quoted_at(s, i)) {
          i = skip_quoted(s, i);
          continue;
        }
        if (s[i] == '(') opened.push_back(i);
        if (s[i] == ')') {
          if (opened.empty()) return false;
          open = opened.back();
          opened.pop_back();
        }
        ++i;
      }
      if (open == std::string::npos || !opened.empty()) return false;
      size_t n = open;
      while (n > 0 && word_char(s[n - 1])) --n;
      if (n == open) {  // (a + b)
        if (open != 0) return false;
        s = s.substr(1, s.size() - 2);
        break;
      }
      Piece::Step st;
      if (n == 0 || s[n - 1] != '.' || !read_step(s.substr(n, open - n), split(s.substr(open + 1, s.size() - open - 2), ','), st)) return false;
      steps.insert(steps.begin(), st);
      s = trim(s.substr(0, n - 1));
    }
    if (!base(s, at, out, depth)) return false;
    // Cutting a joined value needs the joined text.
    if (!steps.empty() && out.size() != 1) return false;
    for (const auto& st : steps) out[0].steps.push_back(st);
    return true;
  }

  bool base(const std::string& s, size_t at, Recipe& out, int depth) {
    if (std::string t; literal(s, t)) {
      out = {{"", t, {}}};
      return true;
    }
    if (s.size() > 6 && s.compare(s.size() - 6, 6, ".value") == 0) {
      std::string found;
      for (const auto& [name, box] : boxes) {
        if (find_word(s, name, 0) == std::string::npos) continue;
        if (!found.empty() && found != box) return false;
        found = box;
      }
      if (found.empty()) return false;
      out = {{found, "", {}}};
      return true;
    }
    if (split(s, '+').size() > 1) return value(s, at, out, depth + 1);
    if (s.empty() || !std::all_of(s.begin(), s.end(), word_char) || std::isdigit(static_cast<unsigned char>(s[0]))) return false;
    // A variable: follow what the same function did to it before.
    size_t from = 0;
    for (size_t p = 0; (p = find_word(js, "function", p)) != std::string::npos && p < at; ++p) from = p;
    bool known = false;
    for (const auto& a : assignments(js, s, "")) {
      if (a.at < from || a.at >= at || (a.at > 0 && js[a.at - 1] == '.')) continue;
      Recipe r;
      if (find_word(a.value, s, 0) != std::string::npos) {  // x = x.substring(0, 11)
        if (!known || a.value.compare(0, s.size(), s) != 0) return false;
        const std::map<std::string, std::string> self = {{s, s}};
        Reader own{js, self};
        if (!own.one(s + ".value" + a.value.substr(s.size()), a.at, r, depth + 1)) return false;
        if (r.size() != 1 || out.size() != 1) return false;
        // "if (x.length > 11)" only guards the cut and changes nothing for shorter texts.
        const bool cut = r[0].steps.size() == 1 && r[0].steps[0].what == Do::Cut && r[0].steps[0].from == 0;
        if (!a.guard.empty() && !(cut && a.guard.find(s + ".length") != std::string::npos)) return false;
        for (const auto& st : r[0].steps) out[0].steps.push_back(st);
        continue;
      }
      if (!a.guard.empty() || !value(a.value, a.at, r, depth + 1)) return false;
      out = r;
      known = true;
    }
    return known;
  }
};

}  // namespace

std::string strip_comments(const std::string& js) {
  std::string out;
  for (size_t i = 0; i < js.size();) {
    if (js.compare(i, 2, "//") == 0) {
      i = std::min(js.find('\n', i), js.size());
    } else if (js.compare(i, 2, "/*") == 0) {
      const size_t e = js.find("*/", i + 2);
      i = e == std::string::npos ? js.size() : e + 2;
    } else if (quoted_at(js, i)) {
      const size_t e = skip_quoted(js, i);
      out += js.substr(i, e - i);
      i = e;
    } else {
      out += js[i++];
    }
  }
  return out;
}

std::vector<Assignment> assignments(const std::string& js, const std::string& name, const std::string& property) {
  std::vector<Assignment> out;
  for (size_t p = 0; (p = find_word(js, name, p)) != std::string::npos; ++p) {
    size_t q = p + name.size();
    if (!property.empty()) {
      while (q < js.size() && (js[q] == '"' || js[q] == '\'' || js[q] == ')' || js[q] == ']' || space(js[q]))) ++q;
      if (js.compare(q, property.size() + 1, "." + property) != 0) continue;
      q += property.size() + 1;
    }
    while (q < js.size() && space(js[q])) ++q;
    if (q + 1 >= js.size() || js[q] != '=' || js[q + 1] == '=') continue;
    Assignment a;
    a.at = p;
    size_t e = q + 1;
    int depth = 0;
    for (; e < js.size(); ++e) {
      while (e < js.size() && quoted_at(js, e)) e = skip_quoted(js, e);
      if (e >= js.size()) break;
      const char c = js[e];
      if (c == '(' || c == '[' || c == '{') ++depth;
      if ((c == ')' || c == ']' || c == '}') && --depth < 0) break;
      if (depth == 0 && (c == ';' || c == ',')) break;
      if (depth == 0 && c == '\n') {  // goes on when a joining sign stands at the line's end or the next line's start
        const std::string sofar = trim(js.substr(q + 1, e - q - 1));
        const size_t n = js.find_first_not_of(" \t\r\n", e);
        if (!sofar.empty() && sofar.back() != '+' && (n == std::string::npos || (js[n] != '+' && js[n] != '.'))) break;
      }
    }
    a.value = trim(js.substr(q + 1, std::min(e, js.size()) - q - 1));
    // Back to the start of the statement: is there an "if (...)" right before it?
    size_t b = p;
    while (b > 0 && js[b - 1] != ';' && js[b - 1] != '{' && js[b - 1] != '}' && js[b - 1] != '\n') --b;
    size_t g = b;
    const std::string lead = js.substr(b, p - b);
    if (const size_t i = find_word(lead, "if", 0); i != std::string::npos) {
      a.guard = lead.substr(i);
    } else {
      while (g > 0 && (space(js[g - 1]) || js[g - 1] == '{')) --g;
      if (g > 0 && js[g - 1] == ')') {
        const size_t line = js.find_last_of(";}\n", g - 1);
        const std::string before = js.substr(line == std::string::npos ? 0 : line + 1, g - (line == std::string::npos ? 0 : line + 1));
        for (const char* w : {"if", "for", "while"}) if (find_word(before, w, 0) != std::string::npos) a.guard = trim(before);
      } else if (g >= 4 && js.compare(g - 4, 4, "else") == 0) {
        a.guard = "else";
      }
    }
    out.push_back(a);
  }
  return out;
}

bool read_recipe(const std::string& js, const Assignment& from, const std::map<std::string, std::string>& boxes, Recipe& out) {
  Reader r{js, boxes};
  if (from.guard.empty() && r.value(from.value, from.at, out, 0)) return true;
  out.clear();
  return false;
}

std::string cook(const Recipe& r, const std::map<std::string, std::string>& values) {
  std::string out;
  for (const auto& p : r) {
    std::string v = p.text;
    if (!p.box.empty()) {
      auto it = values.find(p.box);
      v = it == values.end() ? "" : it->second.substr(0, 500);
    }
    for (const auto& s : p.steps) {
      switch (s.what) {
        case Do::Trim: v = trim(v); break;
        case Do::Lower: for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); break;
        case Do::Upper: for (char& c : v) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); break;
        case Do::Cut: v = s.from >= v.size() || s.to <= s.from ? "" : v.substr(s.from, s.to - s.from); break;
        case Do::Replace:
          try {
            const std::regex re(s.pattern, s.any_case ? std::regex::ECMAScript | std::regex::icase : std::regex::ECMAScript);
            v = std::regex_replace(v, re, s.with, s.all ? std::regex_constants::format_default : std::regex_constants::format_first_only);
          } catch (const std::regex_error&) {
          }
          break;
      }
    }
    out += v;
  }
  return out;
}

std::string describe(const Recipe& r) {
  std::string out;
  for (const auto& p : r) out += (out.empty() ? "" : " + ") + (p.box.empty() ? "text" : p.box) + (p.steps.empty() ? "" : " (changed)");
  return out;
}

}  // namespace portalpass::portal
