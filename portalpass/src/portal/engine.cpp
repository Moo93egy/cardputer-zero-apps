#include "portal/engine.h"

#include <openssl/evp.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <regex>
#include <set>

namespace portalpass::portal {
namespace {

using Kind = State::Kind;
using Problem = net::Response::Problem;

constexpr const char* kProbe204 = "http://connectivitycheck.gstatic.com/generate_204";
constexpr const char* kProbeText = "http://detectportal.firefox.com/success.txt";
constexpr int kMaxHops = 25;

std::string md5_hex(const std::string& s) {
  unsigned char md[EVP_MAX_MD_SIZE];
  unsigned int n = 0;
  EVP_Digest(s.data(), s.size(), md, &n, EVP_md5(), nullptr);
  std::string out;
  char b[3];
  for (unsigned int i = 0; i < n; ++i) {
    std::snprintf(b, sizeof(b), "%02x", md[i]);
    out += b;
  }
  return out;
}

// '\123\010a' as a script would read it.
std::string unescape_js(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '\\' || i + 1 >= s.size()) {
      out += s[i];
      continue;
    }
    ++i;
    if (s[i] >= '0' && s[i] <= '7') {
      int v = 0, n = 0;
      while (n < 3 && i < s.size() && s[i] >= '0' && s[i] <= '7' && v * 8 + (s[i] - '0') < 256) v = v * 8 + (s[i++] - '0'), ++n;
      --i;
      out += static_cast<char>(v);
    } else if (s[i] == 'x' && i + 2 < s.size()) {
      out += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
      i += 2;
    } else {
      out += s[i];
    }
  }
  return out;
}

// MikroTik hotspots send md5(id + password + challenge) through a second, hidden form.
struct Mikrotik {
  std::string id, challenge;
  bool found = false;
};
Mikrotik mikrotik_chap(const Page& p) {
  Mikrotik m;
  const size_t at = p.scripts.find("hexMD5(");
  if (at == std::string::npos) return m;
  static const std::regex re(R"(hexMD5\(\s*(['"])((?:\\.|[^'"\\])*)\1\s*\+[^+]*password[^+]*\+\s*(['"])((?:\\.|[^'"\\])*)\3)");
  std::smatch s;
  const std::string part = p.scripts.substr(at, 1500);
  if (std::regex_search(part, s, re)) {
    m.id = unescape_js(s[2].str());
    m.challenge = unescape_js(s[4].str());
    m.found = true;
  }
  return m;
}

// A sign-in button whose work is done by a script we cannot run.
bool script_only(const Page& p, const Form& f) {
  if (f.action.empty()) return true;
  const bool has_submit = std::any_of(f.inputs.begin(), f.inputs.end(), [](const Input& i) { return i.type == "submit"; });
  if (has_submit && f.method == "POST") return false;
  const bool sends_itself = p.scripts.find(".submit(") != std::string::npos ||
                            std::any_of(f.inputs.begin(), f.inputs.end(), [](const Input& i) { return i.onclick.find("submit") != std::string::npos; });
  // A password form sent by GET, or without any real button, is filled by a script in practice.
  return f.has_password() && !(sends_itself && f.method == "POST");
}

std::string when(long long t) {
  const std::time_t tt = static_cast<std::time_t>(t);
  std::tm tm{};
  localtime_r(&tt, &tm);
  char b[40];
  std::strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S", &tm);
  return b;
}

std::string join(const std::vector<std::string>& v) {
  std::string out;
  for (const auto& s : v) out += (out.empty() ? "" : ", ") + s;
  return out.empty() ? "none" : out;
}

