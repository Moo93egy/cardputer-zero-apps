#include "dcom/rpc.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>

#include "sim/profile.h"

namespace fieldrack::dcom {

namespace {

enum Type : uint8_t { kRequest = 0, kResponse = 2, kFault = 3, kBind = 11, kBindAck = 12, kBindNak = 13, kAlter = 14, kAlterAck = 15, kAuth3 = 16 };
constexpr uint8_t kFirst = 1, kLast = 2, kObject = 0x80;
constexpr uint8_t kNtlmType = 10;
constexpr size_t kHeader = 16, kTrailer = 8, kMaxFragment = 5840, kMaxCall = 4 << 20;
const Guid kNdr = guid("8a885d04-1ceb-11c9-9fe8-08002b104860");
const Guid kFeatures = guid("6cb71c2c-9812-4540-0000-000000000000");  // only the first half is fixed

int64_t now_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

uint16_t get16(const Bytes& b, size_t at) { return static_cast<uint16_t>(b[at] | b[at + 1] << 8); }
uint32_t get32(const Bytes& b, size_t at) { return get16(b, at) | static_cast<uint32_t>(get16(b, at + 2)) << 16; }

// Reads n bytes. timeout < 0: waits as long as it takes.
bool read_all(int fd, uint8_t* p, size_t n, int timeout) {
  const int64_t end = now_ms() + timeout;
  while (n) {
    pollfd f{fd, POLLIN, 0};
    const int left = timeout < 0 ? -1 : static_cast<int>(std::max<int64_t>(0, end - now_ms()));
    const int r = ::poll(&f, 1, left);
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) return false;
    const ssize_t got = ::recv(fd, p, n, 0);
    if (got < 0 && (errno == EINTR || errno == EAGAIN)) continue;
    if (got <= 0) return false;
    p += got;
    n -= static_cast<size_t>(got);
  }
  return true;
}
bool write_all(int fd, const Bytes& b, int timeout) {
  for (size_t at = 0; at < b.size();) {
    const ssize_t n = ::send(fd, b.data() + at, b.size() - at, MSG_NOSIGNAL | MSG_DONTWAIT);
    if (n > 0) {
      at += static_cast<size_t>(n);
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    if (n < 0 && errno != EAGAIN) return false;
    pollfd f{fd, POLLOUT, 0};
    if (::poll(&f, 1, timeout) <= 0) return false;
  }
  return true;
}
// One whole message. `idle`: how long the first byte may take.
bool read_pdu(int fd, Bytes& b, int idle, int timeout) {
  b.resize(kHeader);
  if (!read_all(fd, b.data(), 1, idle) || !read_all(fd, b.data() + 1, kHeader - 1, timeout)) return false;
  const size_t n = get16(b, 8);
  if (b[0] != 5 || b[4] != 0x10 || n < kHeader) return false;  // version 5, little-endian
  b.resize(n);
  return read_all(fd, b.data() + kHeader, n - kHeader, timeout);
}

Bytes header(uint8_t type, uint8_t flags, uint32_t call) {
  NdrWriter w;
  w.u8(5).u8(0).u8(type).u8(flags).u32(0x10).u16(0).u16(0).u32(call);
  return w.b;
}
void set_sizes(Bytes& b, size_t auth) {
  b[8] = static_cast<uint8_t>(b.size()), b[9] = static_cast<uint8_t>(b.size() >> 8);
  b[10] = static_cast<uint8_t>(auth), b[11] = static_cast<uint8_t>(auth >> 8);
}
void add_token(Bytes& b, const Bytes& token, Level level, uint32_t id) {
  if (token.empty()) return set_sizes(b, 0);
  size_t pad = 0;
  while (b.size() % 4) b.push_back(0), ++pad;
  NdrWriter w;
  w.u8(kNtlmType).u8(static_cast<uint8_t>(level)).u8(static_cast<uint8_t>(pad)).u8(0).u32(id);
  b.insert(b.end(), w.b.begin(), w.b.end());
  b.insert(b.end(), token.begin(), token.end());
  set_sizes(b, token.size());
}
struct Trailer {
  uint8_t type = 0, level = 0, pad = 0;
  uint32_t id = 0;
  size_t at = 0;   // where it starts
  Bytes token;
};
bool trailer(const Bytes& b, Trailer& t) {
  const size_t n = get16(b, 10);
  if (!n) return true;
  if (b.size() < kHeader + kTrailer + n) return false;
  t.at = b.size() - n - kTrailer;
  t.type = b[t.at], t.level = b[t.at + 1], t.pad = b[t.at + 2], t.id = get32(b, t.at + 4);
  t.token.assign(b.begin() + static_cast<ptrdiff_t>(t.at + kTrailer), b.end());
  return true;
}

// A request or an answer in as many pieces as it needs, each with its own signature.
std::vector<Bytes> pieces(uint8_t type, uint32_t call, const Bytes& head, uint8_t extra, const Bytes& stub, NtlmSession* s, Level level, uint32_t id, size_t max) {
  std::vector<Bytes> out;
  const size_t room = (max - kHeader - head.size() - (s ? kTrailer + NtlmSession::kSignature + 16 : 0)) & ~size_t{15};
  size_t at = 0;
  do {
    const size_t n = std::min(room, stub.size() - at);
    Bytes b = header(type, static_cast<uint8_t>((at ? 0 : kFirst) | (at + n == stub.size() ? kLast : 0) | extra), call);
    b.insert(b.end(), head.begin(), head.end());
    const size_t left = stub.size() - at;
    for (size_t i = 0; i < 4; ++i) b[kHeader + i] = static_cast<uint8_t>(left >> 8 * i);  // how much is still to come
    const size_t from = b.size();
    b.insert(b.end(), stub.begin() + static_cast<ptrdiff_t>(at), stub.begin() + static_cast<ptrdiff_t>(at + n));
    if (s) {
      size_t pad = 0;
      while ((b.size() - from) % 16) b.push_back(0), ++pad;
      const size_t secret = b.size() - from;
      NdrWriter w;
      w.u8(kNtlmType).u8(static_cast<uint8_t>(level)).u8(static_cast<uint8_t>(pad)).u8(0).u32(id);
      b.insert(b.end(), w.b.begin(), w.b.end());
      const size_t n_signed = b.size();
      b.resize(n_signed + NtlmSession::kSignature);
      set_sizes(b, NtlmSession::kSignature);
      const Bytes sig = s->protect(b.data(), n_signed, from, level == Level::Privacy ? secret : 0);
      std::copy(sig.begin(), sig.end(), b.begin() + static_cast<ptrdiff_t>(n_signed));
    } else {
      set_sizes(b, 0);
    }
    out.push_back(std::move(b));
    at += n;
  } while (at < stub.size());
  return out;
}

// Checks the signature of a piece and adds its data to `stub`. `from`: where the data starts.
bool unwrap(Bytes& b, size_t from, NtlmSession* s, Level level, Bytes& stub) {
  Trailer t;
  if (b.size() < from || !trailer(b, t)) return false;
  size_t end = b.size();
  if (s) {
    if (t.token.size() != NtlmSession::kSignature || t.at < from || t.pad > t.at - from) return false;
    if (!s->open(b.data(), t.at + kTrailer, from, level == Level::Privacy ? t.at - from : 0, t.token.data())) return false;
    end = t.at - t.pad;
  } else if (t.at) {
    if (t.at < from || t.pad > t.at - from) return false;
    end = t.at - t.pad;
  }
  if (stub.size() + end - from > kMaxCall) return false;
  stub.insert(stub.end(), b.begin() + static_cast<ptrdiff_t>(from), b.begin() + static_cast<ptrdiff_t>(end));
  return true;
}

std::string fault_text(uint32_t f) {
  switch (f) {
    case kAccessDenied: return "Access denied: check the user name, the password and the Windows permissions";
    case kUnknownInterface: return "The other side does not know this interface";
    case kBadOpnum: return "The other side does not know this call";
    case 0x80010108: return "The other side closed the object";
    case 0x80010114: return "The object is gone";
    default: {
      char b[40];
      std::snprintf(b, sizeof b, "The other side refused: %08X", f);
      return b;
    }
  }
}

}  // namespace

RpcClient::~RpcClient() { close(); }
void RpcClient::close() {
  if (const int fd = fd_.exchange(-1); fd >= 0) ::close(fd);
  contexts_.clear();
}
void RpcClient::cancel() {
  if (const int fd = fd_; fd >= 0) ::shutdown(fd, SHUT_RDWR);
}
uint32_t RpcClient::local() const {
  sockaddr_in a{};
  socklen_t n = sizeof a;
  return getsockname(fd_, reinterpret_cast<sockaddr*>(&a), &n) ? 0 : ntohl(a.sin_addr.s_addr);
}
bool RpcClient::send(const Bytes& b) { return write_all(fd_, b, timeout_ms_); }
bool RpcClient::receive(Bytes& b) { return read_pdu(fd_, b, timeout_ms_, timeout_ms_); }

std::string RpcClient::connect(uint32_t ip, int port, const Account& a, Level level, const Guid& iid, int timeout_ms) {
  std::lock_guard<std::mutex> l(m_);
  close();
  timeout_ms_ = timeout_ms;
  account_ = a;
  level_ = level;
  const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0) return "No socket: " + std::string(std::strerror(errno));
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_port = htons(static_cast<uint16_t>(port));
  to.sin_addr.s_addr = htonl(ip);
  int e = ::connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof to) ? errno : 0;
  if (e == EINPROGRESS) {
    pollfd f{fd, POLLOUT, 0};
    e = ETIMEDOUT;
    socklen_t n = sizeof e;
    if (::poll(&f, 1, timeout_ms) > 0) getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &n);
  }
  if (e) {
    ::close(fd);
    return e == ETIMEDOUT || e == EHOSTUNREACH ? "No answer from " + sim::ip_text(ip) : e == ECONNREFUSED ? "Refused, nothing listens on port " + std::to_string(port) : std::strerror(e);
  }
  const int one = 1;
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
  fd_ = fd;
  ntlm_ = level == Level::None ? nullptr : std::make_unique<NtlmClient>(a);
  call_ = 0;
  if (const std::string err = bind(iid, true); !err.empty()) return close(), err;
  return "";
}

