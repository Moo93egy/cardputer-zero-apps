// Unit tests: links, page reading, portal quirks, sign-in flows against pretend portals, the report's
// redaction, name lookups, settings. No framework: plain checks. The real network parts are tested by
// tools/portal-lab.sh.
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <string>

#include "core/redact.h"
#include "demo/demo.h"
#include "net/dns.h"
#include "net/netinfo.h"
#include "net/url.h"
#include "portal/browser.h"
#include "portal/engine.h"
#include "store/config.h"

namespace {

int g_failed = 0;
int g_checks = 0;

#define CHECK(cond)                                                        \
  do {                                                                     \
    ++g_checks;                                                            \
    if (!(cond)) {                                                         \
      ++g_failed;                                                          \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                      \
  } while (0)

using namespace portalpass;
using Kind = portal::State::Kind;

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

void test_urls() {
  using net::resolve;
  const std::string b = "https://p.example:8443/a/b/login.html?x=1";
  CHECK(resolve(b, "next.html") == "https://p.example:8443/a/b/next.html");
  CHECK(resolve(b, "../c") == "https://p.example:8443/a/c");
  CHECK(resolve(b, "/top") == "https://p.example:8443/top");
  CHECK(resolve(b, "?y=2") == "https://p.example:8443/a/b/login.html?y=2");
  CHECK(resolve(b, "//other.example/z") == "https://other.example/z");
  CHECK(resolve(b, "http://1.1.1.1/login") == "http://1.1.1.1/login");
  CHECK(resolve(b, "javascript:go()").empty());
  CHECK(resolve(b, "mailto:a@b.c").empty());
  CHECK(resolve(b, "") == b);
  CHECK(resolve("http://h", "a b") == "http://h/a%20b");
  CHECK(net::parse_url("https://user:pw@h.example/").host == "h.example");
  CHECK(net::parse_url("HTTP://H.Example?q").str() == "http://h.example/?q");
  CHECK(!net::parse_url("http://h:99999/").ok);
  CHECK(!net::parse_url("ftp://h/").ok);
  CHECK(net::parse_url("https://h:443/").origin() == "https://h");
  CHECK(net::form_encode({{"a b", "\xC3\xA4&="}}) == "a%20b=%C3%A4%26%3D");
  CHECK(net::parse_query("a=1&b=x%20y&c")[1].second == "x y");
  CHECK(net::in_cgnat("100.64.0.1") && net::in_cgnat("100.127.9.9") && !net::in_cgnat("100.128.0.1"));
}

void test_page() {
  const auto p = portal::parse_page(R"X(<html><head><title> Guest &amp; Staff </title><base href="/p/"></head><body>
    <!-- <form action=x><input name=no></form> -->
    <form action="login?x=1&amp;y=2" method=POST onsubmit="return go()">
      <table><tr><td>User&nbsp;ID:</td><td><input name=uid></td></tr>
      <tr><td>Password*</td><td><input type=PASSWORD name=pw></td></tr></table>
      <label><input type=checkbox name=ok value=yes checked> I agree</label>
      <select name=dom><option value=a>Staff<option value=b selected>Guest</select>
      <input type=radio name=r value=1><input type=radio name=r value=2 checked>
      <input type=hidden name=tok value="a&quot;b"><button type=submit name=go value=1><b>Log</b> in</button></form>
    <div style="display: none">secret error</div><p>Invalid login</p></body></html>)X", "https://h.example/x/y");
  CHECK(p.title == "Guest & Staff");
  CHECK(p.forms.size() == 1 && p.main_form() == 0);
  const portal::Form& f = p.forms[0];
  CHECK(f.action == "https://h.example/p/login?x=1&y=2" && f.method == "POST" && f.has_password());
  CHECK(f.find("uid") && f.find("uid")->label == "User ID");
  CHECK(f.find("pw") && f.find("pw")->label == "Password");
  CHECK(f.find("ok") && f.find("ok")->label == "I agree" && f.find("ok")->checked);
  CHECK(f.find("dom") && f.find("dom")->value == "b" && f.find("dom")->options.size() == 2 && f.find("dom")->options[0].second == "Staff");
  CHECK(f.find("r") && f.find("r")->value == "2" && f.find("r")->options.size() == 2);
  CHECK(f.find("go") && f.find("go")->label == "Log in");
  CHECK(portal::error_text(p) == "Invalid login");
  const auto params = net::form_encode(portal::Engine::build_params(p, f, {{"uid", "me"}, {"pw", "x y"}}, 6));
  CHECK(params == "uid=me&pw=x%20y&ok=yes&dom=b&r=2&tok=a%22b&go=1");
  CHECK(net::form_encode(portal::Engine::build_params(p, f, {{"ok", ""}}, -1)).find("&ok=") == std::string::npos);

  // Broken pages must not hang or crash.
  for (const char* bad : {"", "<", "<a", "<!--", "<input name='x", "<script>", "<form><input", "a<b c", "<option>", "</form></label></select>",
                          "<title>", "&#x;&#99999999;&bad;", "<p style='display:none'>", "<button>", "<label><form></label>"}) portal::parse_page(bad, "http://h/");
  CHECK(portal::parse_page("<form name=f><input type=password name=p></form>", "http://h/a").forms[0].action == "http://h/a");
  CHECK(portal::parse_page("<input type=password id=p><script src=/app.js></script>", "http://h/").loose_password);
}

void test_scripts() {
  auto redirect = [](const std::string& js) { return portal::parse_page("<script>" + js + "</script>", "http://h/a/").script_redirect(); };
  CHECK(redirect("window.location = \"http://x.example/fgtauth?0a\";") == "http://x.example/fgtauth?0a");
  CHECK(redirect("top.location.href='login.html'") == "http://h/a/login.html");
  CHECK(redirect("location.replace( \"https:\\/\\/p.example\\/g\" )") == "https://p.example/g");
  CHECK(redirect("if (location.href == 'x') {}").empty());
  CHECK(redirect("location.href = 'http://x/?u=' + escape(u)").empty());
  const auto relay = portal::parse_page("<body onload=\"document.forms[0].submit()\"><form method=post action=http://1.1.1.1/login.html><input type=hidden name=u value=1></form>", "https://p/");
  CHECK(relay.auto_form() == 0);
  const auto login = portal::parse_page("<form method=post action=/l><input name=u><input type=password name=p></form><script>function s(){document.forms[0].submit()}</script>", "https://p/");
  CHECK(login.auto_form() == -1 && login.main_form() == 0);
  portal::parse_page("<script>" + std::string(300000, 'a') + "location='" + std::string(300000, 'b') + "</script>", "http://h/").script_redirect();
}

void test_quirks() {
  // MikroTik with CHAP: md5(chr(id) + password + challenge).
  const auto p = portal::parse_page("<script>function doLogin(){document.sendin.username.value=document.login.username.value;"
      "document.sendin.password.value = hexMD5('\\141' + document.login.password.value + '\\142c');document.sendin.submit();return false;}</script>"
      "<form name=login action=http://10.0.0.1/login method=post onsubmit='return doLogin()'><input name=username><input name=password type=password><input type=submit value=OK></form>", "http://10.0.0.1/login");
  const auto q = portal::Engine::build_params(p, p.forms[0], {{"username", "u"}, {"password", "xyz"}}, 2);
  // md5("a" + "xyz" + "bc")
  CHECK(q.size() == 2 && q[1].second == "7bc973267ca645eec47f13265c4758e8");
  const auto cisco = portal::parse_page("<form method=post action=/login.html><input type=hidden name=buttonClicked value=0><input name=username></form>", "http://1.1.1.1/");
  CHECK(portal::Engine::build_params(cisco, cisco.forms[0], {}, -1)[0].second == "4");
}

void test_redaction() {
  Redactor r;
  r.add_secret("moo ann");
  r.add_secret("12");  // too short to hide safely
  CHECK(r.url("https://h.example:8443/login.html?mac=aa-bb-cc-dd-ee-ff&token=abc&go") == "https://h.example:8443/login.html?mac=<17>&token=<3>&go");
  CHECK(r.url("http://h/p;jsessionid=ABC?x=1") == "http://h/p;...?x=<1>");
  CHECK(r.text("hi moo ann") == "hi ***");
  CHECK(r.text("u=moo%20ann") == "u=***");
  CHECK(!has(r.text("go to https://h/x?sid=5555 now"), "5555"));
  CHECK(has(r.text("go to https://h/x?sid=5555 now"), " now"));
  CHECK(r.text("AA:BB:CC:DD:EE:FF") == "AA:BB:CC:xx:xx:xx");
  CHECK(r.text("id 8f14e45fceea167a5a36dedd4bea2543 end") == "id <32 chars> end");
  CHECK(r.text("A plain sentence about internationalisation.") == "A plain sentence about internationalisation.");
}

void test_network_text() {
  const auto f = net::split_terse("yes:Caf\\: 5\\\\G:70:WPA2 802.1X");
  CHECK(f.size() == 4 && f[1] == "Caf: 5\\G" && f[3] == "WPA2 802.1X");
  net::NetInfo n;
  net::parse_device_show("GENERAL.HWADDR:02:00:00:00:00:01\nIP4.ADDRESS[1]:10.1.2.3/24\nIP4.GATEWAY:10.1.2.1\nIP4.DNS[1]:10.1.2.1\nIP4.DNS[2]:9.9.9.9\n"
                         "DHCP4.OPTION[3]:captive_portal = https://p.example/api\n", n);
  CHECK(n.mac == "02:00:00:00:00:01" && n.address() == "10.1.2.3" && n.gateway == "10.1.2.1" && n.dns.size() == 2);
  CHECK(n.portal_api == "https://p.example/api");
  std::string out;
  CHECK(net::run_program({"echo", "a b"}, out) == 0 && out == "a b\n");
  CHECK(net::run_program({"no-such-program-here"}, out) == -1);
  CHECK(net::run_program({"sleep", "5"}, out, 100) == -2);

  std::string ip;
  int rc = 0;
  const std::string q = net::dns::query(0x1234, "a.example");
  std::string a = q;
  a[2] = '\x81', a[3] = '\x80', a[7] = 2;
  // A CNAME first, then the address, with compressed names.
  a += std::string("\xC0\x0C\0\5\0\1\0\0\0\x3C\0\4\1b\xC0\x0E", 16) + std::string("\xC0\x0C\0\1\0\1\0\0\0\x3C\0\4\x0A\0\0\7", 16);
  CHECK(net::dns::parse(a, 0x1234, ip, rc) == 1 && ip == "10.0.0.7");
  CHECK(net::dns::parse(a, 0x1235, ip, rc) == -1);
  for (size_t i = 0; i < a.size(); ++i) net::dns::parse(a.substr(0, i), 0x1234, ip, rc);  // cut short: no crash
  CHECK(net::dns::query(1, "a..b").empty());
  CHECK(portal::base64_decode("aGVsbG8=") == "hello");
}

// Answers from a table: "GET http://..." -> response.
class Table : public net::Fetcher {
 public:
  std::map<std::string, net::Response> answers;
  std::vector<net::Request> asked;
  net::Response fetch(const net::Request& q) override {
    asked.push_back(q);
    auto it = answers.find(q.method + " " + q.url);
    if (it != answers.end()) return it->second;
    net::Response r;
    r.problem = net::Response::Problem::Connect;
    r.error = net::parse_url(q.url).host + " refuses the connection";
    return r;
  }
  void forget_cookies() override {}
  void page(const std::string& what, const std::string& body, long status = 200) {
    net::Response r;
    r.status = status;
    r.body = body;
    answers[what] = r;
  }
  void redirect(const std::string& what, const std::string& to) {
    net::Response r;
    r.status = 302;
    r.location = to;
    answers[what] = r;
  }
};

portal::Engine::Env env_of(net::Fetcher& f) {
  portal::Engine::Env e;
  e.netinfo = demo::demo_network;
  e.fetcher = &f;
  return e;
}

const char* k204 = "GET http://connectivitycheck.gstatic.com/generate_204";
const char* kText = "GET http://detectportal.firefox.com/success.txt";

void test_demo_flow() {
  demo::DemoPortal d;
  portal::Engine e(demo::demo_env(d));
  auto s = e.check();
  CHECK(s.kind == Kind::SignIn && s.page.title == "Riverside Guest Wi-Fi" && !s.after_submit);
  // Tailscale answers lookups and cannot find the portal: that is the first thing to say.
  CHECK(!s.findings.empty() && s.findings[0].id == "system-dns" && has(s.findings[0].title, "Tailscale"));
  const int button = static_cast<int>(s.sign_in_form()->inputs.size()) - 1;
  s = e.submit(s, {{"username", "guest"}, {"password", "hunter22"}, {"terms", "1"}}, button);
  CHECK(s.kind == Kind::SignIn && s.after_submit && has(s.message, "Invalid user name"));
  const std::string bad = e.report(s, {"> POST https://x/?a=hunter22"});
  CHECK(!has(bad, "hunter22") && !has(bad, "guest\n") && has(bad, "password<8>") && has(bad, "Invalid user name"));
  s = e.submit(s, {{"username", "guest"}, {"password", "1234"}, {"terms", "1"}}, button);
  CHECK(s.kind == Kind::Online && s.after_submit);
  CHECK(e.online());
}

void test_flows() {
  {  // already online
    Table t;
    t.page(k204, "", 204);
    t.page(kText, "success\n");
    portal::Engine e(env_of(t));
    CHECK(e.check().kind == Kind::Online);
    CHECK(!t.asked[0].cookies);
  }
  {  // one check address is let through, the other is caught
    Table t;
    t.page(k204, "", 204);
    t.redirect(kText, "http://p.example/");
    t.page("GET http://p.example/", "<form method=post><input name=code><input type=submit></form>");
    portal::Engine e(env_of(t));
    CHECK(e.check().kind == Kind::SignIn);
  }
  {  // the page opens, but the form goes to a host that does not answer: the standstill
    Table t;
    t.redirect(k204, "https://p.example/");
    t.page("GET https://p.example/", "<form method=post action=https://ctl.example/go><input name=u><input type=password name=p><input type=submit></form>");
    portal::Engine e(env_of(t));
    auto s = e.check();
    s = e.submit(s, {{"u", "me"}, {"p", "secret99"}}, 2);
    CHECK(s.kind == Kind::Stuck && s.after_submit && s.host == "ctl.example" && has(s.message, "refuses"));
    CHECK(!has(e.report(s, {}), "secret99"));
    CHECK(t.asked[2].method == "POST" && t.asked[2].referer == "https://p.example/");
  }
  {  // meta refresh, script redirect, relay form, untrusted certificate
    Table t;
    t.page(k204, "<meta http-equiv=refresh content='0; url=http://a.example/1'>");
    t.page("GET http://a.example/1", "<script>window.location='/2'</script>");
    t.page("GET http://a.example/2", "<form method=post action=https://b.example/in><input type=hidden name=s value=7></form><script>document.forms[0].submit()</script>");
    net::Response bad;
    bad.problem = net::Response::Problem::Certificate;
    bad.error = "the certificate of b.example is not trusted";
    t.answers["POST https://b.example/in"] = bad;
    portal::Engine e(env_of(t));
    const auto s = e.check();
    CHECK(s.kind == Kind::Untrusted && s.host == "b.example");
    CHECK(t.asked.back().body == "s=7");
  }
  {  // endless redirects end
    Table t;
    t.redirect(k204, "http://a/");
    t.redirect("GET http://a/", "http://b/");
    t.redirect("GET http://b/", "http://a/");
    portal::Engine e(env_of(t));
    CHECK(e.check().kind == Kind::Stuck && t.asked.size() < 40);
  }
  {  // a page made by scripts
    Table t;
    t.page(k204, "<div id=app></div><script src=/app.js></script>");
    portal::Engine e(env_of(t));
    CHECK(e.check().kind == Kind::NeedsBrowser);
  }
  {  // a WISPr hotspot without a form
    Table t;
    t.page(k204, "<!--<WISPAccessGatewayParam><Redirect><LoginURL>https://w.example/l?a=1&amp;b=2</LoginURL></Redirect></WISPAccessGatewayParam>-->");
    portal::Engine e(env_of(t));
    const auto s = e.check();
    CHECK(s.kind == Kind::SignIn && s.sign_in_form()->action == "https://w.example/l?a=1&b=2");
  }
  {  // nothing answers; the network names its portal itself
    Table t;
    portal::Engine::Env env = env_of(t);
    env.netinfo = [] {
      auto n = demo::demo_network();
      n.portal_api = "https://api.example/cp";
      return n;
    };
    t.page("GET https://api.example/cp", R"({"captive":true,"user-portal-url":"https:\/\/p.example\/x"})");
    t.page("GET https://p.example/x", "<form method=post><input type=submit value=Accept></form>");
    portal::Engine e(env);
    CHECK(e.check().kind == Kind::SignIn);
  }
  {  // no network, wrong clock, Tailscale's address range
    Table t;
    portal::Engine::Env env = env_of(t);
    env.netinfo = [] { return net::NetInfo{}; };
    portal::Engine none(env);
    CHECK(none.check().kind == Kind::NoNetwork && t.asked.empty());
    net::Response r;
    r.status = 200;
    r.date = static_cast<long long>(std::time(nullptr)) + 90 * 86400;
    r.body = "<form method=post action=http://p/><input type=password name=p><input type=submit></form>";
    t.answers[k204] = r;
    env.netinfo = [] {
      auto n = demo::demo_network();
      n.ip = "100.70.1.2/16";
      return n;
    };
    portal::Engine e(env);
    std::string ids;
    for (const auto& f : e.check().findings) ids += f.id + " ";
    CHECK(has(ids, "clock") && has(ids, "cgnat") && has(ids, "plain"));
  }
}

// A controller's page whose visible boxes are copied into hidden ones, as seen on a guest network.
const char* kVisitor = R"H(<html><head><title>Guest Portal</title><script>
function submitAction(){
  var link = document.location.href; var redirectUrl = "";
  if (document.forms[0].action == "") { document.forms[0].action = args.switch_url; }
  document.forms[0].redirect_url.value = redirectUrl;
  document.forms[0].password.value = document.forms[0].visitid.value;
  // letters only
  var username = document.getElementById("ln").value.replace(/[^a-z]/gi, '');
  if (username.length > 11)
    username = username.substring(0, 11);
  document.forms[0].username.value = username + document.forms[0].visitid.value;
  document.forms[0].buttonClicked.value = 4;
  document.forms[0].submit();
}</script></head><body><form method="post" action="%A%">
<input type="hidden" name="buttonClicked" value="0"><input type="hidden" name="redirect_url" value=""><input type="hidden" name="err_flag" value="0">
Last name: <input type="text" name="lastname" id="ln"> Visitor ID: <input type="text" name="visitid">
<label><input type="checkbox" id="ok"> I accept terms and conditions</label><input type="submit" name="Submit" value="Submit" onclick="submitAction()">
<input type="hidden" name="username"><input type="hidden" name="password"></form></body></html>)H";

std::string visitor_page(const std::string& action) {
  std::string h = kVisitor;
  return h.replace(h.find("%A%"), 3, action);
}

void test_visitor_page() {
  const std::string url = "https://guest.example/login.html?redirect=http://check.example/a?b=1";
  {
    Table t;
    t.redirect(k204, url);
    t.page("GET " + url, visitor_page("javascript:submitAction()"));
    t.page("POST " + url, visitor_page("javascript:submitAction()"));
    portal::Engine e(env_of(t));
    auto s = e.check();
    CHECK(s.kind == Kind::SignIn && s.sign_in_form() && s.sign_in_form()->action == url && s.sign_in_form()->is_login());
    CHECK(s.sign_in_form()->inputs[5].type == "checkbox" && s.sign_in_form()->key(5) == "#5" && s.sign_in_form()->inputs[5].label == "I accept terms and conditions");
    s = e.submit(s, {{"lastname", "O'Smithson-Longname"}, {"visitid", "998877"}, {"#5", "1"}}, 6);
    std::string sent;
    for (const auto& q : t.asked) if (q.method == "POST") sent = q.body;
    CHECK(sent == "buttonClicked=4&redirect_url=http%3A%2F%2Fcheck.example%2Fa%3Fb%3D1&err_flag=0&lastname=O%27Smithson-Longname&visitid=998877&Submit=Submit&username=OSmithsonLo998877&password=998877");
    CHECK(s.kind == Kind::SignIn && has(s.message, "asks for the sign-in again"));
    const std::string r = e.report(s, {});
    CHECK(has(r, "function submitAction()") && has(r, "action=javascript:submitAction()") && !has(r, "Smithson") && !has(r, "998877"));
  }
  {  // the controller's address comes in the link
    const std::string u = "https://guest.example/p?switch_url=https%3A%2F%2F192.0.2.1%2Flogin.html&redirect=x";
    auto p = portal::parse_page(visitor_page(""), u);
    CHECK(portal::prepare_cisco_form(p, p.forms[0]) && p.forms[0].action == "https://192.0.2.1/login.html");
    p = portal::parse_page(visitor_page("/login.html"), u);
    CHECK(portal::prepare_cisco_form(p, p.forms[0]) && p.forms[0].action == "https://guest.example/login.html");
  }
  const auto loose = portal::parse_page("<form><p>Rules<p><input type=checkbox id=a> I accept <a href=/t>the terms</a><p>Name<input name=n></form>", url);
  CHECK(loose.forms[0].inputs[0].label == "I accept the terms" && loose.forms[0].inputs[1].label == "Name");
  {  // the script writes the address when the page opens; without one in the link browsers go to "undefined"
    std::string h = visitor_page("javascript:none()");
    h.replace(h.find("function submitAction"), 0, "function load(){ document.forms[0].action = args.switch_url; }\n");
    auto p = portal::parse_page(h, url);
    CHECK(portal::prepare_cisco_form(p, p.forms[0]) && p.forms[0].action == "https://guest.example/undefined" && !p.forms[0].guessed);
    p = portal::parse_page(h, "https://guest.example/p?switch_url=https%3A%2F%2F192.0.2.1%2Flogin.html");
    CHECK(portal::prepare_cisco_form(p, p.forms[0]) && p.forms[0].action == "https://192.0.2.1/login.html");
    h.replace(h.find("username + document"), 8, "md5(username)");
    p = portal::parse_page(h, url);
    CHECK(portal::prepare_cisco_form(p, p.forms[0]) && p.forms[0].guessed && portal::describe(p.forms[0].find("username")->recipe) == "lastname");
  }
  {  // how values are put together
    const std::map<std::string, std::string> boxes = {{"a", "a"}, {"b", "b"}, {"idb", "b"}}, typed = {{"a", " Ann-Lee "}, {"b", "77"}};
    auto make = [&](const std::string& js) {
      const std::string clean = portal::strip_comments("function f(){\n" + js + "\n}");
      const auto all = portal::assignments(clean, "u", "value");
      portal::Recipe r;
      return all.size() == 1 && portal::read_recipe(clean, all[0], boxes, r) ? portal::cook(r, typed) : std::string("?");
    };
    CHECK(make("f.u.value = f.a.value") == " Ann-Lee ");
    CHECK(make("f.u.value = 'DOM\\\\' + f.a.value;") == "?");  // escapes are not read
    CHECK(make("f.u.value = 'x+;' + f.a.value.trim().toUpperCase() + document.getElementById('idb').value; // done") == "x+;ANN-LEE77");
    CHECK(make("var x = f.a.value; x = x.replace(/\\s+/g, ''); f.u.value = x.substr(1, 3) + '@' + f.b.value") == "nn-@77");
    CHECK(make("const n = f.a.value.replace('-', '').slice(1);\nf.u.value = n\n  + f.b.value") == "AnnLee 77");
    CHECK(make("var x = f.a.value; if (x == 'q') x = f.b.value; f.u.value = x") == "?");
    CHECK(make("f.u.value = encrypt(f.a.value)") == "?" && make("f.u.value = f.a.value.length") == "?" && make("f.u.value = u2") == "?");
    CHECK(make("if (z) { f.u.value = f.a.value }") == "?" && make("var x = x; f.u.value = x") == "?" && make("f.u.value = ((((f.a.value") == "?");
  }
  auto other = portal::parse_page("<form method=post action=javascript:go()><input name=a><input type=submit></form>", url);
  CHECK(!portal::prepare_cisco_form(other, other.forms[0]) && other.forms[0].action.empty());
  // What a server wrote into a box stays out of the report.
  Table t;
  t.page(k204, "<form method=post><input name=a value='abcdef'><input type=hidden name=b value=ghijk><input type=submit value=Continue></form>");
  portal::Engine e(env_of(t));
  const std::string r = e.report(e.check(), {});
  CHECK(!has(r, "abcdef") && !has(r, "ghijk") && has(r, "value=Continue"));
}

void test_config() {
  const std::string dir = std::filesystem::temp_directory_path() / ("portalpass-test-" + std::to_string(::getpid()));
  std::filesystem::create_directories(dir);
  store::Config c;
  c.logins.push_back({"Work", "https://p.example", {{"user", "a"}, {"id", "b"}}, true});
  c.pins["p.example"] = "sha256//x";
  c.zoom = 90;
  CHECK(store::save(dir, c));
  struct stat st{};
  CHECK(::stat((dir + "/config.json").c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
  bool damaged = false;
  store::Config d = store::load(dir, &damaged);
  CHECK(!damaged && d.zoom == 90 && d.pins.size() == 1);
  CHECK(d.find("Work", "https://p.example") && d.find("Work", "https://p.example")->automatic);
  // Never offered elsewhere: another Wi-Fi, another server, or the same server without encryption.
  CHECK(!d.find("Cafe", "https://p.example") && !d.find("Work", "https://evil.example") && !d.find("Work", "http://p.example"));
  store::write_private(dir + "/config.json", "{\"logins\": 5, ");
  store::load(dir, &damaged);
  CHECK(damaged);
  for (int i = 0; i < 5; ++i) store::write_private(dir + "/report-2026010" + std::to_string(i) + ".txt", "x");
  store::write_private(dir + "/mine.txt", "x");
  store::prune_reports(dir, 2);
  CHECK(!std::filesystem::exists(dir + "/report-20260102.txt") && std::filesystem::exists(dir + "/report-20260103.txt") && std::filesystem::exists(dir + "/mine.txt"));
  std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
  test_urls();
  test_page();
  test_scripts();
  test_quirks();
  test_visitor_page();
  test_redaction();
  test_network_text();
  test_demo_flow();
  test_flows();
  test_config();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
