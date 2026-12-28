// Unit tests, and sessions against real programs: sshd, telnetd and a simulated serial device. tests/run.sh starts those.
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>

#include "core/files.h"
#include "net/session.h"
#include "platform/keys.h"
#include "store/profile.h"
#include "term/render.h"

using namespace zutty;
using net::Session;
using net::TermKey;

static int g_checks = 0, g_failed = 0;
#define CHECK(x) (++g_checks, (x) ? (void)0 : (++g_failed, (void)std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x)))
template <class A, class B>
static void same(const A& a, const B& b, int line) {
  ++g_checks;
  if (a == b) return;
  ++g_failed;
  if constexpr (std::is_convertible_v<A, std::string>) std::printf("FAILED line %d:\n  got    [%s]\n  wanted [%s]\n", line, std::string(a).c_str(), std::string(b).c_str());
  else std::printf("FAILED line %d: got %lld, wanted %lld\n", line, static_cast<long long>(a), static_cast<long long>(b));
}
#define EQ(a, b) same(a, b, __LINE__)

static void test_terminal() {
  {
    term::Screen s(10, 4);
    s.feed("abc\r\n\x1b[31mred\x1b[0m\x1b[2;8Hxyz!");
    EQ(s.text(0), "abc");
    EQ(s.text(1), "red    xyz");
    EQ(s.text(2), "!");
    EQ(s.line(s.first_live() + 1)[0].fg, term::kIndexed + 1);
    s.feed("\x1b[6n");
    EQ(s.take_reply(), "\x1b[3;2R");
  }
  {  // a line that ends exactly at the edge doesn't wrap until the next letter
    term::Screen s(5, 3);
    s.feed("12345\r\nx");
    EQ(s.text(0), "12345");
    EQ(s.text(1), "x");
  }
  {  // scrollback, line ids, copying
    term::Screen s(8, 3);
    for (int i = 0; i < 10; ++i) s.feed("line" + std::to_string(i) + "\r\n");
    EQ(s.first_live() - s.oldest(), 8);
    EQ(s.text(s.oldest(), 0, s.oldest() + 1, 3), "line0\nline");
    s.feed("\x1b[3J");
    EQ(s.first_live(), s.oldest());
    for (int i = 0; i < 3000; ++i) s.feed("n\r\n");
    EQ(s.first_live() - s.oldest(), static_cast<int64_t>(term::Screen::kHistory));
    CHECK(s.line(s.oldest() - 1).empty());
  }
  {  // a switch writes for 80 columns: the picture folds long lines at spaces
    term::Screen s(80, 5);
    const auto rows = [&](int64_t id, int w, int keep) {
      std::string r;
      for (const auto& p : term::fold(s, id, w, keep)) r += "[" + std::string(static_cast<size_t>(p.indent), '>') + s.text(id, p.x0, id, p.x1 - 1) + "]";
      return r;
    };
    s.feed("Name........ line-4\r\nshort\r\n----------------------\r\n");
    EQ(rows(0, 18, -1), "[Name........][>>line-4]");
    EQ(rows(0, 19, -1), "[Name........ line-4]");
    EQ(rows(1, 18, -1), "[short]");
    EQ(rows(2, 18, -1), "[------------------][>>----]");
    EQ(rows(4, 18, -1), "[]");
    // The way a Hirschmann RSP does it: dots up to column 44, the value right behind them, and lines of up to 194 letters.
    const std::string label = "System description" + std::string(26, '.');
    s.feed("\x1b[2J\x1b[H" + label + "Hirschmann Rail Switch Power\r\n" + label + "x\r\n");
    const int64_t at = s.first_live();
    EQ(rows(at, 53, -1), "[" + label + "][>>Hirschmann Rail Switch Power]");
    EQ(rows(at, 45, -1), "[" + label + "][>>Hirschmann Rail Switch Power]");
    EQ(rows(at + 1, 44, -1), "[" + label + "][>>x]");
    EQ(rows(at, 80, -1), "[" + label + "Hirschmann Rail Switch Power]");
    std::string words;
    while (words.size() < 194) words += "word" + std::to_string(words.size()) + " ";
    s.feed("\x1b[2J\x1b[H" + words + "\r\n");
    std::string joined;
    for (const auto& p : term::fold(s, s.first_live(), 53, -1)) {
      std::string t;
      for (int x = p.x0; x < p.x1; ++x) {
        const auto& l = s.line(p.id + x / 80);
        t += static_cast<size_t>(x % 80) < l.size() ? static_cast<char>(l[static_cast<size_t>(x % 80)].ch) : ' ';
      }
      while (!t.empty() && t.back() == ' ') t.pop_back();
      CHECK(t.rfind("word", 0) == 0);  // no word is cut
      joined += t + " ";
    }
    EQ(joined, words);
    EQ(term::fold(s, 0, 19, 19).size(), 2u);  // the cursor behind the last letter needs a cell too
    EQ(term::fold(s, 1, 18, 5).size(), 1u);
    s.feed("\x1b[2J\x1b[H" + std::string(80, 'x') + "\r\ny");  // exactly full: no empty line
    EQ(s.text(1), "y");
    CHECK(!s.wrapped(s.first_live()));
    s.feed("\x1b[2J\x1b[H" + std::string(76, 'x') + " forward\r\ny");  // longer than 80: joined again
    const int64_t top = s.first_live();
    CHECK(s.wrapped(top) && !s.wrapped(top + 1));
    const auto p = term::fold(s, top, 53, -1);
    EQ(p.size(), 2u);
    EQ(p[1].x0, 53);
    EQ(p[1].x1, 104);
    s.feed("\x1b[2J\x1b[H" + std::string(79, 'x') + " forward\r\ny");
    EQ(s.text(s.first_live(), 0, s.first_live() + 2, 79), std::string(79, 'x') + " forward\ny");
    s.feed("\x1b[2J\x1b[H" + std::string(76, 'x') + " forward\r\ny");
    EQ(s.text(top, 0, top + 2, 79), std::string(76, 'x') + " forward\ny");
  }
  {  // a larger font cuts lines; the smaller one brings them back
    term::Screen s(20, 5);
    s.feed("0123456789abcdefghij\r\nend");
    s.resize(8, 3);
    EQ(s.text(0), "01234567");
    s.resize(20, 5);
    EQ(s.text(0), "0123456789abcdefghij");
    EQ(s.cursor_y(), 1);
    s.feed("\r\n2\r\n3\r\n4");
    s.resize(20, 2);
    EQ(s.text(0) + s.text(1), "34");
    EQ(s.text(s.oldest(), 0, s.oldest(), 99), "0123456789abcdefghij");
    s.resize(20, 5);
    EQ(s.text(0), "0123456789abcdefghij");
    EQ(s.text(4), "4");
    EQ(s.cursor_y(), 4);
  }
  {  // scroll region, insert and delete lines and letters
    term::Screen s(6, 5);
    s.feed("a\r\nb\r\nc\r\nd\r\ne\x1b[2;4r\x1b[4;1H\n");
    EQ(s.text(0) + s.text(1) + s.text(2) + s.text(3) + s.text(4), "acde");
    s.feed("\x1b[2;1H\x1b[L");
    EQ(s.text(1), "");
    EQ(s.text(2), "c");
    s.feed("\x1b[r\x1b[1;1Hhello\x1b[1;2H\x1b[2P\x1b[@");
    EQ(s.text(0), "h lo");
    EQ(s.first_live(), 0);  // a region that doesn't start at the top doesn't fill the scrollback
  }
  {  // the alternate screen, as vi and less use it
    term::Screen s(10, 3);
    s.feed("shell$ \x1b[?1049h\x1b[2J\x1b[Hvi here\x1b[?1049l");
    EQ(s.text(0), "shell$");
    EQ(s.cursor_x(), 7);
  }
  {  // line drawing, character sets, wide letters
    term::Screen s(10, 3);
    s.feed("\x1b(0lqk\x1b(B \xE4\xB8\xADx");
    EQ(s.text(0), "┌─┐ 中x");
    EQ(s.cursor_x(), 7);
    s.reset();
    s.charset = term::Charset::Cp437;
    s.feed("\xC9\xCD\xBB");
    EQ(s.text(0), "╔═╗");
    s.reset();
    s.charset = term::Charset::Latin1;
    s.feed("Gr\xFC\xDF");
    EQ(s.text(0), "Grüß");
  }
  {  // noise from a wrong speed must not make the terminal deaf
    term::Screen s(20, 3);
    std::string noise;
    for (int i = 0; i < 4000; ++i) noise += static_cast<char>(i * 37 % 251);
    s.feed(noise + "\x1bPjunk\r\n\x1b[m\r\nlogin:");
    CHECK(s.text(s.cursor_y()).find("login:") != std::string::npos);
  }
  {  // random bytes at random sizes: stays inside
    unsigned r = 1;
    term::Screen s(30, 9);
    std::vector<uint16_t> px(320 * 170);
    for (int i = 0; i < 4000; ++i) {
      std::string b;
      for (int k = 0; k < 60; ++k) {
        r = r * 1103515245u + 12345u;
        const unsigned v = r >> 16;
        b += v % 5 == 0 ? std::string("\x1b[") + std::to_string(v % 97) + ";" + std::to_string(v % 41) + "ABCDEFGHJKLMPSTXZ@`bdfghilmnrsu"[v % 31] : std::string(1, static_cast<char>(v));
      }
      s.feed(b);
      if (i % 9 == 0) s.resize(2 + static_cast<int>(r >> 20) % 80, 2 + static_cast<int>(r >> 12) % 30);
      if (i % 50 == 0) {
        term::View v{i / 50 % 5, s.first_live() - 3, 0, {}, true, true, s.first_live(), 3, true, s.oldest(), 1};
        term::render(s, v, term::kSchemes[i % 5], px.data(), 320, 170);
        for (int64_t id = s.oldest(); id < s.first_live() + s.rows(); id = term::line_after(s, id)) {  // every cell once, in order
          const auto p = term::fold(s, id, 1 + i % 60, -1);
          int at = 0;
          for (const auto& q : p) {
            CHECK(q.x0 >= at && q.x1 > q.x0 && q.indent + q.x1 - q.x0 <= std::max(1 + i % 60, 1));
            for (; at < q.x0; ++at) EQ(s.text(id + at / s.cols(), at % s.cols(), id + at / s.cols(), at % s.cols()), "");
            at = q.x1;
          }
          const int64_t last = term::line_after(s, id) - 1;
          EQ(term::line_start(s, last), id);
          CHECK(at >= (last - id) * s.cols() + std::min(s.cols(), term::line_length(s.line(last))));
          v.rows.insert(v.rows.end(), p.begin(), p.end());
        }
        term::render(s, v, term::kSchemes[i % 5], px.data(), 320, 170);
      }
    }
    CHECK(s.cursor_x() < s.cols() && s.cursor_y() < s.rows());
  }
  for (const auto& f : term::kFonts)
    for (uint32_t c = 33; c < 127; ++c) CHECK(term::glyph(f, c) != nullptr);
}