std::string RpcClient::bind(const Guid& iid, bool first) {
  const auto id = static_cast<uint16_t>(contexts_.size());
  Bytes b = header(first ? kBind : kAlter, kFirst | kLast, ++call_);
  NdrWriter w;
  w.u16(kMaxFragment).u16(kMaxFragment).u32(0).u32(1).u16(id).u16(1).guid(iid).u32(0).guid(kNdr).u32(2);
  b.insert(b.end(), w.b.begin(), w.b.end());
  add_token(b, first && ntlm_ ? ntlm_->negotiate() : Bytes{}, level_, 0);
  Bytes in;
  if (!send(b) || !receive(in)) return "No answer";
  if (in[2] == kBindNak) return "The other side refused the connection";
  if (in[2] == kFault && in.size() >= 28) return fault_text(get32(in, 24));
  if (in[2] != (first ? kBindAck : kAlterAck) || in.size() < 26) return "An unexpected answer";
  NdrReader r(in.data() + kHeader, in.size() - kHeader);
  const uint16_t max = r.u16();
  r.u16(), r.u32();
  r.skip(r.u16());
  r.align(4);
  r.u32();
  const uint16_t result = r.u16(), reason = r.u16();
  if (!r.ok()) return "An unexpected answer";
  if (result) return reason == 1 ? "This interface is not there" : "The other side refused the interface";
  if (first) max_send_ = std::clamp<size_t>(max, 1024, kMaxFragment);
  contexts_[iid] = id;
  if (first && ntlm_) {
    Trailer t;
    if (!trailer(in, t) || t.token.empty()) return "The other side does not offer NTLM";
    const Bytes answer = ntlm_->authenticate(t.token);
    if (answer.empty()) return "The other side only offers an old sign-in";
    Bytes c = header(kAuth3, kFirst | kLast, call_);
    c.insert(c.end(), 4, 0);
    add_token(c, answer, level_, 0);
    if (!send(c)) return "The connection broke";
  }
  return "";
}

