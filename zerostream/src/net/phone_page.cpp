#include "net/phone_page.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <nlohmann/json.hpp>

#include "core/log.h"

namespace zerostream::net {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kPort = 8639;
constexpr size_t kMaxConnections = 16;  // browsers open a few ahead of time
constexpr size_t kMaxRequest = 8 * 1024;
constexpr size_t kMaxText = 1000;

const char* const kHtml = R"html(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ZeroStream</title><style>
body{margin:0;background:#0b0f1e;color:#eef2ff;font:17px/1.45 system-ui,sans-serif}
main{max-width:520px;margin:0 auto;padding:28px 20px}
h1{font-size:24px;margin:0 0 6px}p{color:#a9b4d3;margin:0 0 18px}
label{display:block;margin-bottom:6px}
input,button{box-sizing:border-box;width:100%;font:inherit;border-radius:10px;padding:14px;border:1px solid #33406b}
input{background:#151b33;color:#eef2ff}button{margin-top:12px;border:0;background:#4cc9f0;color:#06101c;font-weight:600}
button:disabled{opacity:.5}#m{min-height:26px;margin:16px 0;color:#4cc9f0}#m.bad{color:#ff8f8f}
h2{font-size:17px;margin:22px 0 6px}ul{margin:0;padding-left:20px;color:#a9b4d3;overflow-wrap:anywhere}
</style></head><body><main>
<h1>Add a repository</h1><p>It is added to ZeroStream on your Cardputer Zero.</p>
<form id="f"><label for="a">Address or short code</label>
<input id="a" autocomplete="off" autocapitalize="none" autocorrect="off" spellcheck="false" inputmode="url" maxlength="1000" placeholder="https://.../repo.json">
<button id="b">Add</button></form><div id="m" role="status"></div>
<div id="l" hidden><h2>On the Zero</h2><ul id="u"></ul></div>
</main><script>
var base=location.pathname.replace(/\/$/,''),waiting=false,$=function(i){return document.getElementById(i)};
function say(t,bad){$('m').textContent=t;$('m').className=bad?'bad':''}
function gone(){waiting=false;$('b').disabled=false;say('The Zero does not answer. Open "Add from a phone" there again and scan the new code.',true)}
function look(){fetch(base+'/state',{cache:'no-store'}).then(function(r){if(!r.ok)throw 0;return r.json()}).then(function(s){
$('u').textContent='';s.added.forEach(function(n){var e=document.createElement('li');e.textContent=n;$('u').appendChild(e)});$('l').hidden=!s.added.length;
if(!waiting)return;if(s.busy){setTimeout(look,700);return}
waiting=false;$('b').disabled=false;say(s.message,s.failed);if(!s.failed)$('a').value=''}).catch(gone)}
$('f').onsubmit=function(e){e.preventDefault();var t=$('a').value.trim();if(!t||waiting)return;waiting=true;$('b').disabled=true;say('Looking at the repository...');
fetch(base+'/add',{method:'POST',body:t}).then(function(r){if(!r.ok)throw 0;look()}).catch(gone)};look();
</script></body></html>
)html";

std::string respond(int status, const char* type, const std::string& body) {
  const char* text = status == 200 ? "OK" : status == 404 ? "Not Found" : status == 409 ? "Conflict" : "Bad Request";
  return "HTTP/1.1 " + std::to_string(status) + " " + text + "\r\nContent-Type: " + type +
         "; charset=utf-8\r\nContent-Length: " + std::to_string(body.size()) +
         "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
         "X-Frame-Options: DENY\r\nConnection: close\r\n\r\n" + body;
}

std::string random_code() {
  static const char kLetters[] = "abcdefghjkmnpqrstuvwxyz23456789+";  // 32, the last one is skipped
  std::string code;
  while (code.size() < 6) {
    unsigned char b = 0;
    if (getrandom(&b, 1, 0) != 1) return {};
    if ((b & 31) != 31) code += kLetters[b & 31];
  }
  return code;
}

// The value of Content-Length in the header; 0 without one, -1 for nonsense.
long content_length(const std::string& head) {
  std::string low = head;
  for (char& c : low) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
  size_t at = low.find("\r\ncontent-length:");
  if (at == std::string::npos) return 0;
  at += std::strlen("\r\ncontent-length:");
  while (at < low.size() && low[at] == ' ') ++at;
  char* end = nullptr;
  const long n = std::strtol(low.c_str() + at, &end, 10);
  return end == low.c_str() + at || n < 0 ? -1 : n;
}

}  // namespace

struct PhonePage::Connection {
  int fd;
  Clock::time_point until;
  std::string data;
};

bool PhonePage::start(std::string& error) {
  stop();
  const char* fixed = std::getenv("ZEROSTREAM_PHONE_CODE");  // tests
  code_ = fixed && *fixed ? fixed : random_code();
  listen_ = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (code_.empty() || listen_ < 0) {
    error = "Cannot open the page for the phone";
    stop();
    return false;
  }
  const int one = 1;
  setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  a.sin_port = htons(kPort);
  bool ok = bind(listen_, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0;
  if (!ok) {
    a.sin_port = 0;  // taken: any free one
    ok = bind(listen_, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0;
  }
  socklen_t len = sizeof a;
  if (!ok || listen(listen_, 8) != 0 || getsockname(listen_, reinterpret_cast<sockaddr*>(&a), &len) != 0) {
    error = std::string("Cannot open the page for the phone: ") + std::strerror(errno);
    stop();
    return false;
  }
  port_ = ntohs(a.sin_port);
  quit_ = false;
  thread_ = std::thread(&PhonePage::run, this);
  log::info("phone page: open on port %d", port_);
  return true;
}

void PhonePage::stop() {
  quit_ = true;
  if (thread_.joinable()) thread_.join();
  if (listen_ >= 0) close(listen_);
  listen_ = -1;
  port_ = 0;
}

void PhonePage::set_state(State s) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!sent_.empty()) s.busy = true;  // a new address is waiting already
  state_ = std::move(s);
}

bool PhonePage::take(std::string& text) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (sent_.empty()) return false;
  text = std::move(sent_);
  sent_.clear();
  return true;
}

std::string PhonePage::answer(const std::string& method, const std::string& path, const std::string& body) {
  const std::string base = "/" + code_;
  if (method == "GET" && (path == base || path == base + "/")) return respond(200, "text/html", kHtml);
  if (method == "GET" && path == base + "/state") {
    std::lock_guard<std::mutex> lock(mutex_);
    const nlohmann::json j = {{"busy", state_.busy}, {"failed", state_.failed}, {"message", state_.message}, {"added", state_.added}};
    return respond(200, "application/json", j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
  }
  if (method == "POST" && path == base + "/add") {
    const size_t from = body.find_first_not_of(" \t\r\n"), to = body.find_last_not_of(" \t\r\n");
    if (from == std::string::npos || to - from >= kMaxText) return respond(400, "text/plain", "No address");
    const std::string text = body.substr(from, to - from + 1);
    for (const unsigned char c : text) if (c < 0x20 || c == 0x7F) return respond(400, "text/plain", "One line only");
    std::lock_guard<std::mutex> lock(mutex_);
    if (state_.busy) return respond(409, "text/plain", "Busy");
    sent_ = text;
    state_.busy = true;
    return respond(200, "text/plain", "ok");
  }
  return respond(404, "text/plain", "Scan the code on the Zero again");
}

void PhonePage::run() {
  std::vector<Connection> open;
  // True: finished with it.
  auto serve = [this](Connection& c) {
    char buf[4096];
    const ssize_t n = recv(c.fd, buf, sizeof buf, 0);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return false;
    if (n <= 0) return true;
    c.data.append(buf, static_cast<size_t>(n));
    std::string out;
    const size_t head = c.data.find("\r\n\r\n");
    if (head == std::string::npos) {
      if (c.data.size() <= kMaxRequest) return false;
      out = respond(400, "text/plain", "Too long");
    } else {
      const long want = content_length(c.data.substr(0, head));
      const size_t have = c.data.size() - head - 4;
      if (want < 0 || want > static_cast<long>(kMaxRequest)) {
        out = respond(400, "text/plain", "Too long");
      } else if (have < static_cast<size_t>(want)) {
        return false;
      } else {
        const std::string line = c.data.substr(0, c.data.find("\r\n"));
        const size_t a = line.find(' '), b = line.rfind(' ');
        if (a == std::string::npos || b <= a) {
          out = respond(400, "text/plain", "Not a request");
        } else {
          std::string path = line.substr(a + 1, b - a - 1);
          path = path.substr(0, path.find('?'));
          out = answer(line.substr(0, a), path, c.data.substr(head + 4, static_cast<size_t>(want)));
        }
      }
    }
    // Small enough for the socket's own buffer, so this does not wait for a slow phone.
    (void)!send(c.fd, out.data(), out.size(), MSG_NOSIGNAL);
    shutdown(c.fd, SHUT_WR);
    return true;
  };
  while (!quit_) {
    std::vector<pollfd> p{{listen_, POLLIN, 0}};
    for (const auto& c : open) p.push_back({c.fd, POLLIN, 0});
    if (poll(p.data(), p.size(), 200) < 0 && errno != EINTR) break;
    const auto now = Clock::now();
    for (size_t i = open.size(); i-- > 0;) {
      if ((p[i + 1].revents && serve(open[i])) || now > open[i].until) {
        close(open[i].fd);
        open.erase(open.begin() + static_cast<long>(i));
      }
    }
    if (p[0].revents & POLLIN) {
      const int fd = accept4(listen_, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
      if (fd >= 0 && open.size() >= kMaxConnections) {  // the oldest makes room
        close(open.front().fd);
        open.erase(open.begin());
      }
      if (fd >= 0) open.push_back({fd, now + std::chrono::seconds(10), {}});
    }
  }
  for (const auto& c : open) close(c.fd);
}

std::string local_address() {
  ifaddrs* all = nullptr;
  if (getifaddrs(&all) != 0) return {};
  std::string best;
  int best_rank = 0;
  for (const ifaddrs* i = all; i; i = i->ifa_next) {
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK)) continue;
    const std::string name = i->ifa_name;
    const int rank = name.rfind("wl", 0) == 0 ? 3 : name.rfind("e", 0) == 0 ? 2 : 1;  // Wi-Fi, a cable, the rest
    char text[INET_ADDRSTRLEN] = "";
    const auto* a = reinterpret_cast<const sockaddr_in*>(i->ifa_addr);
    if (rank > best_rank && inet_ntop(AF_INET, &a->sin_addr, text, sizeof text)) {
      best = text;
      best_rank = rank;
    }
  }
  freeifaddrs(all);
  return best;
}

}  // namespace zerostream::net