static void test_telnet() {
  net::Telnet t("vt100", 53, 17);
  std::string reply;
  const auto b = [](std::initializer_list<int> v) {
    std::string s;
    for (int x : v) s += static_cast<char>(x);
    return s;
  };
  EQ(t.decode(b({255, 251, 1, 255, 251, 3, 255, 253, 24, 255, 253, 31}) + "login: ", reply), "login: ");
  EQ(reply, b({255, 253, 1, 255, 253, 3, 255, 251, 24, 255, 251, 31, 255, 250, 31, 0, 53, 0, 17, 255, 240}));
  CHECK(t.echo());
  reply.clear();
  t.decode(b({255, 251, 1, 255, 253, 31}), reply);  // asked again: no answer, else both go on for ever
  EQ(reply, "");
  t.decode(b({255, 250, 24, 1, 255, 240}), reply);
  EQ(reply, b({255, 250, 24, 0}) + "vt100" + b({255, 240}));
  reply.clear();
  t.decode(b({255, 253, 39, 255, 251, 200}), reply);  // unknown ones are refused
  EQ(reply, b({255, 252, 39, 255, 254, 200}));
  EQ(t.decode(b({'a', 255, 255, 'b', '\r', 0, 'c'}), reply), b({'a', 255, 'b', '\r', 'c'}));
  EQ(t.encode(b({255, '\r'})), b({255, 255, '\r', 0}));
  EQ(t.encode("x\r\n"), "x\r\n");
  EQ(t.resize(255, 24), b({255, 250, 31, 0, 255, 255, 0, 24, 255, 240}));
}