Reply RpcClient::call(const Guid& iid, const Guid* object, uint16_t opnum, const Bytes& stub) {
  std::lock_guard<std::mutex> l(m_);
  Reply out;
  const auto broken = [&](const std::string& why) { return close(), out.error = why, out; };
  if (fd_ < 0) return out.error = "Not connected", out;
  if (!contexts_.count(iid))
    if (const std::string e = bind(iid, false); !e.empty()) return broken(e);
  NtlmSession* s = ntlm_ ? ntlm_->session.get() : nullptr;
  NdrWriter head;
  head.u32(0).u16(contexts_[iid]).u16(opnum);
  if (object) head.guid(*object);
  const uint32_t id = ++call_;
  for (const Bytes& b : pieces(kRequest, id, head.b, object ? kObject : 0, stub, s, level_, 0, max_send_))
    if (!send(b)) return broken("The connection broke");
  for (;;) {
    Bytes b;
    if (!receive(b)) return broken("No answer");
    if (get32(b, 12) != id || b.size() < 24) return broken("An unexpected answer");
    if (b[2] == kFault) {
      if (b.size() < 28) return broken("An unexpected answer");
      Bytes none;
      if (get16(b, 10) && !unwrap(b, 24, s, level_, none)) return broken("The answer has a wrong signature");
      out.fault = get32(b, 24);
      out.error = fault_text(out.fault);
      return out;
    }
    if (b[2] != kResponse) return broken("An unexpected answer");
    if (!unwrap(b, 24, s, level_, out.stub)) return broken("The answer has a wrong signature");
    if (b[3] & kLast) return out;
  }
}

