// Unit tests: the terminal emulator, VNC (DES, handshake, pixels), websocket frames, Proxmox API
// parsing and sign-in flows against the demo server, certificate pinning. No framework: plain checks.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include "demo/demo_cert.h"
#include "demo/demo_server.h"
#include "net/tls.h"
#include "net/websocket.h"
#include "pve/client.h"
#include "pve/console.h"
#include "pve/format.h"
#include "pve/rfb.h"
#include "pve/term.h"
#include "store/config.h"

namespace {

int g_failed = 0;
int g_checks = 0;

#define CHECK(cond)                                                       \
  do {                                                                    \
    ++g_checks;                                                           \
    if (!(cond)) {                                                        \
      ++g_failed;                                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                     \
  } while (0)

using namespace proxzero;

void test_format() {
  CHECK(fmt::bytes(1536) == "1.50 KiB");
  CHECK(fmt::percent(0.256) == "26%");
  CHECK(fmt::duration(3 * 86400 + 4 * 3600) == "3d 4h");
  CHECK(fmt::ellipsize("abcdef", 4).size() > 0);
}

void test_base_url() {
  store::Server s;
  s.host = "192.168.1.10";
  CHECK(s.base_url() == "https://192.168.1.10:8006");
  s.host = "pve.lan:443";
  CHECK(s.base_url() == "https://pve.lan:443");
  s.host = "https://pve.example.com/";
  CHECK(s.base_url() == "https://pve.example.com");
  s.host = "https://pve.example.com:8006";
  CHECK(s.base_url() == "https://pve.example.com:8006");
  s.host = "fd00::10";
  CHECK(s.base_url() == "https://[fd00::10]:8006");
  s.username = "root";
  s.realm = "pam";
  CHECK(s.user_id() == "root@pam");
}

void test_term() {
  term::Screen t(20, 5);
  t.feed("hello\r\nworld");
  CHECK(t.text(0).rfind("hello", 0) == 0);
  CHECK(t.text(1).rfind("world", 0) == 0);
  CHECK(t.cursor_x() == 5 && t.cursor_y() == 1);
  t.feed("\x1b[2J\x1b[3;4HX");
  CHECK(t.text(2) .substr(3, 1) == "X");
  t.feed("\x1b[1;31mR\x1b[0m");
  CHECK(t.row(2)[4].fg != term::kDefault);
  CHECK(t.row(2)[4].attr & term::kBold);
  // Cursor position report.
  t.feed("\x1b[6n");
  CHECK(t.take_reply() == "\x1b[3;6R");
  // Scrolling keeps history.
  term::Screen s(10, 3);
  s.feed("1\r\n2\r\n3\r\n4\r\n5");
  CHECK(s.text(2).rfind("5", 0) == 0);
  CHECK(s.history_size() == 2);
  // Alternate screen keeps the main one.
  s.feed("\x1b[?1049h\x1b[H\x1b[2JALT");
  CHECK(s.text(0).rfind("ALT", 0) == 0);
  s.feed("\x1b[?1049l");
  CHECK(s.text(2).rfind("5", 0) == 0);
  // Application cursor keys.
  s.feed("\x1b[?1h");
  CHECK(s.app_cursor_keys());
  // UTF-8 and line drawing.
  term::Screen u(10, 2);
  u.feed("\xC3\xA9\x1b(0q\x1b(B");
  CHECK(u.row(0)[0].ch == 0xE9);
  CHECK(u.row(0)[1].ch == 0x2500);
  // OSC title ended by ST.
  u.feed("\x1b]0;my title\x1b\\ok");
  CHECK(u.title() == "my title");
  // Wrap at the right edge.
  term::Screen w(4, 3);
  w.feed("abcdef");
  CHECK(w.text(0) == "abcd");
  CHECK(w.text(1).rfind("ef", 0) == 0);
}

void test_des() {
  // FIPS 81 / classic test vector.
  const uint8_t key[8] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
  const uint8_t in[8] = {0x4E, 0x6F, 0x77, 0x20, 0x69, 0x73, 0x20, 0x74};
  const uint8_t want[8] = {0x3F, 0xA4, 0x0E, 0x8A, 0x98, 0x4D, 0x48, 0x15};
  uint8_t out[8];
  rfb::des_encrypt_block(key, in, out);
  CHECK(std::memcmp(out, want, 8) == 0);
  const std::string resp = rfb::vnc_auth_response(std::string(16, '\0'), "password");
  CHECK(resp.size() == 16);
}

std::string be16(int v) { return std::string{static_cast<char>(v >> 8), static_cast<char>(v & 0xff)}; }
std::string be32(uint32_t v) { return be16(static_cast<int>(v >> 16)) + be16(static_cast<int>(v & 0xffff)); }

void test_rfb() {
  rfb::Client c("secret");
  std::string srv = "RFB 003.008\n";
  CHECK(c.feed(srv.data(), srv.size()));
  CHECK(c.take_out() == "RFB 003.008\n");
  srv = std::string("\x01\x02", 2);  // one type: VNC auth
  CHECK(c.feed(srv.data(), srv.size()));
  CHECK(c.take_out() == std::string("\x02", 1));
  srv = std::string(16, 'c');
  CHECK(c.feed(srv.data(), srv.size()));
  CHECK(c.take_out() == rfb::vnc_auth_response(std::string(16, 'c'), "secret"));
  srv = be32(0);  // SecurityResult OK
  CHECK(c.feed(srv.data(), srv.size()));
  CHECK(c.take_out() == std::string("\x01", 1));  // ClientInit shared
  // ServerInit 4x2, 32bpp format, name "vm".
  srv = be16(4) + be16(2) + std::string(16, '\0') + be32(2) + "vm";
  CHECK(c.feed(srv.data(), srv.size()));
  CHECK(c.ready());
  CHECK(c.width() == 4 && c.height() == 2);
  CHECK(c.desktop_name() == "vm");
  CHECK(!c.take_out().empty());  // SetPixelFormat + SetEncodings (+ first update request)
  // A raw 2x1 rectangle of RGB565 pixels at (1,1).
  srv = std::string("\x00\x00", 2) + be16(1) + be16(1) + be16(1) + be16(2) + be16(1) + be32(0) +
        std::string("\x00\xF8\xE0\x07", 4);
  CHECK(c.feed(srv.data(), srv.size()));
  CHECK(c.pixels()[5] == 0xF800);
  CHECK(c.pixels()[6] == 0x07E0);
  CHECK(c.take_dirty());
  // Key events are 8 bytes each.
  c.take_out();
  c.key(rfb::keysym::kReturn, true);
  CHECK(c.take_out().size() == 8);
  CHECK(rfb::needs_shift('A') && rfb::needs_shift('!') && !rfb::needs_shift('a'));
  // A failed authentication says why.
  rfb::Client bad("x");
  srv = "RFB 003.008\n" + std::string("\x01\x02", 2) + std::string(16, 'c') + be32(1) + be32(6) + "denied";
  bad.feed(srv.data(), srv.size());
  CHECK(bad.failed());
  CHECK(bad.error().find("denied") != std::string::npos);
}

void test_websocket() {
  using namespace net::ws;
  const std::string f = encode(kBinary, "hello", 0x01020304);
  CHECK(f.size() == 2 + 4 + 5);
  CHECK((static_cast<uint8_t>(f[1]) & 0x80) != 0);  // masked
  // A server frame (not masked).
  std::string s = std::string("\x82\x03", 2) + "abc" + std::string("\x81\x7E", 2) + be16(200) + std::string(200, 'x');
  Frame fr;
  long n = decode(s, 0, fr);
  CHECK(n == 5 && fr.opcode == kBinary && fr.payload == "abc");
  n = decode(s, 5, fr);
  CHECK(n == 4 + 200 && fr.payload.size() == 200);
  CHECK(decode(s.substr(0, 3), 0, fr) == 0);
  Url u;
  CHECK(parse_url("wss://pve.lan:8006/api2/json/nodes/pve1/vncwebsocket?port=5900", u));
  CHECK(u.tls && u.host == "pve.lan" && u.port == 8006 && u.path.rfind("/api2/json/nodes", 0) == 0);
  CHECK(parse_url("wss://[fd00::1]/x", u) && u.host == "fd00::1" && u.port == 443);
}

void test_parsers() {
  using pve::json;
  const json res = json::parse(R"([
    {"id":"qemu/100","type":"qemu","node":"pve1","vmid":"100","name":"a","status":"running","maxmem":2048,"mem":"1024","cpu":0.5},
    {"id":"lxc/200","type":"lxc","node":"pve1","vmid":200,"status":"stopped","template":1},
    {"id":"node/pve1","type":"node","node":"pve1","status":"online"}])");
  auto r = pve::parse_resources(res);
  CHECK(r.size() == 3);
  CHECK(r[0].vmid == 100 && r[0].running());
  CHECK(r[1].is_template);
  CHECK(!r[2].is_guest());
  auto types = pve::tfa_types_of("PVE:!tfa!%7B%22totp%22%3Atrue%2C%22recovery%22%3A%5B0%5D%2C%22webauthn%22%3Anull%7D:1::sig");
  CHECK(types.size() == 2 && types[0] == "totp" && types[1] == "recovery");
  CHECK(pve::tfa_types_of("PVE:root@pam:1234::sig").empty());
  const auto rrd = pve::parse_rrd(json::parse(R"([{"time":1,"cpu":0.1},{"time":2}])"));
  CHECK(rrd.size() == 2 && std::isnan(rrd[1].cpu) && std::fabs(rrd[0].cpu - 0.1) < 1e-9);
  CHECK(pve::form_encode({{"a", "b c"}, {"d", "&"}}) == "a=b%20c&d=%26");
}

void test_certificate() {
  const net::CertInfo c = net::describe_certificate(demo::kDemoCertificate);
  CHECK(c.ok);
  CHECK(c.pin.rfind("sha256//", 0) == 0);
  CHECK(c.fingerprint.size() == 95);  // 32 bytes as "AB:" groups
  CHECK(c.subject.find("pve1") != std::string::npos);
}

store::Server demo_server(const std::string& host) {
  store::Server s;
  s.id = "t";
  s.host = host;
  s.username = "root";
  s.realm = "pam";
  return s;
}

void wait_task(pve::Client& c, const std::string& node, const std::string& upid) {
  for (int i = 0; i < 60; ++i) {
    auto t = c.task_status(node, upid);
    if (t.ok() && !t.value.running()) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

void test_demo_flows() {
  auto http = demo::make_demo_server();
  // Password sign-in.
  {
    pve::Client c(*http, demo_server("demo.pve"));
    auto bad = c.login("nope");
    CHECK(!bad.ok() && bad.error.kind == pve::ErrorKind::Auth);
    auto ok = c.login("demo");
    CHECK(ok.ok() && ok.value.signed_in);
    CHECK(c.has_session());
    auto res = c.resources();
    CHECK(res.ok() && res.value.size() > 5);
    auto v = c.version();
    CHECK(v.ok() && !v.value.empty());
    // Start a stopped guest and wait for its task.
    int stopped = 0;
    std::string node;
    for (const auto& g : res.value)
      if (g.type == "lxc" && g.status == "stopped" && !g.is_template) stopped = g.vmid, node = g.node;
    CHECK(stopped != 0);
    if (stopped) {
      auto up = c.guest_action(node, "lxc", stopped, "start");
      CHECK(up.ok() && up.value.rfind("UPID:", 0) == 0);
      wait_task(c, node, up.value);
      auto st = c.guest_status(node, "lxc", stopped);
      CHECK(st.ok() && st.value.running());
    }
    auto snaps = c.snapshots("pve1", "qemu", 100);
    CHECK(snaps.ok() && !snaps.value.empty());
    auto rrd = c.rrd("nodes/pve1", "hour", false);
    CHECK(rrd.ok() && rrd.value.size() > 10);
    auto tasks = c.tasks("", 0, 50);
    CHECK(tasks.ok() && !tasks.value.empty());
    auto st = c.storages("pve1");
    CHECK(st.ok() && !st.value.empty());
    auto log = c.syslog("pve1", 50);
    CHECK(log.ok() && !log.value.empty());
    // An offline node answers with an error, not a crash.
    auto off = c.node_status("pve3");
    CHECK(!off.ok());
  }
  // Two-factor sign-in.
  {
    store::Server s = demo_server("demo.pve");
    s.username = "tfa";
    s.realm = "pve";
    pve::Client c(*http, s);
    auto step = c.login("demo");
    CHECK(step.ok() && step.value.need_tfa && !step.value.signed_in);
    auto wrong = c.submit_tfa("totp", "000000");
    CHECK(!wrong.ok());
    auto right = c.submit_tfa("totp", "123456");
    CHECK(right.ok() && right.value.signed_in);
    CHECK(c.resources().ok());
  }
  // API token.
  {
    store::Server s = demo_server("demo.pve");
    s.auth = store::Server::Auth::Token;
    s.token_id = "root@pam!cardputer";
    s.token_secret = "00000000-0000-0000-0000-000000000000";
    pve::Client c(*http, s);
    CHECK(c.check().ok());
    CHECK(c.resources().ok());
  }
  // Self-signed certificate: untrusted until pinned.
  {
    pve::Client c(*http, demo_server("selfsigned.demo"));
    auto first = c.login("demo");
    CHECK(!first.ok() && first.error.kind == pve::ErrorKind::Untrusted);
    auto cert = c.fetch_certificate();
    CHECK(cert.ok() && cert.value.ok);
    c.trust(cert.value);
    CHECK(c.login("demo").ok());
  }
}

void test_demo_console() {
  auto http = demo::make_demo_server();
  auto c = std::make_shared<pve::Client>(*http, demo_server("demo.pve"));
  CHECK(c->login("demo").ok());
  pve::ConsoleSession s(c, pve::ConsoleSession::Kind::Terminal, "nodes/pve1", 60, 20);
  term::Screen t(60, 20);
  for (int i = 0; i < 50 && s.state() != pve::ConsoleSession::State::Open; ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  CHECK(s.state() == pve::ConsoleSession::State::Open);
  s.send("pveversion\r");
  std::string all;
  for (int i = 0; i < 50 && all.find("pve-manager") == std::string::npos; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    all += s.take_incoming();
  }
  CHECK(all.find("pve-manager") != std::string::npos);
  s.close();

  pve::ConsoleSession v(c, pve::ConsoleSession::Kind::Vnc, "nodes/pve1/qemu/100", 0, 0);
  for (int i = 0; i < 50 && v.state() != pve::ConsoleSession::State::Open; ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  CHECK(v.state() == pve::ConsoleSession::State::Open);
  rfb::Client r(v.vnc_password());
  for (int i = 0; i < 100 && !(r.ready() && r.take_dirty()); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const std::string in = v.take_incoming();
    if (!in.empty()) CHECK(r.feed(in.data(), in.size()));
    v.send(r.take_out());
  }
  CHECK(r.ready());
  CHECK(r.width() > 0 && r.height() > 0);
  v.close();
}

}  // namespace

int main() {
  test_format();
  test_base_url();
  test_term();
  test_des();
  test_rfb();
  test_websocket();
  test_parsers();
  test_certificate();
  test_demo_flows();
  test_demo_console();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