static void test_store(const std::string& dir) {
  std::string f, s;
  CHECK(parse_tunnel("L 8080 localhost:80", f, s) && f == "-L" && s == "8080:localhost:80");
  CHECK(parse_tunnel("d 1080", f, s) && f == "-D" && s == "1080");
  CHECK(parse_tunnel("R 0.0.0.0:9000 [::1]:22", f, s) && s == "0.0.0.0:9000:[::1]:22");
  for (const char* bad : {"", "L", "L 80", "L 80 host", "L x host:80", "X 80 host:80", "L 80 -oProxyCommand=x:80", "L 99999 a:80", "D 1080 a:1", "L 80 a:80 b"}) CHECK(!parse_tunnel(bad, f, s));

  Profile p;
  for (const char* bad : {"", "-oProxyCommand=touch", "a b", "a;b", "$(x)"}) CHECK((p.host = bad, !check(p).empty()));
  p.host = "10.0.0.1";
  EQ(check(p), "");
  p.user = "-v";
  CHECK(!check(p).empty());
  p.user = "DOMAIN\\op";
  EQ(check(p), "");

  p.name = "Säule";
  p.kind = Kind::Serial;
  p.baud = 74880;
  p.parity = 'e';
  p.tunnels = {"D 1080"};
  EQ(to_json(from_json(to_json(p))), to_json(p));
  EQ(p.target(), "USB adapter, 74880 8E1");
  CHECK(from_json("[1]").host.empty());
  CHECK(from_json("{\"font\":99,\"baud\":-5,\"parity\":\"xx\",\"port\":\"22\"}").font == term::kFontCount - 1);

  Store a, b2;
  a.load(dir + "/sessions.json");
  a.sessions = {p};
  EQ(a.save(), "");
  struct stat st{};
  stat((dir + "/sessions.json").c_str(), &st);
  EQ(st.st_mode & 0777, 0600);
  b2.load(dir + "/sessions.json");
  EQ(b2.sessions.size(), 1u);
  write_file(dir + "/broken.json", "{oops");
  Store c;
  c.load(dir + "/broken.json");
  CHECK(std::filesystem::exists(dir + "/broken.json.damaged"));
}

