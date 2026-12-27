#include "portal/html.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <regex>

#include "net/url.h"

namespace portalpass::portal {
namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
bool space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

std::string squash(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    const bool nbsp = s[i] == '\xC2' && i + 1 < s.size() && s[i + 1] == '\xA0';
    if (nbsp) ++i;
    if (nbsp || space(s[i])) {
      if (!out.empty() && out.back() != ' ') out += ' ';
    } else {
      out += s[i];
    }
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

void put_utf8(std::string& out, unsigned long cp) {
  if (cp == 0 || cp > 0x10FFFF) return;
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 63));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 63));
    out += static_cast<char>(0x80 | (cp & 63));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 63));
    out += static_cast<char>(0x80 | ((cp >> 6) & 63));
    out += static_cast<char>(0x80 | (cp & 63));
  }
}

struct Tag {
  std::string name;
  bool closing = false;
  std::map<std::string, std::string> attrs;
  const std::string& attr(const std::string& k) const {
    static const std::string empty;
    auto it = attrs.find(k);
    return it == attrs.end() ? empty : it->second;
  }
  bool has(const std::string& k) const { return attrs.count(k) != 0; }
};

// Reads the tag at html[i] == '<'. Returns the position after it.
size_t read_tag(const std::string& h, size_t i, Tag& t) {
  ++i;
  if (i < h.size() && h[i] == '/') t.closing = true, ++i;
  while (i < h.size() && !space(h[i]) && h[i] != '>' && h[i] != '/') t.name += h[i++];
  t.name = lower(t.name);
  while (i < h.size() && h[i] != '>') {
    if (space(h[i]) || h[i] == '/') {
      ++i;
      continue;
    }
    std::string k, v;
    while (i < h.size() && !space(h[i]) && h[i] != '=' && h[i] != '>' && h[i] != '/') k += h[i++];
    while (i < h.size() && space(h[i])) ++i;
    if (i < h.size() && h[i] == '=') {
      ++i;
      while (i < h.size() && space(h[i])) ++i;
      if (i < h.size() && (h[i] == '"' || h[i] == '\'')) {
        const char q = h[i++];
        while (i < h.size() && h[i] != q) v += h[i++];
        ++i;
      } else {
        while (i < h.size() && !space(h[i]) && h[i] != '>') v += h[i++];
      }
    }
    if (k.empty()) {
      ++i;  // a stray '=' or quote
      continue;
    }
    t.attrs.emplace(lower(k), decode_entities(v));
  }
  return std::min(i + 1, h.size());
}

bool is_block(const std::string& n) {
  static const char* kBlocks[] = {"p", "div", "br", "h1", "h2", "h3", "h4", "h5", "h6", "li", "ul", "ol", "tr", "td", "th", "table",
                                  "form", "section", "article", "header", "footer", "label", "option", "select", "button", "center",
                                  "fieldset", "legend", "hr", "body", "main", "nav", "dt", "dd"};
  return std::any_of(std::begin(kBlocks), std::end(kBlocks), [&](const char* b) { return n == b; });
}

bool hidden_style(const Tag& t) {
  std::string s;
  for (char c : lower(t.attr("style"))) if (!space(c)) s += c;
  return s.find("display:none") != std::string::npos || s.find("visibility:hidden") != std::string::npos;
}

std::string wispr_value(const std::string& html, const std::string& tag) {
  const size_t a = html.find("<" + tag + ">");
  if (a == std::string::npos) return "";
  const size_t s = a + tag.size() + 2, e = html.find("</" + tag + ">", s);
  if (e == std::string::npos) return "";
  std::string v = squash(html.substr(s, e - s));
  if (v.rfind("<![CDATA[", 0) == 0) v = v.substr(9, v.size() > 12 ? v.size() - 12 : 0);
  return decode_entities(v);
}

}  // namespace