std::string RpcServer::start(uint32_t ip, int port, const Account& a, Handler h) {
  account_ = a;
  handler_ = std::move(h);
  port_ = port;
  const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return std::strerror(errno);
  const int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sockaddr_in at{};
  at.sin_family = AF_INET;
  at.sin_port = htons(static_cast<uint16_t>(port));
  at.sin_addr.s_addr = htonl(ip);
  if (::bind(fd, reinterpret_cast<sockaddr*>(&at), sizeof at) || ::listen(fd, 8)) {
    const int e = errno;
    ::close(fd);
    return "Port " + std::to_string(port) + ": " + (e == EADDRINUSE ? "another program uses it" : e == EACCES ? "not allowed" : std::strerror(e));
  }
  fd_ = fd;
  thread_ = std::thread([this] { accept_loop(); });
  return "";
}

void RpcServer::stop() {
  if (fd_ < 0) return;
  ::shutdown(fd_, SHUT_RDWR);
  thread_.join();
  ::close(fd_.exchange(-1));
  for (auto& l : links_)
    if (const int fd = l.fd; fd >= 0) ::shutdown(fd, SHUT_RDWR);
  for (auto& l : links_) l.thread.join(), ::close(l.fd);
  links_.clear();
}

size_t RpcServer::connections() const {
  std::lock_guard<std::mutex> l(m_);
  return static_cast<size_t>(std::count_if(links_.begin(), links_.end(), [](const Link& k) { return !k.done; }));
}