static void test_putty() {
  const std::string root = "[HKEY_CURRENT_USER\\Software\\SimonTatham\\PuTTY\\Sessions";
  const std::string reg = "Windows Registry Editor Version 5.00\r\n\r\n" + root + "]\r\n\r\n" + root + "\\Default%20Settings]\r\n\"HostName\"=\"\"\r\n\r\n" + root +
      "\\Core%20switch]\r\n\"HostName\"=\"admin@10.1.1.2\"\r\n\"Protocol\"=\"ssh\"\r\n\"PortNumber\"=dword:00000016\r\n\"PingInterval\"=dword:00000001\r\n\"PublicKeyFile\"=\"C:\\\\keys\\\\a.ppk\"\r\n"
      "\"PortForwardings\"=\"L8080=localhost:80,4D1080,R9000=10.0.0.5:22\"\r\n\r\n" + root +
      "\\COM3]\r\n\"Protocol\"=\"serial\"\r\n\"SerialSpeed\"=dword:0001c200\r\n\"SerialParity\"=dword:00000002\r\n\"SerialDataBits\"=dword:00000007\r\n\"SerialStopHalfbits\"=dword:00000004\r\n\"SerialFlowControl\"=dword:00000000\r\n\r\n" + root +
      "\\old]\r\n\"HostName\"=\"plc\"\r\n\"Protocol\"=\"telnet\"\r\n\"PortNumber\"=dword:00000017\r\n\"BackspaceIsDelete\"=dword:00000000\r\n\"LocalEcho\"=dword:00000000\r\n\r\n" + root + "\\vax]\r\n\"HostName\"=\"v\"\r\n\"Protocol\"=\"rlogin\"\r\n";
  std::string wide = "\xFF\xFE";
  for (char c : reg) wide += c, wide += '\0';
  for (const std::string& file : {reg, wide}) {
    std::vector<std::string> notes;
    const auto v = import_putty(file, notes);
    EQ(v.size(), 3u);
    if (v.size() != 3) return;
    EQ(v[0].name, "Core switch");
    EQ(v[0].target(), "admin@10.1.1.2");
    EQ(v[0].keepalive, 60);
    EQ(v[0].tunnels.size(), 3u);
    EQ(v[0].tunnels[0], "L 8080 localhost:80");
    EQ(v[1].line_settings(), "115200 7E2");
    CHECK(v[2].kind == Kind::Telnet && v[2].backspace_h && v[2].echo == 1);
    EQ(notes.size(), 2u);  // the .ppk key, rlogin
  }
}

// ---------- live sessions ----------