std::string decode_entities(const std::string& s) {
  static const std::map<std::string, unsigned long> kNames = {
      {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", 0xA0}, {"copy", 0xA9}, {"reg", 0xAE},
      {"auml", 0xE4}, {"ouml", 0xF6}, {"uuml", 0xFC}, {"Auml", 0xC4}, {"Ouml", 0xD6}, {"Uuml", 0xDC}, {"szlig", 0xDF},
      {"eacute", 0xE9}, {"egrave", 0xE8}, {"agrave", 0xE0}, {"ccedil", 0xE7}, {"ntilde", 0xF1}, {"ndash", 0x2013},
      {"mdash", 0x2014}, {"hellip", 0x2026}, {"rsquo", 0x2019}, {"lsquo", 0x2018}, {"raquo", 0xBB}, {"laquo", 0xAB}, {"middot", 0xB7}};
  if (s.find('&') == std::string::npos) return s;
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '&') {
      out += s[i];
      continue;
    }
    const size_t e = s.find(';', i);
    if (e == std::string::npos || e - i > 10) {
      out += '&';
      continue;
    }
    const std::string n = s.substr(i + 1, e - i - 1);
    if (n.size() > 1 && n[0] == '#') {
      const bool hex = n[1] == 'x' || n[1] == 'X';
      put_utf8(out, std::strtoul(n.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10));
      i = e;
    } else if (auto it = kNames.find(n); it != kNames.end()) {
      put_utf8(out, it->second);
      i = e;
    } else {
      out += '&';
    }
  }
  return out;
}

bool Form::has_password() const {
  return std::any_of(inputs.begin(), inputs.end(), [](const Input& i) { return i.type == "password" && i.visible(); });
}
bool Form::is_login() const {
  return has_password() || std::any_of(inputs.begin(), inputs.end(), [](const Input& i) { return !i.copy_of.empty(); });
}
std::string Form::key(size_t i) const { return inputs[i].name.empty() ? "#" + std::to_string(i) : inputs[i].name; }
bool Form::has_entries() const {
  return std::any_of(inputs.begin(), inputs.end(), [](const Input& i) { return i.is_entry(); });
}
Input* Form::find(const std::string& n) {
  for (auto& i : inputs) if (i.name == n) return &i;
  return nullptr;
}
const Input* Form::find(const std::string& n) const {
  for (const auto& i : inputs) if (i.name == n) return &i;
  return nullptr;
}

int Page::main_form() const {
  int best = -1, best_score = 0;
  for (size_t i = 0; i < forms.size(); ++i) {
    const Form& f = forms[i];
    int score = 0;
    if (f.has_password()) score = 4;
    else if (std::any_of(f.inputs.begin(), f.inputs.end(), [](const Input& in) { return in.is_entry() && in.type != "select"; })) score = 3;
    else if (std::any_of(f.inputs.begin(), f.inputs.end(), [](const Input& in) { return in.is_button(); })) score = 2;
    if (score > best_score) best = static_cast<int>(i), best_score = score;
  }
  return best;
}

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

size_t find_word(const std::string& s, const std::string& w, size_t from = 0) {
  for (size_t p = from; !w.empty() && (p = s.find(w, p)) != std::string::npos; ++p) {
    if ((p == 0 || !word_char(s[p - 1])) && (p + w.size() >= s.size() || !word_char(s[p + w.size()]))) return p;
  }
  return std::string::npos;
}

// The right-hand sides of "<what> = ...;" in a script, for example of "action" or "username.value".
std::vector<std::string> assigned(const std::string& js, const std::string& name, const std::string& property) {
  std::vector<std::string> out;
  for (size_t p = 0; (p = find_word(js, name, p)) != std::string::npos; ++p) {
    size_t q = p + name.size();
    if (!property.empty()) {
      // username.value, ['username'].value, getElementById("username").value
      while (q < js.size() && (js[q] == '"' || js[q] == '\'' || js[q] == ')' || js[q] == ']' || space(js[q]))) ++q;
      if (js.compare(q, property.size() + 1, "." + property) != 0) continue;
      q += property.size() + 1;
    }
    while (q < js.size() && space(js[q])) ++q;
    if (q + 1 >= js.size() || js[q] != '=' || js[q + 1] == '=') continue;
    const size_t e = js.find_first_of(";\n}", q);
    out.push_back(js.substr(q + 1, e == std::string::npos ? std::string::npos : e - q - 1));
  }
  return out;
}

