#include "box/messages.h"

#include <dirent.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <ctime>
#include <vector>

#include "net/sock.h"

namespace sitebox {
using namespace net;
namespace {
constexpr size_t kKeep = 1000, kMaxText = 2000;
constexpr uint64_t kFileMax = 10ull << 20, kAllMax = 100ull << 20;

std::string word(const std::string& s, size_t& at) {
  while (at < s.size() && s[at] == ' ') ++at;
  const size_t end = std::min(s.find(' ', at), s.size());
  const std::string w = s.substr(at, end - at);
  at = end;
  return w;
}
}  // namespace

const char* severity_word(int s) {
  static const char* const k[] = {"Emergency", "Alert", "Critical", "Error", "Warning", "Notice", "Info", "Debug"};
  return k[s & 7];
}

Message parse_syslog(const std::string& packet) {
  Message m;
  std::string s;
  for (const char c : packet.substr(0, 8192)) s += static_cast<unsigned char>(c) < 32 || c == 127 ? ' ' : c;
  while (!s.empty() && s.back() == ' ') s.pop_back();
  size_t at = 0;
  const size_t close = s.find('>');
  if (!s.empty() && s[0] == '<' && close != std::string::npos && close >= 2 && close <= 4 && std::all_of(s.begin() + 1, s.begin() + static_cast<long>(close), [](char c) { return c >= '0' && c <= '9'; })) {
    const int pri = std::atoi(s.c_str() + 1);
    if (pri < 192) m.severity = pri & 7, m.facility = pri >> 3;
    at = close + 1;
  }
  if (s.compare(at, 2, "1 ") == 0) {  // RFC 5424: time host app process id data text
    at += 2;
    word(s, at);
    m.host = word(s, at), m.app = word(s, at);
    word(s, at), word(s, at);
    while (at < s.size() && s[at] == ' ') ++at;
    if (at < s.size() && s[at] == '-') ++at;
    else while (at < s.size() && s[at] == '[') {
      bool quoted = false;
      for (++at; at < s.size() && (quoted || s[at] != ']'); ++at) {
        if (s[at] == '\\' && at + 1 < s.size()) ++at;
        else if (s[at] == '"') quoted = !quoted;
      }
      if (at < s.size()) ++at;
    }
    if (m.host == "-") m.host.clear();
    if (m.app == "-") m.app.clear();
    while (at < s.size() && s[at] == ' ') ++at;
    if (s.compare(at, 3, "\xEF\xBB\xBF") == 0) at += 3;
  } else {
    // RFC 3164: "Dec 28 09:15:00 host app[12]: text". Many devices leave parts of it out.
    static const char kMonths[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const std::string month = s.substr(std::min(at, s.size()), 3);
    const size_t found = month.size() == 3 ? std::string(kMonths).find(month) : std::string::npos;
    if (found != std::string::npos && found % 3 == 0 && s.size() > at + 15 && s[at + 3] == ' ' && s[at + 9] == ':' && s[at + 12] == ':') {
      at += 15;
      const size_t before = at;
      const std::string host = word(s, at);
      if (host.empty() || host.back() == ':' || host.find('[') != std::string::npos) at = before;
      else m.host = host;
    }
    while (at < s.size() && s[at] == ' ') ++at;
    size_t end = at;
    while (end < s.size() && end - at < 48 && (std::isalnum(static_cast<unsigned char>(s[end])) || std::string("_-./").find(s[end]) != std::string::npos)) ++end;
    if (end > at && end < s.size() && (s[end] == ':' || s[end] == '[')) {
      const size_t colon = s[end] == ':' ? end : s.find("]:", end) == std::string::npos ? std::string::npos : s.find("]:", end) + 1;
      if (colon != std::string::npos && colon - at < 70 && (colon + 1 == s.size() || s[colon + 1] == ' ')) {
        m.app = s.substr(at, end - at), at = colon + 1;
        while (at < s.size() && s[at] == ' ') ++at;
      }
    }
  }
  m.text = s.substr(std::min(at, s.size()), kMaxText);
  m.host = m.host.substr(0, 60), m.app = m.app.substr(0, 48);
  return m;
}

Messages::Messages(Loop& loop, const Env& env, std::string dir) : loop_(loop), env_(env), dir_(std::move(dir)) {
  if (!dir_.empty()) mkdir(dir_.c_str(), 0755);
}
Messages::~Messages() {
  stop();
}

bool Messages::start(const std::string& iface, std::string& error) {
  if (udp_ && tcp_ && iface == iface_) return true;
  stop();
  const int u = open_udp(iface, 0, 514, error);
  if (u < 0) return false;
  const int big = 1 << 20;
  setsockopt(u, SOL_SOCKET, SO_RCVBUF, &big, sizeof(big));  // a switch that starts sends a lot at once
  iface_ = iface;
  udp_ = loop_.add(u, EPOLLIN, [this](uint32_t) {
    Packet p;
    for (int i = 0; i < 200 && receive(loop_.fd(udp_), p); ++i) add(p.from, p.data);
  });
  const int t = open_tcp_listener(iface, 0, 514, error);
  if (t < 0) {
    stop();
    return false;
  }
  tcp_ = loop_.add(t, EPOLLIN, [this](uint32_t) {
    sockaddr_in a{};
    socklen_t n = sizeof(a);
    const int fd = accept4(loop_.fd(tcp_), reinterpret_cast<sockaddr*>(&a), &n, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) return;
    if (clients_.size() >= 64) {
      close(fd);
      return;
    }
    const int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
    const uint64_t id = next_client_++;
    const uint64_t io = loop_.add(fd, EPOLLIN, [this, id](uint32_t) { on_client(id); });
    if (io) clients_[id] = {io, ntohl(a.sin_addr.s_addr), ""};
  });
  return udp_ && tcp_;
}

void Messages::stop() {
  for (const auto& [id, c] : clients_) loop_.remove(c.io);
  clients_.clear();
  if (udp_) loop_.remove(udp_), udp_ = 0;
  if (tcp_) loop_.remove(tcp_), tcp_ = 0;
  if (file_) std::fclose(file_), file_ = nullptr;
}

// Over TCP a message ends with a new line, or its length comes first ("52 <134>..."), RFC 6587.
void Messages::on_client(uint64_t id) {
  Client& c = clients_[id];
  char buf[16384];
  const ssize_t n = recv(loop_.fd(c.io), buf, sizeof(buf), 0);
  if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
  if (n > 0) c.in.append(buf, static_cast<size_t>(n));
  while (!c.in.empty()) {
    size_t digits = 0;
    while (digits < c.in.size() && digits < 6 && c.in[digits] >= '0' && c.in[digits] <= '9') ++digits;
    if (digits && digits < c.in.size() && c.in[digits] == ' ') {
      const size_t len = std::strtoul(c.in.c_str(), nullptr, 10);
      if (c.in.size() < digits + 1 + len) break;
      add(c.ip, c.in.substr(digits + 1, len));
      c.in.erase(0, digits + 1 + len);
      continue;
    }
    const size_t end = c.in.find_first_of(std::string("\n\0", 2));
    if (end == std::string::npos) break;
    if (end) add(c.ip, c.in.substr(0, end));
    c.in.erase(0, end + 1);
  }
  if (n <= 0 || c.in.size() > 1000000) {
    if (!c.in.empty() && c.in.size() < 9000) add(c.ip, c.in);
    loop_.remove(c.io);
    clients_.erase(id);
  }
}

void Messages::add(uint32_t from, const std::string& packet) {
  Message m = parse_syslog(packet);
  if (m.text.empty() && m.app.empty()) return;
  m.id = next_++, m.from = from, m.time = env_.unix_time();
  if (m.severity <= 4) ++problems_;
  write(m);
  items_.push_back(std::move(m));
  while (items_.size() > kKeep) items_.pop_front();
}

void Messages::write(const Message& m) {
  if (dir_.empty()) return;
  const auto t = static_cast<std::time_t>(m.time);
  std::tm tm{};
  localtime_r(&t, &tm);
  char day[16], when[32];
  std::strftime(day, sizeof(day), "%Y-%m-%d", &tm);
  std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &tm);
  if (file_ && day_ == day && written_ >= kFileMax) std::fclose(file_), file_ = nullptr, ++part_;
  if (!file_ || day_ != day) {
    if (file_) std::fclose(file_), file_ = nullptr;
    if (day_ != day) day_ = day, part_ = 1;
    tidy();
    while (!file_ && !full_ && part_ < 1000) {
      const std::string path = dir_ + "/messages-" + day_ + (part_ > 1 ? "-" + std::to_string(part_) : "") + ".txt";
      file_ = std::fopen(path.c_str(), "ae");
      struct stat s{};
      if (!file_) break;
      written_ = fstat(fileno(file_), &s) == 0 ? static_cast<uint64_t>(s.st_size) : 0;
      if (written_ >= kFileMax) std::fclose(file_), file_ = nullptr, ++part_;
    }
  }
  if (!file_) return;
  const int n = std::fprintf(file_, "%s  %-15s  %-9s  %s%s%s%s%s\n", when, ip_to_text(m.from).c_str(), severity_word(m.severity), m.host.c_str(), m.host.empty() ? "" : "  ",
                             m.app.c_str(), m.app.empty() ? "" : ": ", m.text.c_str());
  if (n > 0) written_ += static_cast<uint64_t>(n);
}

// Old files go when there are more than 100 MB of them. An almost full card gets nothing more.
void Messages::tidy() {
  struct statvfs v{};
  full_ = statvfs(dir_.c_str(), &v) != 0 || static_cast<uint64_t>(v.f_bavail) * v.f_frsize < (100ull << 20);
  std::vector<std::pair<int64_t, std::string>> files;
  uint64_t all = 0;
  if (DIR* d = opendir(dir_.c_str())) {
    while (const dirent* e = readdir(d)) {
      const std::string path = dir_ + "/" + e->d_name;
      struct stat s{};
      if (std::string(e->d_name).rfind("messages-", 0) != 0 || ::stat(path.c_str(), &s) != 0) continue;
      files.push_back({static_cast<int64_t>(s.st_mtime), path});
      all += static_cast<uint64_t>(s.st_size);
    }
    closedir(d);
  }
  std::sort(files.begin(), files.end());
  for (const auto& [time, path] : files) {
    struct stat s{};
    if (all < kAllMax || ::stat(path.c_str(), &s) != 0) break;
    all -= static_cast<uint64_t>(s.st_size);
    unlink(path.c_str());
  }
}

void Messages::tick() {
  if (!file_ || env_.now_ms() - flushed_ < 5000) return;
  flushed_ = env_.now_ms();
  std::fflush(file_);
}

nlohmann::json Messages::after(uint64_t id) const {
  nlohmann::json out = nlohmann::json::array();
  for (const auto& m : items_) {
    if (m.id <= id) continue;
    out.push_back({{"id", m.id}, {"time", m.time}, {"from", ip_to_text(m.from)}, {"severity", m.severity}, {"host", m.host}, {"app", m.app}, {"text", m.text}});
    if (out.size() >= 300) break;
  }
  return out;
}

}  // namespace sitebox
