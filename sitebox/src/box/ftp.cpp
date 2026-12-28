#include "box/ftp.h"

#include <fcntl.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#include "net/ip.h"
#include "net/sock.h"

namespace sitebox {
using namespace net;
namespace {
constexpr size_t kMaxSessions = 16;
constexpr int64_t kIdleMs = 300000, kDataMs = 60000;
constexpr size_t kChunk = 65536;

std::string upper(std::string s) {
  for (char& c : s) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
  return s;
}
}  // namespace

bool Ftp::start(const std::string& iface, std::string& error) {
  if (io_ && iface == iface_) return true;
  stop();
  const int fd = open_tcp_listener(iface, 0, 21, error);
  if (fd < 0) return false;
  iface_ = iface;
  io_ = loop_.add(fd, EPOLLIN, [this](uint32_t) { on_accept(); });
  return io_ != 0;
}

void Ftp::stop() {
  while (!sessions_.empty()) drop(sessions_.begin()->first);
  if (io_) loop_.remove(io_), io_ = 0;
}

void Ftp::on_accept() {
  sockaddr_in a{}, own{};
  socklen_t n = sizeof(a), m = sizeof(own);
  const int fd = accept4(loop_.fd(io_), reinterpret_cast<sockaddr*>(&a), &n, SOCK_NONBLOCK | SOCK_CLOEXEC);
  if (fd < 0) return;
  getsockname(fd, reinterpret_cast<sockaddr*>(&own), &m);
  if (sessions_.size() >= kMaxSessions) {
    static const char kBusy[] = "421 Too many connections\r\n";
    (void)!send(fd, kBusy, sizeof(kBusy) - 1, MSG_NOSIGNAL);
    close(fd);
    return;
  }
  const uint64_t id = next_++;
  Session& s = sessions_[id];
  s.ip = ntohl(a.sin_addr.s_addr), s.local = ntohl(own.sin_addr.s_addr), s.used = env_.now_ms();
  s.control = loop_.add(fd, EPOLLIN, [this, id](uint32_t e) { on_control(id, e); });
  if (!s.control) sessions_.erase(id);
  else say(id, "220 SiteBox");
}

void Ftp::say(uint64_t id, const std::string& text) {
  const auto it = sessions_.find(id);
  if (it == sessions_.end()) return;
  it->second.out += text + "\r\n";
  flush(id);
}

// Never ends the session itself, so callers can go on using it; the event loop does.
void Ftp::flush(uint64_t id) {
  Session& s = sessions_[id];
  while (!s.out.empty()) {
    const ssize_t n = send(loop_.fd(s.control), s.out.data(), s.out.size(), MSG_NOSIGNAL);
    if (n <= 0) {
      if (n < 0 && errno != EAGAIN && errno != EINTR) s.out.clear(), s.closing = true;
      break;
    }
    s.out.erase(0, static_cast<size_t>(n));
  }
  loop_.change(s.control, EPOLLIN | (s.out.empty() && !s.closing ? 0u : static_cast<uint32_t>(EPOLLOUT)));
}

void Ftp::on_control(uint64_t id, uint32_t events) {
  auto it = sessions_.find(id);
  if (it == sessions_.end()) return;
  if (events & EPOLLOUT) flush(id);
  if (it->second.closing && it->second.out.empty()) return drop(id);
  if (!(events & (EPOLLIN | EPOLLHUP | EPOLLERR))) return;
  char buf[2048];
  const ssize_t n = recv(loop_.fd(it->second.control), buf, sizeof(buf), 0);
  if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
  if (n <= 0) return drop(id);
  it->second.used = env_.now_ms();
  it->second.in.append(buf, static_cast<size_t>(n));
  if (it->second.in.size() > 8192) return drop(id);
  size_t end;
  while ((it = sessions_.find(id)) != sessions_.end() && !it->second.closing && (end = it->second.in.find('\n')) != std::string::npos) {
    std::string line = it->second.in.substr(0, end);
    it->second.in.erase(0, end + 1);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    // ABOR may come with telnet signals in front.
    while (!line.empty() && static_cast<unsigned char>(line[0]) >= 0xF0) line.erase(0, 1);
    command(id, line);
  }
}

std::string Ftp::line_of(const Files::Item& i, bool facts) const {
  const auto t = static_cast<std::time_t>(i.time);
  std::tm tm{};
  gmtime_r(&t, &tm);
  char when[32], line[96];
  if (facts) {
    std::strftime(when, sizeof(when), "%Y%m%d%H%M%S", &tm);
    std::snprintf(line, sizeof(line), "type=%s;size=%llu;modify=%s; ", i.folder ? "dir" : "file", static_cast<unsigned long long>(i.size), when);
  } else {
    // As "ls -l" writes it: old files with the year, new ones with the time.
    std::strftime(when, sizeof(when), std::llabs(env_.unix_time() - i.time) > 180 * 86400 ? "%b %e  %Y" : "%b %e %H:%M", &tm);
    std::snprintf(line, sizeof(line), "%s 1 sitebox sitebox %12llu %s ", i.folder ? "drwxr-xr-x" : "-rw-r--r--", static_cast<unsigned long long>(i.size), when);
  }
  return line + i.name + "\r\n";
}

void Ftp::open_passive(uint64_t id, bool extended) {
  Session& s = sessions_[id];
  close_data(s);
  std::string error;
  const int fd = open_tcp_listener(iface_, s.local, 0, error);
  if (fd < 0) return say(id, "425 " + error);
  sockaddr_in a{};
  socklen_t n = sizeof(a);
  getsockname(fd, reinterpret_cast<sockaddr*>(&a), &n);
  const unsigned port = ntohs(a.sin_port);
  s.listener = loop_.add(fd, EPOLLIN, [this, id](uint32_t) {
    Session& t = sessions_[id];
    sockaddr_in from{};
    socklen_t len = sizeof(from);
    const int c = accept4(loop_.fd(t.listener), reinterpret_cast<sockaddr*>(&from), &len, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (c < 0) return;
    if (ntohl(from.sin_addr.s_addr) != t.ip) {  // somebody else takes the chance
      close(c);
      return;
    }
    loop_.remove(t.listener), t.listener = 0;
    attach(id, c);
  });
  if (extended) return say(id, "229 Entering extended passive mode (|||" + std::to_string(port) + "|)");
  std::string h = ip_to_text(s.local);
  std::replace(h.begin(), h.end(), '.', ',');
  say(id, "227 Entering passive mode (" + h + "," + std::to_string(port >> 8) + "," + std::to_string(port & 255) + ")");
}

void Ftp::begin(uint64_t id, Work work) {
  Session& s = sessions_[id];
  s.work = work;
  if (!s.data && !s.listener && s.active_port) {
    std::string error;
    const int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    sockaddr_in own{}, a{};
    own.sin_family = a.sin_family = AF_INET;
    own.sin_addr.s_addr = htonl(s.local), a.sin_addr.s_addr = htonl(s.active_ip), a.sin_port = htons(s.active_port);
    s.active_port = 0;
    if (fd < 0 || setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, iface_.c_str(), static_cast<socklen_t>(iface_.size())) != 0 ||
        bind(fd, reinterpret_cast<const sockaddr*>(&own), sizeof(own)) != 0 ||
        (connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) != 0 && errno != EINPROGRESS)) {
      if (fd >= 0) close(fd);
      return finish(id, "can't connect to the device");
    }
    say(id, "150 Opening the data connection");
    s.connecting = true;
    return attach(id, fd);
  }
  if (!s.data && !s.listener) {
    s.work = Work::None;
    finish(id, "");
    return say(id, "425 Use PASV or PORT first");
  }
  say(id, "150 Here it comes");
  if (s.data) loop_.change(s.data, work == Work::Receive ? EPOLLIN : EPOLLOUT);
}