static bool until(Session& s, const std::function<bool()>& done, int ms = 8000) {
  for (int i = 0; i < ms / 10; ++i) {
    s.pump();
    if (done()) return true;
    usleep(10000);
  }
  return false;
}
static std::string all(const Session& s) { return s.screen.text(s.screen.oldest(), 0, s.screen.first_live() + s.screen.rows(), 999); }
static bool sees(Session& s, const std::string& what, int ms = 8000) {
  const bool ok = until(s, [&] { return all(s).find(what) != std::string::npos; }, ms);
  if (!ok) std::printf("--- waited for \"%s\", the screen says:\n%s\n--- error: %s\n", what.c_str(), all(s).c_str(), s.error().c_str());
  return ok;
}
static void line(Session& s, const std::string& t) {
  for (char c : t) s.type(static_cast<unsigned char>(c));
  s.key(TermKey::Enter);
}
static const char* env(const char* n) { return std::getenv(n) ? std::getenv(n) : ""; }

static void test_ssh(const std::string& dir) {
  if (!*env("T_SSH_PORT")) return (void)std::printf("skipped: ssh\n");
  Profile p;
  p.host = "127.0.0.1";
  p.port = std::atoi(env("T_SSH_PORT"));
  p.key = env("T_KEY");
  const std::string known = net::ssh_dir() + "/known_hosts";
  {
    Session s(p, 80, 24);  // no user name: asks
    CHECK(sees(s, "login as:"));
    line(s, env("T_USER"));
    CHECK(sees(s, "authenticity of host"));
    CHECK(sees(s, "continue connecting"));
    line(s, "yes");
    CHECK(sees(s, "ready$"));
    s.start_log(dir + "/logs", 1);
    line(s, "stty size; echo $TERM; printf '\\033[32mgr%sn\\033[0m\\n' ee; tput cols");
    CHECK(sees(s, "24 80"));
    CHECK(sees(s, "xterm-256color"));
    CHECK(sees(s, "green"));
    s.resize(53, 17);
    line(s, "stty size");
    CHECK(sees(s, "17 53"));
    std::string log;
    read_file(s.log_path(), log);
    CHECK(log.find("green") != std::string::npos && log.find('\x1b') == std::string::npos);
    s.paste("echo one\necho two\n");
    until(s, [] { return false; }, 200);
    CHECK(all(s).find("\none\r") == std::string::npos);  // the shell takes it as one paste, and waits
    s.key(TermKey::Enter);
    CHECK(sees(s, "\ntwo"));
    line(s, "sleep 30");
    usleep(200000);
    s.type(3);  // Ctrl+C
    line(s, "echo back$((1+1))");
    CHECK(sees(s, "back2"));
    line(s, "exit 3");
    CHECK(until(s, [&] { return s.closed(); }));
    EQ(s.error(), "ssh ended with code 3");
  }
  p.user = env("T_USER");
  {  // a tunnel, and a command instead of a shell
    Profile t = p;
    t.tunnels = {"L " + std::string(env("T_FREE_PORT")) + " 127.0.0.1:" + env("T_RAW_PORT")};
    t.command = "echo started; cat";
    Session s(t, 80, 24);
    CHECK(sees(s, "started"));
    Profile r;
    r.kind = Kind::Raw;
    r.host = "localhost";
    r.port = std::atoi(env("T_FREE_PORT"));
    Session raw(r, 80, 24);
    CHECK(sees(raw, "RAW HELLO"));
  }
  {  // the host answers with another key
    std::string text;
    read_file(known, text);
    write_file(known, "[127.0.0.1]:" + std::to_string(p.port) + " " + env("T_WRONG_KEY") + "\n");
    Session s(p, 80, 24);
    CHECK(until(s, [&] { return s.closed(); }));
    CHECK(s.hint() == Session::Hint::HostKeyChanged);
    EQ(s.known_host(), "[127.0.0.1]:" + std::to_string(p.port));
    std::string out;
    EQ(run({"ssh-keygen", "-R", s.known_host(), "-f", known}, out), 0);
    s.reconnect();
    CHECK(sees(s, "continue connecting"));
    s.close();
    CHECK(s.closed());
    write_file(known, text);
  }
  {  // an old device: refused, then allowed
    Profile o = p;
    o.port = std::atoi(env("T_OLD_PORT"));
    Session s(o, 80, 24);
    CHECK(until(s, [&] { return s.closed(); }));
    CHECK(s.hint() == Session::Hint::OldDevice);
    s.profile.old_devices = true;
    s.reconnect();
    CHECK(sees(s, "continue connecting"));
    line(s, "yes");
    CHECK(sees(s, "ready$"));
  }
  {
    Profile n = p;
    n.port = 1;
    Session s(n, 80, 24);
    CHECK(until(s, [&] { return s.closed(); }));
    CHECK(sees(s, "Connection refused"));
  }
}