std::string query_value(const std::string& url, const std::string& key) {
  const size_t q = url.find('?');
  if (q == std::string::npos) return "";
  for (const auto& [k, v] : net::parse_query(url.substr(q + 1))) if (k == key) return v;
  return "";
}

}  // namespace

bool prepare_cisco_form(const Page& page, Form& form) {
  const Input* clicked = form.find("buttonClicked");
  Input* back = form.find("redirect_url");
  if (!clicked || !back || form.method != "POST") return false;

  const bool no_address = form.action.empty();
  if (no_address || form.raw_action.empty()) {
    std::string to = net::resolve(page.url, query_value(page.url, "switch_url"));
    if (query_value(page.url, "switch_url").empty()) to.clear();
    for (const auto& v : assigned(page.scripts, "action", "")) {
      if (!to.empty()) break;
      const std::string t = squash(v);
      if (t.size() > 2 && (t[0] == '"' || t[0] == '\'') && t.find(t[0], 1) == t.size() - 1) to = net::resolve(page.url, t.substr(1, t.size() - 2));
    }
    form.action = to.empty() ? page.url : to;  // a form without an address goes back to its own page
  }
  form.scripted = no_address || page.scripts.find(".submit(") != std::string::npos;

  if (back->type == "hidden" && back->value.empty()) {
    // As the script does it: everything after "redirect=", not decoded.
    if (const size_t p = page.url.find("redirect="); p != std::string::npos) back->value = page.url.substr(p + 9, 255);
  }

  std::vector<size_t> boxes;
  for (size_t i = 0; i < form.inputs.size(); ++i) {
    const Input& in = form.inputs[i];
    if (in.is_entry() && !in.name.empty() && in.type != "checkbox" && in.type != "radio" && in.type != "select") boxes.push_back(i);
  }
  size_t nth = 0;
  for (const char* name : {"username", "password"}) {
    Input* in = form.find(name);
    const size_t order = nth++;
    if (!in || in->type != "hidden" || !in->value.empty()) continue;
    for (const auto& v : assigned(page.scripts, name, "value")) {
      for (size_t b : boxes) {
        const Input& box = form.inputs[b];
        if (find_word(v, box.name) != std::string::npos || find_word(v, box.id) != std::string::npos) in->copy_of = box.name;
      }
    }
    if (in->copy_of.empty() && boxes.size() == 2) in->copy_of = form.inputs[boxes[order]].name;
  }
  return true;
}