void Ftp::attach(uint64_t id, int fd) {
  Session& s = sessions_[id];
  // Without work yet, only listen for its end.
  const uint32_t events = s.work == Work::None ? 0u : s.work == Work::Receive && !s.connecting ? static_cast<uint32_t>(EPOLLIN) : static_cast<uint32_t>(EPOLLOUT);
  s.data = loop_.add(fd, events, [this, id](uint32_t e) { on_data(id, e); });
  if (!s.data) finish(id, "out of resources");
}

void Ftp::on_data(uint64_t id, uint32_t events) {
  const auto it = sessions_.find(id);
  if (it == sessions_.end()) return;
  Session& s = it->second;
  const int fd = loop_.fd(s.data);
  s.used = env_.now_ms();
  if (s.work == Work::None) {
    if (events & (EPOLLHUP | EPOLLERR)) loop_.remove(s.data), s.data = 0;
    return;
  }
  if (s.connecting) {
    int e = 0;
    socklen_t n = sizeof(e);
    getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &n);
    if (e) return finish(id, "can't connect to the device");
    s.connecting = false;
    if (s.work == Work::Receive) return loop_.change(s.data, EPOLLIN);
  }
  char buf[kChunk];
  if (s.work == Work::Receive) {
    const ssize_t n = recv(fd, buf, sizeof(buf), 0);
    if (n < 0) {
      if (errno != EAGAIN && errno != EINTR) finish(id, "the connection broke");
      return;
    }
    if (n == 0) return finish(id, "");
    std::string d(buf, static_cast<size_t>(n));
    if (s.text) {
      std::string plain;
      for (const char c : d) {
        if (s.cr && c != '\n') plain += '\r';
        s.cr = c == '\r';
        if (!s.cr) plain += c;
      }
      d = plain;
    }
    if ((s.bytes >> 20) != ((s.bytes + static_cast<uint64_t>(n)) >> 20) && !files_.room_for(0)) return finish(id, "the card is almost full");
    if (write(s.file, d.data(), d.size()) != static_cast<ssize_t>(d.size())) return finish(id, "the card is full");
    s.bytes += static_cast<uint64_t>(n);
    return transfers_.progress(s.transfer, s.bytes);
  }
  if (s.buffer.empty() && !s.eof && s.work == Work::Send) {
    const ssize_t n = read(s.file, buf, s.text ? kChunk / 2 : kChunk);
    if (n < 0) return finish(id, "the file can't be read");
    if (n == 0) s.eof = true;
    else if (!s.text) s.buffer.assign(buf, static_cast<size_t>(n));
    else for (ssize_t i = 0; i < n; ++i) {
      if (buf[i] == '\n' && !s.cr) s.buffer += '\r';
      s.cr = buf[i] == '\r';
      s.buffer += buf[i];
    }
  }
  if (s.buffer.empty()) return finish(id, "");
  const ssize_t n = send(fd, s.buffer.data(), s.buffer.size(), MSG_NOSIGNAL);
  if (n < 0) {
    if (errno != EAGAIN && errno != EINTR) finish(id, "the connection broke");
    return;
  }
  s.buffer.erase(0, static_cast<size_t>(n));
  s.bytes += static_cast<uint64_t>(n);
  if (s.transfer) transfers_.progress(s.transfer, s.bytes);
}

