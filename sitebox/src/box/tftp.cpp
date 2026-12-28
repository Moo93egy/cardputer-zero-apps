#include "box/tftp.h"

#include <sys/epoll.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <vector>

#include "core/log.h"

namespace sitebox {
using namespace net;
namespace {
enum { kRead = 1, kWrite, kData, kAck, kError, kOptions };
constexpr size_t kMaxSessions = 32;
constexpr size_t kMaxBlock = 1428;  // more would be cut into pieces on the cable
constexpr int kTries = 6;

std::string head(uint16_t op, uint16_t n) {
  std::string s;
  put16(s, op), put16(s, n);
  return s;
}
std::string error_packet(int code, const std::string& text) { return head(kError, static_cast<uint16_t>(code)) + text + '\0'; }
}  // namespace

bool Tftp::start(const std::string& iface, std::string& error) {
  if (io_ && iface == iface_) return true;
  stop();
  const int fd = open_udp(iface, 0, 69, error);
  if (fd < 0) return false;
  iface_ = iface;
  io_ = loop_.add(fd, EPOLLIN, [this](uint32_t) { on_request(); });
  return io_ != 0;
}

void Tftp::stop() {
  while (!sessions_.empty()) fail(sessions_.begin()->first, 0, "switched off", true);
  if (io_) loop_.remove(io_), io_ = 0;
}

void Tftp::on_request() {
  Packet p;
  for (int i = 0; i < 32 && io_ && receive(loop_.fd(io_), p); ++i) {
    const auto* d = reinterpret_cast<const uint8_t*>(p.data.data());
    if (p.data.size() < 4 || p.data.back() != 0) continue;
    const int op = get16(d);
    if (op != kRead && op != kWrite) continue;
    const uint64_t key = static_cast<uint64_t>(p.from) << 16 | p.from_port;
    if (sessions_.count(key)) continue;  // it asked twice
    std::vector<std::string> words;
    for (size_t at = 2; at < p.data.size() && words.size() < 40;) {
      words.push_back(p.data.c_str() + at);
      at += words.back().size() + 1;
    }
    if (words.size() < 2) continue;
    const std::string mode = lower(words[1]);
    Session s;
    s.ip = p.from, s.port = p.from_port, s.writes = op == kWrite, s.text = mode == "netascii";
    std::string error, shown = words[0].substr(0, 200);
    int code = 0;
    uint64_t size = 0;
    if (sessions_.size() >= kMaxSessions) error = "too many transfers at once";
    else if (mode != "octet" && mode != "netascii") error = "unknown transfer mode", code = 4;
    else if (!Files::resolve("/" + words[0], "", s.path) || s.path.empty()) error = "not in the shared folder", code = 2;
    else if (s.writes) {
      s.file = files_.begin_store(s.path, store_, s.part, error);
      if (s.file < 0) code = error == "the file is already there" ? 6 : 2;
    } else {
      s.file = files_.open_read(s.path, size, error);
      if (s.file < 0) code = 1;
    }
    const int fd = error.empty() ? open_udp(iface_, p.local, 0, error) : -1;
    s.transfer = transfers_.begin("TFTP", s.ip, s.path.empty() ? shown : s.path, s.writes, size, env_.unix_time());
    if (fd < 0) {
      send_to(loop_.fd(io_), error_packet(code, error), p.from, p.from_port, p.local);
      transfers_.end(s.transfer, error);
      if (s.file >= 0 && s.writes) files_.abort_store(s.file, s.part);
      else if (s.file >= 0) close(s.file);
      continue;
    }
    std::string options;
    for (size_t w = 2; w + 1 < words.size(); w += 2) {
      const std::string name = lower(words[w]);
      const long long v = std::atoll(words[w + 1].c_str());
      std::string answer;
      if (name == "blksize" && v >= 8) s.block_size = std::min<size_t>(static_cast<size_t>(v), kMaxBlock), answer = std::to_string(s.block_size);
      else if (name == "timeout" && v >= 1 && v <= 255) s.timeout = v * 1000, answer = words[w + 1];
      else if (name == "tsize" && !s.writes && !s.text) answer = std::to_string(size);
      else if (name == "tsize" && s.writes && v >= 0) {
        answer = words[w + 1];
        if (!files_.room_for(static_cast<uint64_t>(v))) error = "not enough space on the card";
      }
      if (!answer.empty()) options += name + '\0' + answer + '\0';
    }
    Session& t = sessions_[key] = s;
    t.io = loop_.add(fd, EPOLLIN, [this, key](uint32_t) { on_packet(key); });
    if (!t.io) fail(key, 0, "out of resources", false);
    else if (!error.empty()) fail(key, 3, error, true);
    else if (!options.empty()) {
      std::string o;
      put16(o, kOptions);
      transmit(t, o + options);
    } else if (t.writes) transmit(t, head(kAck, 0));
    else next_block(t);
  }
}

void Tftp::transmit(Session& s, std::string packet) {
  s.packet = std::move(packet), s.tries = 0, s.due = env_.now_ms() + s.timeout;
  send_to(loop_.fd(s.io), s.packet, s.ip, s.port, 0);
}

// Up to block_size bytes. As text, a line ends with CR LF on the way, whatever the file has.
bool Tftp::read_block(Session& s, std::string& out) {
  char buf[kMaxBlock];
  while (!s.eof && s.buffer.size() < s.block_size) {
    const ssize_t n = read(s.file, buf, s.block_size);
    if (n < 0) return false;
    if (n == 0) s.eof = true;
    for (ssize_t i = 0; i < n; ++i) {
      if (s.text && buf[i] == '\n' && !s.cr) s.buffer += '\r';
      if (s.text && s.cr && buf[i] != '\n') s.buffer += '\0';
      s.buffer += buf[i];
      s.cr = s.text && buf[i] == '\r';
    }
    if (s.eof && s.cr) s.buffer += '\0', s.cr = false;
  }
  out = s.buffer.substr(0, s.block_size);
  s.buffer.erase(0, out.size());
  return true;
}

bool Tftp::write_block(Session& s, const std::string& data, std::string& error) {
  std::string plain;
  if (s.text) {
    for (const char c : data) {
      if (s.cr) {
        plain += c == '\n' ? '\n' : '\r';
        s.cr = false;
        if (c == '\n' || c == '\0') continue;
      }
      if (c == '\r') s.cr = true;
      else plain += c;
    }
  }
  const std::string& d = s.text ? plain : data;
  if ((s.bytes >> 20) != ((s.bytes + data.size()) >> 20) && !files_.room_for(0)) return error = "the card is almost full", false;
  if (write(s.file, d.data(), d.size()) != static_cast<ssize_t>(d.size())) return error = "the card is full", false;
  s.bytes += data.size();
  return true;
}

void Tftp::next_block(Session& s) {
  std::string data;
  if (!read_block(s, data)) return fail(static_cast<uint64_t>(s.ip) << 16 | s.port, 0, "the file can't be read", true);
  s.last_sent = data.size() < s.block_size;
  s.bytes += data.size();
  transmit(s, head(kData, ++s.block) + data);
}

void Tftp::on_packet(uint64_t key) {
  Packet p;
  for (int i = 0; i < 64; ++i) {
    const auto it = sessions_.find(key);
    if (it == sessions_.end() || !receive(loop_.fd(it->second.io), p)) return;
    Session& s = it->second;
    const auto* d = reinterpret_cast<const uint8_t*>(p.data.data());
    if (p.data.size() < 4) continue;
    if (p.from != s.ip || p.from_port != s.port) {
      send_to(loop_.fd(s.io), error_packet(5, "unknown transfer"), p.from, p.from_port, 0);
      continue;
    }
    const int op = get16(d);
    const uint16_t n = get16(d + 2);
    if (op == kError) {
      if (!s.over) {
        // Some boot loaders ask for the size only and then stop on purpose.
        std::string text;
        for (const char c : p.data.substr(4)) if (static_cast<unsigned char>(c) >= 32) text += c;
        fail(key, 0, "the device stopped" + (text.empty() ? "" : ": " + text.substr(0, 60)), false);
      } else close_session(key);
      return;
    }
    if (!s.writes && op == kAck && n == s.block) {
      transfers_.progress(s.transfer, s.bytes);
      if (s.last_sent) {
        transfers_.end(s.transfer, "");
        return close_session(key);
      }
      next_block(s);
    } else if (s.writes && op == kData) {
      if (s.over || n == s.block) {
        // Our answer was lost.
        if (n == s.block) send_to(loop_.fd(s.io), head(kAck, n), s.ip, s.port, 0);
        continue;
      }
      if (n != static_cast<uint16_t>(s.block + 1)) continue;
      std::string error;
      const std::string data = p.data.substr(4);
      if (data.size() > s.block_size) return fail(key, 4, "a block is too long", true);
      if (!write_block(s, data, error)) return fail(key, 3, error, true);
      s.block = n;
      transfers_.progress(s.transfer, s.bytes);
      if (data.size() < s.block_size) {
        const int file = s.file;
        s.file = -1;
        if (s.cr) (void)!write(file, "\r", 1);
        if (!files_.finish_store(file, s.part, s.path, store_, error)) return fail(key, 0, error, true);
        transfers_.end(s.transfer, "");
        s.over = true;  // stays a moment, in case the last answer is lost
      }
      transmit(s, head(kAck, n));
    }
  }
}

void Tftp::fail(uint64_t key, int code, const std::string& error, bool tell) {
  Session& s = sessions_[key];
  if (tell && s.io) send_to(loop_.fd(s.io), error_packet(code, error), s.ip, s.port, 0);
  if (!s.over) transfers_.end(s.transfer, error);
  close_session(key);
}

void Tftp::close_session(uint64_t key) {
  const auto it = sessions_.find(key);
  if (it == sessions_.end()) return;
  if (it->second.file >= 0) {
    if (it->second.writes) files_.abort_store(it->second.file, it->second.part);
    else close(it->second.file);
  }
  if (it->second.io) loop_.remove(it->second.io);
  sessions_.erase(it);
}

void Tftp::tick() {
  const int64_t now = env_.now_ms();
  std::vector<uint64_t> due;
  for (const auto& [key, s] : sessions_) if (s.due <= now) due.push_back(key);
  for (const uint64_t key : due) {
    Session& s = sessions_[key];
    if (s.over) {
      if (++s.tries >= 3) close_session(key);
      else s.due = now + s.timeout;
    } else if (++s.tries >= kTries) fail(key, 0, "the device stopped answering", true);
    else {
      send_to(loop_.fd(s.io), s.packet, s.ip, s.port, 0);
      s.due = now + s.timeout * (s.tries < 3 ? 1 : 2);
    }
  }
}

}  // namespace sitebox