void RpcServer::accept_loop() {
  for (;;) {
    sockaddr_in from{}, to{};
    socklen_t n = sizeof from, m = sizeof to;
    const int fd = ::accept4(fd_, reinterpret_cast<sockaddr*>(&from), &n, SOCK_CLOEXEC);
    if (fd < 0) {
      if (errno == EINTR || errno == ECONNABORTED) continue;
      return;
    }
    const int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);
    getsockname(fd, reinterpret_cast<sockaddr*>(&to), &m);
    std::lock_guard<std::mutex> l(m_);
    for (auto i = links_.begin(); i != links_.end();) {
      if (!i->done) {
        ++i;
        continue;
      }
      i->thread.join();
      ::close(i->fd);
      i = links_.erase(i);
    }
    if (links_.size() >= 32) {
      ::close(fd);
      continue;
    }
    links_.emplace_back();
    Link& k = links_.back();
    k.fd = fd;
    k.thread = std::thread([this, &k, peer = ntohl(from.sin_addr.s_addr), local = ntohl(to.sin_addr.s_addr)] {
      serve(k, peer, local);
      ::shutdown(k.fd, SHUT_RDWR);
      k.done = true;
    });
  }
}

void RpcServer::serve(Link& link, uint32_t peer, uint32_t local) {
  struct Context {
    std::unique_ptr<NtlmServer> ntlm;
    Level level = Level::None;
    bool ready = false, known = false;
    bool sealed() const { return level == Level::Integrity || level == Level::Privacy; }
  };
  std::map<uint32_t, Context> logins;  // one connection may carry several
  std::map<uint16_t, Guid> interfaces;
  size_t max = 4280;
  Bytes b, stub;
  Call now;
  uint32_t now_id = 0;
  bool open = false;
  // The client's last sign-in message. "" or why it is refused.
  const auto finish = [&](Context& c, const Bytes& token) {
    const std::string e = c.ntlm->check(token);
    c.known = e.empty() && !c.ntlm->user.empty();
    c.ready = e.empty() || (trusted && peer == trusted && !c.sealed());
    return c.ready ? "" : e;
  };
  const auto say = [&](const std::string& s) { if (handler_.log) handler_.log(s); };
  const auto fault = [&](uint32_t id, uint16_t context, uint32_t code) {
    NdrWriter w;
    w.u32(32).u16(context).u16(0).u32(code).u32(0);
    Bytes f = header(kFault, kFirst | kLast, id);
    f.insert(f.end(), w.b.begin(), w.b.end());
    set_sizes(f, 0);
    return write_all(link.fd, f, 5000);
  };
  while (read_pdu(link.fd, b, -1, 5000)) {
    const uint32_t id = get32(b, 12);
    Trailer t;
    if (!trailer(b, t)) return;
    if (t.at && t.type != kNtlmType) return say("Refused a sign-in other than NTLM");
    if (b[2] == kBind || b[2] == kAlter) {
      NdrReader r(b.data() + kHeader, b.size() - kHeader);
      r.u16();
      const uint16_t room = r.u16();
      const uint32_t group = r.u32();
      const unsigned count = r.u32() & 0xff;
      if (b[2] == kBind) max = std::clamp<size_t>(room, 1432, kMaxFragment);
      Bytes ack = header(b[2] == kBind ? kBindAck : kAlterAck, kFirst | kLast, id);
      NdrWriter w;
      const std::string port = b[2] == kBind ? std::to_string(port_) : "";
      w.u16(static_cast<uint16_t>(max)).u16(static_cast<uint16_t>(max)).u32(group ? group : 0x46520001).u16(static_cast<uint16_t>(port.empty() ? 0 : port.size() + 1));
      if (!port.empty()) w.bytes(Bytes(port.begin(), port.end())).u8(0);
      w.align(4).u32(count);
      for (unsigned i = 0; i < count && r.ok(); ++i) {
        const uint16_t context = r.u16();
        const unsigned offers = r.u16() & 0xff;
        const Guid iid = r.guid();
        r.u32();
        bool ndr = false, features = false;
        for (unsigned k = 0; k < offers; ++k) {
          const Guid syntax = r.guid();
          r.u32();
          ndr |= syntax == kNdr;
          features |= std::equal(syntax.b.begin(), syntax.b.begin() + 8, kFeatures.b.begin());
        }
        const bool known = handler_.knows(iid);
        if (features && !ndr) w.u16(3).u16(0).guid({}).u32(0);
        else if (!known || !ndr) w.u16(2).u16(known ? 2 : 1).guid({}).u32(0);
        else interfaces[context] = iid, w.u16(0).u16(0).guid(kNdr).u32(2);
      }
      if (!r.ok()) return;
      ack.insert(ack.end(), w.b.begin(), w.b.end());
      Bytes token;
      if (t.at && !t.token.empty()) {
        Context& c = logins[t.id];
        if (logins.size() > 16) return;
        // An alter-context may also carry the third message.
        if (c.ntlm && !c.ready && t.token.size() > 12 && t.token[8] == 3) {
          if (const std::string e = finish(c, t.token); !e.empty()) return say("Refused: " + e);
        } else {
          c.ntlm = std::make_unique<NtlmServer>(account_);
          c.ready = c.known = false;
          c.level = static_cast<Level>(t.level);
          token = c.ntlm->challenge(t.token);
          if (token.empty()) return say("Refused a sign-in that is too old, NTLM version 2 is needed");
        }
      }
      add_token(ack, token, static_cast<Level>(t.level), t.id);
      if (!write_all(link.fd, ack, 5000)) return;
    } else if (b[2] == kAuth3) {
      const auto c = logins.find(t.id);
      if (c == logins.end() || !c->second.ntlm || c->second.ready) return;
      if (const std::string e = finish(c->second, t.token); !e.empty()) {
        say("Refused: " + e);
        // The first call gets the reason; Windows shows "Access is denied".
        if (read_pdu(link.fd, b, 5000, 5000) && b.size() >= 24) fault(get32(b, 12), get16(b, 20), kAccessDenied);
        return;
      }
    } else if (b[2] == kRequest) {
      if (b.size() < 24) return;
      const uint16_t context = get16(b, 20);
      const size_t from = b[3] & kObject ? 40 : 24;
      if (b.size() < from) return;
      Context* c = nullptr;
      if (t.at) {
        const auto i = logins.find(t.id);
        if (i == logins.end() || !i->second.ready) return;
        c = &i->second;
      } else {
        // With the lowest level only the connection is signed in, and its messages may not say so.
        for (auto& [n, l] : logins)
          if (l.ready && !l.sealed()) c = &l;
      }
      if (b[3] & kFirst) {
        stub.clear();
        now = {};
        now.opnum = get16(b, 22);
        now.peer = peer, now.local = local;
        if (from == 40) std::copy(b.begin() + 24, b.begin() + 40, now.object.b.begin());
        now_id = id;
        open = true;
      } else if (!open || id != now_id) {
        return;
      }
      const bool sealed = c && c->sealed();
      if (!unwrap(b, from, sealed ? c->ntlm->session.get() : nullptr, c ? c->level : Level::None, stub)) return say("Refused a message with a wrong signature");
      if (!(b[3] & kLast)) continue;
      open = false;
      const auto iid = interfaces.find(context);
      if (iid == interfaces.end()) {
        if (!fault(id, context, kUnknownInterface)) return;
        continue;
      }
      now.iid = iid->second;
      now.level = sealed ? c->level : Level::None;
      now.signed_in = c && c->known;
      NdrReader in(stub);
      NdrWriter out;
      uint32_t code = handler_.call(now, in, out);
      if (!code && !in.ok()) code = kBadStub;
      if (code) {
        if (!fault(id, context, code)) return;
        continue;
      }
      NdrWriter head;
      head.u32(0).u16(context).u16(0);
      for (const Bytes& p : pieces(kResponse, id, head.b, 0, out.b, sealed ? c->ntlm->session.get() : nullptr, now.level, t.id, max))
        if (!write_all(link.fd, p, 10000)) return;
    } else if (b[2] != 17 && b[2] != 18 && b[2] != 19) {  // shutdown, cancel, orphaned: nothing to do
      return;
    }
  }
}

}  // namespace fieldrack::dcom