void Ftp::close_data(Session& s) {
  if (s.data) loop_.remove(s.data), s.data = 0;
  if (s.listener) loop_.remove(s.listener), s.listener = 0;
  s.active_port = 0, s.connecting = false;
}

// Ends the transfer and says how it went. Without one it only tidies.
void Ftp::finish(uint64_t id, const std::string& problem) {
  Session& s = sessions_[id];
  std::string error = problem;
  const Work work = s.work;
  close_data(s);
  if (s.file >= 0) {
    if (work == Work::Receive) {
      if (s.cr && s.text) (void)!write(s.file, "\r", 1);
      if (!error.empty()) files_.abort_store(s.file, s.part);
      else files_.finish_store(s.file, s.part, s.path, store_, error);
    } else if (!s.part.empty()) files_.abort_store(s.file, s.part), error = error.empty() ? "no data connection" : error;
    else close(s.file);
  }
  if (s.transfer) transfers_.end(s.transfer, work == Work::None && error.empty() ? "no data connection" : error);
  s.file = -1, s.work = Work::None, s.transfer = 0, s.bytes = 0, s.rest = 0, s.eof = s.cr = false;
  s.buffer.clear(), s.part.clear(), s.path.clear();
  if (work != Work::None) say(id, error.empty() ? "226 Done" : "426 " + error);
}