// What fields hold in a page's source can be a session id, or what the person typed.
std::string mask_input_values(const std::string& html) {
  std::string out, low = html;
  for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  size_t i = 0;
  while (true) {
    const size_t a = low.find("<input", i), e = a == std::string::npos ? a : low.find('>', a);
    if (e == std::string::npos) return out + html.substr(i);
    const std::string tag = low.substr(a, e - a);
    const size_t v = tag.find("value=");
    size_t from = v == std::string::npos ? v : a + v + 6, to = from;
    if (from != std::string::npos && tag.find("submit") == std::string::npos && tag.find("button\"") == std::string::npos) {
      const char q = from < e ? html[from] : ' ';
      if (q == '"' || q == '\'') to = html.find(q, ++from);
      else to = html.find_first_of(" \t\r\n>", from);
      if (to != std::string::npos && to > from + 3) {
        out += html.substr(i, from - i) + "<" + std::to_string(to - from) + ">";
        i = to;
        continue;
      }
    }
    out += html.substr(i, e + 1 - i);
    i = e + 1;
  }
}

const char* kind_name(Kind k) {
  switch (k) {
    case Kind::NoNetwork: return "not connected to a network";
    case Kind::Online: return "online";
    case Kind::SignIn: return "sign-in page open";
    case Kind::NeedsBrowser: return "the page needs the full browser";
    case Kind::Untrusted: return "certificate not trusted";
    case Kind::Stuck: return "a step of the portal cannot be reached";
    case Kind::Blocked: return "no internet and no sign-in page";
  }
  return "";
}

}  // namespace

void Engine::add_step(Step s) {
  if (quiet_) return;
  if (steps_.size() >= 200) steps_.erase(steps_.begin(), steps_.begin() + 50);
  steps_.push_back(std::move(s));
}

net::Response Engine::request(const net::Request& q) {
  net::Request r = q;
  r.user_agent = user_agent_;
  const net::Url u = net::parse_url(r.url);
  if (auto it = pins_.find(u.host_port()); it != pins_.end() && u.tls()) r.pin = it->second;
  if (u.ok && std::find(hosts_.begin(), hosts_.end(), u.host) == hosts_.end()) hosts_.push_back(u.host);
  const net::Response a = env_.fetcher->fetch(r);

  Step s;
  s.ms = a.ms;
  s.what = r.method + " " + redactor_.url(r.url);
  if (!r.body.empty()) {
    s.what += "  fields:";
    for (const auto& [k, v] : net::parse_query(r.body)) s.what += " " + redactor_.text(k) + "<" + std::to_string(v.size()) + ">";
  }
  if (a.status == 0) {
    s.result = "FAILED: " + a.error;
  } else {
    s.result = std::to_string(a.status);
    if (!a.location.empty()) s.result += ", to " + redactor_.url(a.location);
    if (!a.body.empty()) s.result += ", " + std::to_string(a.body.size()) + " bytes " + a.type.substr(0, a.type.find(';'));
    if (!a.cookie_names.empty()) s.result += ", cookies: " + redactor_.text(join(a.cookie_names));
    if (!a.server.empty()) s.result += ", server " + a.server;
  }
  if (!a.ip.empty() && a.ip != u.host) s.result += " [" + a.ip + "]";
  if (a.old_tls) s.result += " (old encryption)";
  add_step(s);
  if (a.date > 0) clock_error_ = static_cast<long long>(std::time(nullptr)) - a.date;
  if (a.old_tls) {
    met_.push_back({"old-tls", Finding::Level::Warning, "The portal uses outdated encryption",
                    u.host + " only works with old encryption. Many browsers refuse that. PortalPass allows it for the portal only."});
  }
  return a;
}

bool Engine::probe(State& s, net::Response& portal, std::string& portal_url) {
  // Two addresses: some portals let one through to look like the internet.
  for (const char* url : {kProbe204, kProbeText}) {
    net::Request r;
    r.url = url;
    r.cookies = false;
    r.timeout_ms = 6000;
    net::Response a = request(r);
    const bool good = url == kProbe204 ? a.status == 204 : a.status == 200 && a.body.rfind("success", 0) == 0;
    if (good) continue;
    if (a.status == 0) {
      s.message = a.error;
      if (portal_url.empty()) portal_url = "-";
      continue;
    }
    portal = std::move(a);
    portal_url = url;
    return false;
  }
  return portal_url.empty();
}