static void test_tcp() {
  if (*env("T_TELNET_PORT")) {
    Profile p;
    p.kind = Kind::Telnet;
    p.host = "localhost";
    p.port = std::atoi(env("T_TELNET_PORT"));
    p.term = "vt100";
    Session s(p, 64, 21);
    CHECK(sees(s, "ready$"));
    line(s, "stty size; echo $TERM");
    CHECK(sees(s, "21 64"));
    CHECK(sees(s, "vt100"));
    line(s, "echo once");
    CHECK(sees(s, "\nonce"));
    CHECK(all(s).find("eecchhoo") == std::string::npos);  // no double echo
    line(s, "exit");
    CHECK(until(s, [&] { return s.closed(); }));
    EQ(s.error(), "");
  } else {
    std::printf("skipped: telnet\n");
  }
  if (*env("T_RAW_PORT")) {
    Profile p;
    p.kind = Kind::Raw;
    p.host = "localhost";
    p.port = std::atoi(env("T_RAW_PORT"));
    Session s(p, 64, 21);
    CHECK(sees(s, "RAW HELLO"));
    for (char c : std::string("statuz")) s.type(static_cast<unsigned char>(c));
    s.key(TermKey::Backspace);
    line(s, "s");
    CHECK(sees(s, "got [status\\r\\n]"));
    CHECK(all(s).find("\nstatus") != std::string::npos);  // our own echo
  }
  Profile p;
  p.kind = Kind::Raw;
  p.host = "localhost";
  p.port = 1;
  Session s(p, 64, 21);
  CHECK(until(s, [&] { return s.closed(); }));
  EQ(s.error(), "localhost port 1 refused the connection");
}

// tests/serial_device.py: a switch at 19200 baud. It garbles everything when the port has another speed.
static void test_serial(const std::string& dir) {
  const std::string port = dir + "/ttyUSB0";
  if (!std::filesystem::exists(port)) return (void)std::printf("skipped: serial\n");
  setenv("ZUTTY_PORTS", (port + "=CP210x adapter").c_str(), 1);
  Profile p;
  p.kind = Kind::Serial;
  p.baud = 19200;
  {
    Session s(p, 53, 17);
    CHECK(until(s, [&] { return s.open(); }));
    s.key(TermKey::Enter);
    CHECK(sees(s, "switch>"));
    line(s, "show version");
    CHECK(sees(s, "Demo switch 1.0"));
    CHECK(s.serial()->path() == port);
    // Pull the cable, plug it in again.
    line(s, "unplug");
    CHECK(sees(s, "unplugged"));
    CHECK(sees(s, "Connected again"));
    s.key(TermKey::Enter);
    line(s, "again");
    CHECK(sees(s, "unknown: again"));
  }
  usleep(300000);
  {
    p.baud = 9600;
    Session s(p, 53, 17);
    CHECK(until(s, [&] { return s.open(); }));
    s.key(TermKey::Enter);
    until(s, [] { return false; }, 400);
    CHECK(all(s).find("switch>") == std::string::npos);
    s.serial()->find_speed();
    CHECK(sees(s, "It is 19200", 15000));
    EQ(s.serial()->baud(), 19200u);
    line(s, "show version");
    CHECK(sees(s, "Demo switch 1.0"));
  }
  p.device = "/dev/ttyUSB77";
  Session s(p, 53, 17);
  CHECK(until(s, [&] { return s.closed(); }));
  EQ(s.error(), "/dev/ttyUSB77 isn't there");
}

int main() {
  char t[] = "/tmp/zutty-test-XXXXXX";
  const std::string dir = *env("T_DIR") ? env("T_DIR") : mkdtemp(t);
  const std::string only = env("T_ONLY");
  const auto want = [&](const char* n) { return only.empty() || only == n; };
  if (want("unit")) test_terminal(), test_telnet(), test_store(dir), test_putty();
  if (want("ssh")) test_ssh(dir);
  if (want("tcp")) test_tcp();
  if (want("serial")) test_serial(dir);
  usleep(300000);
  std::printf("%s: %d checks, %d failed\n", only.empty() ? "all" : only.c_str(), g_checks, g_failed);
  return g_failed ? 1 : 0;
}