void Ftp::drop(uint64_t id) {
  const auto it = sessions_.find(id);
  if (it == sessions_.end()) return;
  if (it->second.work != Work::None) finish(id, "the device hung up");
  close_data(it->second);
  loop_.remove(it->second.control);
  sessions_.erase(it);
}

void Ftp::command(uint64_t id, const std::string& line) {
  Session& s = sessions_[id];
  const size_t space = line.find(' ');
  const std::string cmd = upper(line.substr(0, space));
  std::string arg = space == std::string::npos ? "" : line.substr(space + 1);
  std::string path, error;
  const auto is = [&](const char* a) { return cmd == a; };

  if (is("QUIT")) {
    s.closing = true;
    return say(id, "221 Bye");
  }
  if (is("NOOP") || is("ALLO")) return say(id, "200 OK");
  if (is("SYST")) return say(id, "215 UNIX Type: L8");
  if (is("FEAT")) return say(id, "211-Features\r\n EPSV\r\n EPRT\r\n MDTM\r\n MLST type*;size*;modify*;\r\n REST STREAM\r\n SIZE\r\n UTF8\r\n211 End");
  if (is("OPTS")) return say(id, upper(arg).rfind("UTF8", 0) == 0 || upper(arg).rfind("MLST", 0) == 0 ? "200 OK" : "501 Unknown option");
  if (is("AUTH")) return say(id, "502 No encryption here");
  if (is("USER")) {
    s.user = arg, s.signed_in = false;
    return say(id, "331 Password, please");
  }
  if (is("PASS")) {
    if (user_.empty() || (s.user == user_ && arg == password_)) {
      s.signed_in = true;
      return say(id, "230 Welcome");
    }
    if (++s.bad >= 3) s.closing = true;
    return say(id, "530 Wrong name or password");
  }
  if (!s.signed_in) return say(id, "530 Sign in first");

  if (is("PWD") || is("XPWD")) return say(id, "257 \"/" + s.cwd + "\"");
  if (is("TYPE")) {
    const std::string t = upper(arg);
    if (t.rfind("A", 0) == 0) s.text = true;
    else if (t == "I" || t.rfind("L", 0) == 0) s.text = false;
    else return say(id, "504 Unknown type");
    return say(id, "200 OK");
  }
  if (is("MODE")) return say(id, upper(arg) == "S" ? "200 OK" : "504 Only stream mode");
  if (is("STRU")) return say(id, upper(arg) == "F" ? "200 OK" : "504 Only files");
  if (is("REST")) {
    s.rest = std::strtoull(arg.c_str(), nullptr, 10);
    return say(id, "350 Next transfer starts there");
  }
  if (is("ABOR")) {
    if (s.work != Work::None) finish(id, "the device stopped");
    return say(id, "226 Nothing is running");
  }
  if (s.work != Work::None) return say(id, "450 A transfer is running");
  if (is("PASV")) return open_passive(id, false);
  if (is("EPSV")) return upper(arg) == "ALL" ? say(id, "200 OK") : open_passive(id, true);
  if (is("PORT") || is("EPRT")) {
    unsigned v[6] = {}, port = 0;
    uint32_t ip = 0;
    char host[40] = {};
    if (is("PORT") && std::sscanf(arg.c_str(), "%u,%u,%u,%u,%u,%u", v, v + 1, v + 2, v + 3, v + 4, v + 5) == 6 && std::all_of(v, v + 6, [](unsigned x) { return x < 256; }))
      ip = v[0] << 24 | v[1] << 16 | v[2] << 8 | v[3], port = v[4] << 8 | v[5];
    else if (is("EPRT") && std::sscanf(arg.c_str(), "|1|%39[0-9.]|%u|", host, &port) == 2) ip_from_text(host, ip);
    // Only back to the device itself: a server that connects anywhere is a tool for attacks.
    if (ip != s.ip || port < 1024 || port > 65535) return say(id, "501 Only an address of your own, please");
    close_data(s);
    s.active_ip = ip, s.active_port = static_cast<uint16_t>(port);
    return say(id, "200 OK");
  }

  const bool lists = is("LIST") || is("NLST") || is("MLSD");
  if (lists) {
    // "LIST -la name": options are not names.
    while (!arg.empty() && arg[0] == '-') arg = arg.find(' ') == std::string::npos ? "" : arg.substr(arg.find(' ') + 1);
  }
  if (is("CDUP") || is("XCUP")) arg = "..";
  if (!Files::resolve(arg, s.cwd, path)) return say(id, "550 Not in the shared folder");
  Files::Item item;
  if (is("CWD") || is("CDUP") || is("XCUP") || is("XCWD")) {
    if (!files_.stat(path, item) || !item.folder) return say(id, "550 No such folder");
    s.cwd = path;
    return say(id, "250 OK");
  }
  if (lists) {
    std::vector<Files::Item> items;
    if (!files_.list(path, items)) {
      if (is("MLSD") || !files_.stat(path, item)) return say(id, "550 No such folder");
      items = {item};
    }
    s.buffer.clear();
    for (const auto& i : items) s.buffer += is("NLST") ? i.name + "\r\n" : line_of(i, is("MLSD"));
    s.eof = true;
    return begin(id, Work::Text);
  }
  if (is("SIZE") || is("MDTM") || is("MLST")) {
    if (!files_.stat(path, item) || (item.folder && !is("MLST"))) return say(id, "550 No such file");
    if (is("SIZE")) return say(id, "213 " + std::to_string(item.size));
    if (is("MLST")) return say(id, "250-Here\r\n " + line_of(item, true) + "250 End");
    const auto t = static_cast<std::time_t>(item.time);
    std::tm tm{};
    gmtime_r(&t, &tm);
    char when[32];
    std::strftime(when, sizeof(when), "%Y%m%d%H%M%S", &tm);
    return say(id, std::string("213 ") + when);
  }
  if (is("RETR")) {
    uint64_t size = 0;
    const int fd = files_.open_read(path, size, error);
    if (fd < 0) {
      transfers_.end(transfers_.begin("FTP", s.ip, path, false, 0, env_.unix_time()), error);
      return say(id, "550 " + error);
    }
    if (s.rest > size || lseek(fd, static_cast<off_t>(s.rest), SEEK_SET) < 0) {
      close(fd);
      s.rest = 0;
      return say(id, "554 The file is shorter");
    }
    s.file = fd, s.path = path, s.bytes = s.rest;
    s.transfer = transfers_.begin("FTP", s.ip, path, false, size, env_.unix_time());
    return begin(id, Work::Send);
  }
  if (is("STOR")) {
    s.file = s.rest ? (error = "a file can't be continued", -1) : files_.begin_store(path, store_, s.part, error);
    s.rest = 0;
    s.transfer = transfers_.begin("FTP", s.ip, path, true, 0, env_.unix_time());
    if (s.file < 0) {
      transfers_.end(s.transfer, error);
      s.transfer = 0, s.part.clear();
      return say(id, "550 " + error);
    }
    s.path = path;
    return begin(id, Work::Receive);
  }
  if (is("MKD") || is("XMKD")) {
    if (store_ == Store::No) return say(id, "550 Devices may not store files");
    return files_.make_folder(path, error) ? say(id, "257 \"/" + path + "\"") : say(id, "550 " + error);
  }
  if (is("DELE") || is("RMD") || is("XRMD")) {
    if (store_ != Store::Replace) return say(id, "550 Devices may not delete files");
    return files_.remove(path, error) ? say(id, "250 OK") : say(id, "550 " + error);
  }
  if (is("RNFR")) {
    if (store_ != Store::Replace) return say(id, "550 Devices may not rename files");
    if (!files_.stat(path, item)) return say(id, "550 No such file");
    s.rename_from = path;
    return say(id, "350 And the new name?");
  }
  if (is("RNTO")) {
    const std::string from = s.rename_from;
    s.rename_from.clear();
    return files_.rename(from, path, store_, error) ? say(id, "250 OK") : say(id, "550 " + error);
  }
  say(id, "502 Not known here");
}

void Ftp::tick() {
  const int64_t now = env_.now_ms();
  std::vector<uint64_t> old;
  for (const auto& [id, s] : sessions_) if (now - s.used > (s.work == Work::None ? kIdleMs : kDataMs)) old.push_back(id);
  for (const uint64_t id : old) drop(id);
}

}  // namespace sitebox