bool Engine::online(bool quiet) {
  State s;
  net::Response r;
  std::string url;
  quiet_ = quiet;
  const bool ok = probe(s, r, url);
  quiet_ = false;
  return ok;
}

State Engine::check() {
  State s;
  hosts_.clear();
  met_.clear();
  plain_http_form_ = false;
  s.net = env_.netinfo();
  if (env_.use_network) env_.use_network(s.net);
  add_step({"-- check " + when(std::time(nullptr)), s.net.connected ? "on " + s.net.interface : "no connection", 0});
  if (!s.net.connected) {
    s.kind = Kind::NoNetwork;
    s.message = s.net.failed;
    diagnose(s);
    return s;
  }
  net::Response portal;
  std::string url;
  if (probe(s, portal, url)) {
    s.kind = Kind::Online;
    s.message.clear();
    diagnose(s);
    return s;
  }
  if (portal.status != 0) return arrived(std::move(portal), url, std::move(s));
  // Nothing answers. The network may name its page itself (RFC 8910).
  if (!s.net.portal_api.empty()) {
    net::Request r;
    r.url = s.net.portal_api;
    const net::Response a = request(r);
    static const std::regex re(R"re("user-portal-url"\s*:\s*"((?:\\.|[^"\\])*)")re");
    std::smatch m;
    if (a.status == 200 && std::regex_search(a.body, m, re)) {
      std::string u = m[1].str();
      for (size_t b; (b = u.find("\\/")) != std::string::npos;) u.erase(b, 1);
      net::Request open;
      open.url = u;
      return follow(open, std::move(s));
    }
    if (a.status != 0) return arrived(a, r.url, std::move(s));
  }
  s.kind = Kind::Blocked;
  diagnose(s);
  return s;
}

State Engine::open(const std::string& typed) {
  State s;
  met_.clear();
  s.net = env_.netinfo();
  if (env_.use_network) env_.use_network(s.net);
  net::Request r;
  r.url = typed.find("://") == std::string::npos ? "http://" + typed : typed;
  return follow(r, std::move(s));
}

State Engine::follow(net::Request q, State s) {
  const net::Response a = request(q);
  last_url_ = q.url;
  if (a.status == 0) {
    const net::Url u = net::parse_url(q.url);
    s.host = u.host;
    s.message = a.error;
    if (a.problem == Problem::Certificate) {
      s.kind = Kind::Untrusted;
      s.host = u.host_port();
      s.cert = net::describe_certificate(a.certificate_pem);
      s.page.url = q.url;
      // Only addresses without a form body can simply be opened again.
      if (q.method == "POST") s.message += ". Send the form again after you trust it";
    } else {
      s.kind = Kind::Stuck;
    }
    diagnose(s);
    return s;
  }
  return arrived(a, q.url, std::move(s));
}

State Engine::arrived(net::Response a, const std::string& start, State s) {
  std::string url = start;
  std::set<std::string> seen;
  for (int hop = 0; hop < kMaxHops; ++hop) {
    net::Request next;
    next.referer = url;
    if (a.status >= 300 && a.status < 400 && !a.location.empty()) {
      next.url = a.location;
    } else {
      Page page = parse_page(a.body, url);
      const int auto_form = page.auto_form();
      const int main = page.main_form();
      std::string target;
      if (auto_form < 0 && main < 0) {
        if (!page.refresh.empty() && page.refresh_s <= 10) target = page.refresh;
        if (target.empty()) target = page.script_redirect();
        if (target.empty() && !page.loose_password && page.frames.size() == 1) target = page.frames[0];
      }
      if (auto_form >= 0) {
        const Form& f = page.forms[static_cast<size_t>(auto_form)];
        const net::Params p = build_params(page, f, {}, -1);
        next.method = f.method;
        next.url = f.action;
        if (f.method == "POST") next.body = net::form_encode(p);
        else next.url += (next.url.find('?') == std::string::npos ? "?" : "&") + net::form_encode(p);
        add_step({"   the page hands over with a form", redactor_.url(f.action), 0});
      } else if (!target.empty() && target != url && seen.insert(target).second) {
        next.url = target;
        add_step({"   the page forwards", redactor_.url(target), 0});
      } else {
        // Here is the page a person would see.
        s.page = std::move(page);
        s.host = net::parse_url(url).host;
        const bool cisco = main >= 0 && prepare_cisco_form(s.page, s.page.forms[static_cast<size_t>(main)]);
        if (sources_.empty() || sources_.back().second != s.page.source) sources_.emplace_back(url, s.page.source);
        if (sources_.size() > 3) sources_.erase(sources_.begin() + 1);  // the first and the latest tell the most
        if (main >= 0 && !script_only(s.page, s.page.forms[static_cast<size_t>(main)])) {
          s.kind = Kind::SignIn;
          s.form = main;
          const net::Url to = net::parse_url(s.page.forms[static_cast<size_t>(main)].action);
          if (to.ok && std::find(hosts_.begin(), hosts_.end(), to.host) == hosts_.end()) hosts_.push_back(to.host);
          plain_http_form_ = s.page.forms[static_cast<size_t>(main)].is_login() && !to.tls();
        } else if (!s.page.wispr_login.empty() && s.page.forms.empty()) {
          Form f;  // the machine-readable sign-in many hotspots offer
          f.action = s.page.wispr_login;
          f.method = "POST";
          f.inputs = {{"UserName", "text", "", "User name", "", "", false, false, {}, {}},
                      {"Password", "password", "", "Password", "", "", false, false, {}, {}},
                      {"button", "hidden", "Login", "", "", "", false, false, {}, {}},
                      {"OriginatingServer", "hidden", kProbe204, "", "", "", false, false, {}, {}}};
          s.page.forms.push_back(f);
          s.kind = Kind::SignIn;
          s.form = 0;
        } else if (main >= 0 || s.page.loose_password || !s.page.scripts.empty() || !s.page.script_files.empty()) {
          s.kind = Kind::NeedsBrowser;
        } else {
          s.kind = Kind::Blocked;
          s.message = a.status >= 400 ? "The portal answers with error " + std::to_string(a.status) : s.page.text.substr(0, 160);
        }
        std::string fields;
        for (const auto& f : s.page.forms) {
          fields += " [" + f.method + " " + redactor_.url(f.action) + ":";
          for (const auto& in : f.inputs) fields += " " + redactor_.text(in.name.empty() ? "(no name)" : in.name) + "/" + in.type;
          for (const auto& in : f.inputs) if (!in.recipe.empty()) fields += " " + in.name + "=" + redactor_.text(describe(in.recipe)) + (f.guessed ? ", a guess" : "");
          if (net::resolve(url, f.raw_action).empty()) fields += " action=" + redactor_.text(f.raw_action.substr(0, 80));
          if (!f.onsubmit.empty()) fields += " onsubmit=" + redactor_.text(f.onsubmit.substr(0, 80));
          fields += "]";
        }
        add_step({"   page \"" + redactor_.text(s.page.title) + "\"",
                  std::to_string(s.page.forms.size()) + " forms" + fields + ", " + std::to_string(s.page.script_files.size()) + " script files" + (cisco ? ", Cisco controller form" : ""), 0});
        diagnose(s);
        return s;
      }
    }
    if (hop + 1 == kMaxHops) break;
    a = request(next);
    url = next.url;
    if (a.status == 0) {
      const net::Url u = net::parse_url(url);
      s.host = u.host;
      s.message = a.error;
      s.page.url = url;
      s.kind = Kind::Stuck;
      if (a.problem == Problem::Certificate) {
        s.kind = Kind::Untrusted;
        s.host = u.host_port();
        s.cert = net::describe_certificate(a.certificate_pem);
      }
      diagnose(s);
      return s;
    }
  }
  s.kind = Kind::Stuck;
  s.message = "The portal sends us round in circles";
  diagnose(s);
  return s;
}

net::Params Engine::build_params(const Page& page, const Form& form, const Values& values, int button) {
  net::Params out;
  auto typed = [&](const Input& in) {
    auto it = values.find(in.name);
    return it == values.end() ? in.value : it->second;
  };
  // MikroTik: the visible form is never sent; a hidden twin carries the hash.
  const Mikrotik chap = mikrotik_chap(page);
  for (size_t i = 0; i < form.inputs.size(); ++i) {
    const Input& in = form.inputs[i];
    if (in.name.empty() || in.disabled) continue;
    if (in.is_button()) {
      // A script's form.submit() leaves the button out.
      if (!form.scripted && static_cast<int>(i) == button && in.type == "submit") out.emplace_back(in.name, in.value);
      continue;
    }
    if (in.type == "checkbox") {
      auto it = values.find(in.name);
      if (it == values.end() ? in.checked : !it->second.empty()) out.emplace_back(in.name, in.value);
      continue;
    }
    if (in.type == "radio" && typed(in).empty()) continue;
    std::string v = typed(in);
    if (!in.recipe.empty()) v = cook(in.recipe, values);
    if (chap.found && in.type == "password") v = md5_hex(chap.id + v + chap.challenge);
    // Cisco wireless controllers: the page's script writes 4 here when "Submit" is pressed.
    if (in.name == "buttonClicked" && in.type == "hidden" && (v.empty() || v == "0")) v = "4";
    out.emplace_back(in.name, v);
  }
  return out;
}

State Engine::submit(const State& at, const Values& values, int button) {
  const Form* f = at.sign_in_form();
  if (!f) return at;
  for (const auto& in : f->inputs) {
    auto it = values.find(in.name);
    if (it != values.end() && in.is_entry() && in.type != "checkbox" && in.type != "select" && in.type != "radio") redactor_.add_secret(it->second);
  }
  met_.clear();
  State s;
  s.net = at.net;
  s.after_submit = true;
  net::Request r;
  r.method = f->method;
  r.url = f->action;
  r.referer = at.page.url;
  r.timeout_ms = 25000;  // the controller asks a directory server first
  const std::string data = net::form_encode(build_params(at.page, *f, values, button));
  if (f->method == "POST") r.body = data;
  else r.url = r.url.substr(0, r.url.find('?')) + "?" + data;
  add_step({"-- sign in " + when(std::time(nullptr)), "", 0});
  s = follow(r, std::move(s));
  if (s.kind == Kind::Untrusted) return s;

  // The portal opens the door a moment after its answer.
  for (int i = 0; i < 3; ++i) {
    if (i > 0 && env_.sleep_ms) env_.sleep_ms(1500);
    if (online()) {
      s.kind = Kind::Online;
      s.message.clear();
      diagnose(s);
      return s;
    }
    if (s.kind == Kind::SignIn && s.page.forms[static_cast<size_t>(s.form)].is_login()) break;  // asked again: refused
  }
  std::string said = error_text(s.page);
  // Cisco controllers put a number in the address and leave the words to the page's script.
  const size_t code = s.page.url.find("statusCode=");
  if (said.empty() && code != std::string::npos) {
    switch (s.page.url[code + 11]) {
      case '1': said = "The portal says: already signed in"; break;
      case '2': said = "The portal says: this device can't sign in on a web page"; break;
      case '3': said = "The portal says: this name can't be used now, maybe it is signed in already"; break;
      case '4': case '5': said = "The portal says: wrong name or ID"; break;
      default: break;
    }
  }
  if (!said.empty()) s.message = said;
  else if (s.kind == Kind::SignIn && s.page.forms[static_cast<size_t>(s.form)].is_login()) s.message = "The portal asks for the sign-in again";
  if (s.kind == Kind::Blocked && s.message.empty()) s.message = "The portal took the sign-in, but there is no internet yet";
  diagnose(s);
  return s;
}

void Engine::diagnose(State& s) {
  using L = Finding::Level;
  s.findings.clear();
  auto add = [&s](const char* id, L level, const std::string& title, const std::string& detail) {
    for (const auto& f : s.findings) if (f.id == id) return;
    s.findings.push_back({id, level, title, detail});
  };
  const net::NetInfo& n = s.net;
  if (!n.connected) {
    add("no-network", L::Problem, "Not connected to a Wi-Fi network",
        "Join the Wi-Fi in the Zero's settings first. If it asks for a user name there, the sign-in belongs to the Wi-Fi itself and there is no web page.");
    return;
  }
  // The check that matters most: can other programs find the portal's hosts at all?
  if (env_.system_lookup && env_.network_lookup && n.system_dns != n.dns) {
    int asked = 0;
    for (const auto& h : hosts_) {
      if (net::is_ipv4(h) || h == "connectivitycheck.gstatic.com" || h == "detectportal.firefox.com" || ++asked > 4) continue;
      const auto net_says = env_.network_lookup(h);
      if (net_says.ip.empty()) continue;
      const auto sys_says = env_.system_lookup(h);
      if (!sys_says.ip.empty()) continue;
      const std::string who = n.tailscale_dns ? "Tailscale" : "The system's name server";
      add("system-dns", s.kind == Kind::Online ? L::Info : L::Problem, who + " cannot find " + h,
          who + " answers all name lookups on this device, and it does not know " + h + " (" + sys_says.error + "). The Wi-Fi's own name server says " + net_says.ip +
              ". Ordinary browsers stand still here. PortalPass asks the Wi-Fi instead, so sign in from here." +
              (n.tailscale_dns ? " To let other browsers in too, run sudo tailscale set --accept-dns=false, and the same with =true afterwards." : ""));
      break;
    }
  }
  if (n.tailscale) {
    for (const auto& h : hosts_) {
      const auto a = net::is_ipv4(h) ? net::Dns::Answer{h, "", ""} : (env_.network_lookup ? env_.network_lookup(h) : net::Dns::Answer{});
      if (!net::in_cgnat(a.ip)) continue;
      add("cgnat", L::Problem, "Tailscale blocks the portal's address", h + " has the address " + a.ip + ", in the range Tailscale keeps for itself, and drops answers from. Run: sudo tailscale down, sign in, then sudo tailscale up.");
      break;
    }
    if (net::in_cgnat(n.address()) || net::in_cgnat(n.gateway)) {
      add("cgnat", L::Problem, "This Wi-Fi uses Tailscale's addresses", "The Wi-Fi gives out addresses that Tailscale keeps for itself, so it drops answers. Run: sudo tailscale down, sign in, then sudo tailscale up.");
    }
  }
  if (clock_error_ > 300 || clock_error_ < -300) {
    const long long days = std::llabs(clock_error_) / 86400;
    add("clock", days > 0 ? L::Problem : L::Warning, "The Zero's clock is wrong",
        "It is " + when(std::time(nullptr)) + " here, but " + when(std::time(nullptr) - clock_error_) + " on the network. With a wrong clock, secure pages are refused.");
  }
  for (const auto& f : met_) add(f.id.c_str(), f.level, f.title, f.detail);
  if (s.kind == Kind::Untrusted) {
    add("certificate", L::Problem, "Certificate of " + s.host + " not trusted",
        "Common for portals with a self-made certificate. A browser stops here, sometimes without a message. Trust it only on a Wi-Fi you know.");
  }
  if (s.kind == Kind::Stuck) {
    add("stuck", L::Problem, "The portal's next step does not answer", s.message + ". Press R to try again.");
  }
  if (s.kind == Kind::NeedsBrowser) {
    add("scripts", L::Info, "This page needs the full browser", "The page is built by scripts. Press B to open it in Chromium, through PortalPass's own connection.");
  }
  if (s.kind == Kind::Blocked) {
    add("blocked", L::Problem, "No internet and no sign-in page",
        (s.message.empty() ? std::string("Nothing answers") : s.message) + ". Try R again, W to restart the Wi-Fi, or O to type the portal's address from your phone.");
  }
  if (const Form* f = s.sign_in_form(); f && f->guessed) {
    add("guess", L::Warning, "Part of this sign-in is a guess", "The page's script puts the sign-in together in a way PortalPass can't read. If it is refused although your data is right, press B to use Chromium.");
  }
  if (plain_http_form_ && s.kind == Kind::SignIn) {
    add("plain", L::Warning, "This sign-in is not encrypted", "The portal takes the password without encryption. Others on this Wi-Fi could read it. Use a password you use nowhere else.");
  }
  if (!n.default_interface.empty() && n.default_interface != n.interface) {
    add("route", L::Info, "Other programs use " + n.default_interface, "The default route is " + n.default_interface + ", but the sign-in is for " + n.interface + ". PortalPass always uses " + n.interface + ".");
  }
  if (s.kind == Kind::Online && s.after_submit && n.tailscale) {
    add("tailscale-back", L::Info, "Tailscale reconnects by itself", "It can take a minute before it works again.");
  }
}

std::string Engine::report(const State& s, const std::vector<std::string>& browser_log) const {
  const net::NetInfo& n = s.net;
  std::string o = "PortalPass " PORTALPASS_VERSION " report, " + when(std::time(nullptr)) + "\n";
  o += "Passwords, typed names, cookie values and link values are left out. <12> means 12 characters.\n\n";
  o += "RESULT: " + std::string(kind_name(s.kind)) + (s.after_submit ? " (after signing in)" : "") + "\n";
  if (!s.message.empty()) o += "Message: " + redactor_.text(s.message) + "\n";
  o += "\nFOUND\n";
  if (s.findings.empty()) o += "- nothing unusual\n";
  for (const auto& f : s.findings) o += "- " + redactor_.text(f.title) + "\n  " + redactor_.text(f.detail) + "\n";
  o += "\nNETWORK\n";
  o += "Interface: " + (n.interface.empty() ? "none" : n.interface) + (n.wifi ? " (Wi-Fi)" : "") + ", default route: " + n.default_interface + "\n";
  o += "Name: " + n.ssid + ", security: " + (n.security.empty() ? "none" : n.security) + ", signal: " + std::to_string(n.signal) + "%\n";
  o += "Address: " + n.ip + ", gateway: " + n.gateway + ", hardware: " + mask_macs(n.mac) + "\n";
  o += "Name servers of the network: " + join(n.dns) + "\n";
  o += "Name servers of the system: " + join(n.system_dns) + "\n";
  o += "Tailscale: " + std::string(n.tailscale ? "on" : "off") + (n.tailscale_dns ? ", answers all lookups" : "") + "\n";
  o += "Portal address from the network: " + (n.portal_api.empty() ? "none" : redactor_.url(n.portal_api)) + "\n";
  o += "Clock: " + when(std::time(nullptr)) + ", ahead of the network by " + std::to_string(clock_error_) + " s\n";
  o += "\nSTEPS\n";
  for (const auto& st : steps_) {
    o += st.what + "\n";
    if (!st.result.empty()) o += "    " + st.result + (st.ms > 0 ? " (" + std::to_string(st.ms) + " ms)" : "") + "\n";
  }
  if (!s.page.text.empty()) {
    o += "\nTEXT ON THE LAST PAGE (" + redactor_.url(s.page.url) + ")\n" + redactor_.text(s.page.text.substr(0, 1500)) + "\n";
    if (!s.page.script_files.empty()) o += "Script files:\n";
    for (const auto& f : s.page.script_files) o += "  " + redactor_.url(f) + "\n";
  }
  if (!browser_log.empty()) {
    o += "\nFULL BROWSER\n";
    for (const auto& l : browser_log) o += redactor_.text(l) + "\n";
  }
  for (const auto& [url, source] : sources_) {
    o += "\nSOURCE OF " + redactor_.url(url) + "\n" + redactor_.text(mask_input_values(source)) + "\n";
  }
  return o;
}

}  // namespace portalpass::portal