std::string Page::script_redirect() const {
  static const std::regex re(R"(location(?:\s*\.\s*href)?\s*=\s*(["'])([^"'\n]{1,2000})\1|location\s*\.\s*(?:replace|assign)\s*\(\s*(["'])([^"'\n]{1,2000})\3\s*\))");
  // libstdc++'s regex recurses per character: long minified scripts are searched in pieces around "location".
  for (size_t p = 0; (p = scripts.find("location", p)) != std::string::npos; p += 8) {
    std::smatch m;
    const std::string part = scripts.substr(p, 2100);
    if (!std::regex_search(part, m, re, std::regex_constants::match_continuous)) continue;
    std::string link = m[2].matched ? m[2].str() : m[4].str();
    for (size_t b; (b = link.find("\\/")) != std::string::npos;) link.erase(b, 1);
    // "'http://x/?u=' + location.host" needs the script to run.
    const size_t end = p + static_cast<size_t>(m.length());
    const size_t next = scripts.find_first_not_of(" \t", end);
    if (next != std::string::npos && scripts[next] == '+') continue;
    const std::string abs = net::resolve(url, link);
    if (!abs.empty() && link[0] != '#') return abs;
  }
  return "";
}

int Page::auto_form() const {
  if (scripts.find(".submit(") == std::string::npos) return -1;
  int found = -1;
  for (size_t i = 0; i < forms.size(); ++i) {
    if (forms[i].has_entries()) return -1;  // something to fill in: the script belongs to its button
    if (!forms[i].action.empty() && !forms[i].inputs.empty()) found = static_cast<int>(i);
  }
  return found;
}

Page parse_page(const std::string& html, const std::string& url) {
  Page page;
  page.url = url;
  page.source = html.substr(0, 40000);
  std::string base = url;
  Form* form = nullptr;
  std::string line, pending_label, label_for, label_text;
  bool in_label = false, in_title = false;
  std::map<std::string, std::string> labels;  // id -> text
  Input* select = nullptr;
  Input* button = nullptr;
  std::string button_text, option_text;
  bool in_option = false;
  std::vector<std::pair<size_t, size_t>> in_labels;  // inputs met inside the current <label>
  size_t hidden_until = 0;  // depth counting for display:none blocks
  std::string hidden_tag;

  Input* box = nullptr;  // a checkbox without a label: the text after it says what it is

  auto flush = [&] {
    const std::string t = squash(line);
    line.clear();
    if (!t.empty()) {
      if (box && box->label.empty()) box->label = t;
      box = nullptr;
      if (page.text.size() < 8000) page.text += t + "\n";
      pending_label = t;
    }
  };
  auto finish_option = [&] {
    if (in_option && select && !select->options.empty()) {
      select->options.back().second = squash(option_text);
      if (select->options.back().first == "\x01") select->options.back().first = select->options.back().second;
    }
    in_option = false;
    option_text.clear();
  };

  size_t i = 0;
  while (i < html.size()) {
    if (html[i] != '<') {
      size_t e = html.find('<', i);
      if (e == std::string::npos) e = html.size();
      const std::string t = decode_entities(html.substr(i, e - i));
      if (in_title) page.title += t;
      else if (in_option) option_text += t;
      else if (button) button_text += t;
      else if (hidden_until == 0) {
        line += t;
        if (in_label) label_text += t;
      }
      i = e;
      continue;
    }
    if (html.compare(i, 4, "<!--") == 0) {
      const size_t e = html.find("-->", i + 4);
      // A WISPr answer hides its XML in a comment.
      const std::string c = html.substr(i, e == std::string::npos ? std::string::npos : e - i);
      if (c.find("<LoginURL>") != std::string::npos) page.wispr_login = net::resolve(url, wispr_value(c, "LoginURL"));
      i = e == std::string::npos ? html.size() : e + 3;
      continue;
    }
    if (i + 1 < html.size() && !std::isalpha(static_cast<unsigned char>(html[i + 1])) && html[i + 1] != '/') {
      if (html[i + 1] == '!' || html[i + 1] == '?') {
        const size_t e = html.find('>', i);
        i = e == std::string::npos ? html.size() : e + 1;
      } else {
        line += html[i++];
      }
      continue;
    }
    Tag t;
    i = read_tag(html, i, t);
    if (!t.closing && (t.name == "script" || t.name == "style")) {
      const std::string end = "</" + t.name;
      size_t e = i;
      while (e < html.size() && lower(html.substr(e, end.size())) != end) {
        e = html.find("</", e + 1);
        if (e == std::string::npos) e = html.size();
      }
      if (t.name == "script") {
        if (t.has("src")) page.script_files.push_back(net::resolve(base, t.attr("src")));
        else if (page.scripts.size() < 400000) page.scripts += html.substr(i, e - i) + "\n";
      }
      i = e;
      continue;
    }
    // Text inside a hidden block is not on the page, but its form fields still count.
    if (hidden_until > 0 && t.name == hidden_tag) hidden_until += t.closing ? static_cast<size_t>(-1) : 1;
    else if (hidden_until == 0 && !t.closing && hidden_style(t) && t.name != "input" && t.name != "form" && t.name != "body" && t.name != "br" && t.name != "img") {
      hidden_until = 1;
      hidden_tag = t.name;
    }
    if (is_block(t.name) && !in_label) flush();

    if (t.name == "title") {
      in_title = !t.closing && page.title.empty();
    } else if (t.name == "base" && !t.closing && t.has("href")) {
      const std::string b = net::resolve(url, t.attr("href"));
      if (!b.empty()) base = b;
    } else if (t.name == "meta" && lower(t.attr("http-equiv")) == "refresh") {
      const std::string c = t.attr("content");
      page.refresh_s = std::atoi(c.c_str());
      const size_t p = lower(c).find("url=");
      if (p != std::string::npos) {
        std::string l = c.substr(p + 4);
        l.erase(std::remove_if(l.begin(), l.end(), [](char ch) { return ch == '\'' || ch == '"'; }), l.end());
        page.refresh = net::resolve(base, l);
      }
    } else if ((t.name == "frame" || t.name == "iframe") && !t.closing) {
      const std::string f = net::resolve(base, t.attr("src"));
      if (!t.attr("src").empty() && !f.empty() && !hidden_style(t)) page.frames.push_back(f);
    } else if (t.name == "body" && t.has("onload")) {
      page.scripts += t.attr("onload") + "\n";
    } else if (t.name == "form") {
      if (t.closing) {
        form = nullptr;
      } else {
        Form f;
        f.action = t.attr("action").empty() ? url : net::resolve(base, t.attr("action"));
        f.raw_action = t.attr("action");
        f.method = lower(t.attr("method")) == "post" ? "POST" : "GET";
        f.name = t.has("name") ? t.attr("name") : t.attr("id");
        f.onsubmit = t.attr("onsubmit");
        box = nullptr;
        page.forms.push_back(f);
        form = &page.forms.back();
      }
    } else if (t.name == "label") {
      if (!t.closing) {
        flush();
        in_label = true;
        label_for = t.attr("for");
        label_text.clear();
        in_labels.clear();
      } else if (in_label) {
        in_label = false;
        const std::string text = squash(label_text);
        if (!label_for.empty()) labels[label_for] = text;
        for (const auto& [fi, ii] : in_labels) if (!text.empty()) page.forms[fi].inputs[ii].label = text;
        flush();
      }
    } else if (t.name == "input" && !t.closing) {
      Input in;
      in.name = t.attr("name");
      in.type = lower(t.attr("type"));
      if (in.type.empty()) in.type = "text";
      if (in.type == "image") in.type = "submit";
      if (in.type == "reset" || in.type == "file") continue;
      static const char* kKnown[] = {"text", "password", "email", "tel", "number", "hidden", "checkbox", "radio", "submit", "button"};
      if (std::none_of(std::begin(kKnown), std::end(kKnown), [&](const char* k) { return in.type == k; })) in.type = "text";
      in.value = t.attr("value");
      in.id = t.attr("id");
      in.onclick = t.attr("onclick");
      in.checked = t.has("checked");
      in.disabled = t.has("disabled");
      if (in.type == "checkbox" && in.value.empty()) in.value = "on";
      if (in.is_button()) in.label = in.value.empty() ? squash(t.attr("alt")) : in.value;
      else if (t.has("placeholder")) in.label = t.attr("placeholder");
      else if (t.has("aria-label")) in.label = t.attr("aria-label");
      else if (!in_label && in.is_entry() && in.type != "checkbox" && in.type != "radio") {
        flush();
        in.label = pending_label;
      }
      if (in.is_entry()) pending_label.clear();
      if (!form) {
        if (in.type == "password" || (in.type == "text" && in.visible())) page.loose_password = page.loose_password || in.type == "password";
        continue;
      }
      if (in.type == "checkbox") flush();
      box = nullptr;
      if (in.type == "radio") {
        Input* group = nullptr;
        for (auto& o : form->inputs) if (o.type == "radio" && o.name == in.name) group = &o;
        if (!group) {
          form->inputs.push_back(in);
          group = &form->inputs.back();
          group->label = in.name;
          if (!in.checked) group->value.clear();
        }
        group->options.emplace_back(in.value, in.value);
        if (in.checked) group->value = in.value;
        continue;
      }
      form->inputs.push_back(in);
      if (in.type == "checkbox" && !in_label) box = &form->inputs.back();
      if (in_label && in.is_entry()) in_labels.emplace_back(page.forms.size() - 1, form->inputs.size() - 1);
    } else if (t.name == "select" || t.name == "textarea") {
      if (t.closing) {
        finish_option();
        select = nullptr;
      } else if (form) {
        Input in;
        in.name = t.attr("name");
        in.id = t.attr("id");
        in.type = t.name;
        in.label = pending_label;
        in.disabled = t.has("disabled");
        box = nullptr;
        form->inputs.push_back(in);
        if (t.name == "select") select = &form->inputs.back();
      }
    } else if (t.name == "option") {
      finish_option();
      if (!t.closing && select) {
        select->options.emplace_back(t.has("value") ? t.attr("value") : "\x01", "");
        if (t.has("selected") || select->options.size() == 1) select->value = select->options.back().first;
        in_option = true;
      }
    } else if (t.name == "button") {
      if (!t.closing && form) {
        Input in;
        in.name = t.attr("name");
        in.value = t.attr("value");
        in.type = lower(t.attr("type")) == "button" ? "button" : "submit";
        in.onclick = t.attr("onclick");
        in.disabled = false;  // often enabled by a script after "I agree"
        if (lower(t.attr("type")) == "reset") continue;
        box = nullptr;
        form->inputs.push_back(in);
        button = &form->inputs.back();
        button_text.clear();
      } else if (t.closing && button) {
        button->label = squash(button_text);
        button = nullptr;
      }
    } else if (t.name == "a" && !t.closing && t.has("onclick")) {
      page.scripts += t.attr("onclick") + "\n";
    }
  }
  flush();
  page.title = squash(page.title);
  for (auto& f : page.forms) {
    for (auto& in : f.inputs) {
      if (auto it = labels.find(in.id); !in.id.empty() && it != labels.end() && !it->second.empty() && !in.is_button()) in.label = it->second;
      if (in.label.size() > 60) in.label = in.label.substr(0, in.label.find_last_of(' ', 60));
      while (!in.label.empty() && (in.label.back() == ':' || in.label.back() == '*' || in.label.back() == ' ')) in.label.pop_back();
      if (in.label.empty() && in.is_entry()) in.label = in.name;
      if (in.label.empty() && in.is_button()) in.label = "Continue";
    }
  }
  if (page.wispr_login.empty() && html.find("<LoginURL>") != std::string::npos) page.wispr_login = net::resolve(url, wispr_value(html, "LoginURL"));
  return page;
}

std::string error_text(const Page& page) {
  static const char* kWords[] = {"invalid", "incorrect", "wrong", "fail", "error", "denied", "expired", "not allowed", "not permitted",
                                 "unknown user", "locked", "try again", "limit", "too many", "rejected", "already logged", "not valid",
                                 "ung\xC3\xBCltig", "falsch", "fehler", "fehlgeschlagen", "abgelaufen", "gesperrt", "verweigert", "nicht korrekt"};
  std::string found;
  size_t pos = 0;
  while (pos < page.text.size()) {
    size_t e = page.text.find('\n', pos);
    if (e == std::string::npos) e = page.text.size();
    const std::string l = page.text.substr(pos, e - pos), low = lower(l);
    pos = e + 1;
    if (l.size() > 300) continue;
    if (std::any_of(std::begin(kWords), std::end(kWords), [&](const char* w) { return low.find(w) != std::string::npos; })) {
      if (!found.empty()) found += " ";
      found += l;
      if (found.size() > 160) break;
    }
  }
  return found;
}

}  // namespace portalpass::portal
