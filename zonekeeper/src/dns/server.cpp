#include "dns/server.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

#include "core/log.h"

namespace zonekeeper::dns {

using nlohmann::json;

namespace {
constexpr int64_t kTryMs = 1500;          // one upstream server's time to answer
constexpr size_t kTries = 4;
constexpr size_t kMaxPending = 256, kMaxWaiting = 32, kMaxConnections = 48;
constexpr int64_t kIdleMs = 10000;
constexpr size_t kCacheBytes = 3 * 1024 * 1024;
constexpr size_t kMaxQuestions = 400, kMaxSeen = 2048;
constexpr size_t kUdpLimit = 1232;        // fits every common link without fragments

sockaddr_in to_sockaddr(uint32_t ip, uint16_t port) {
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(ip);
  return a;
}

uint16_t random16() {
  uint16_t v = 0;
  if (getrandom(&v, sizeof(v), 0) != sizeof(v)) v = static_cast<uint16_t>(random());
  return v;
}

Name text_name(const char* s) {
  Name n;
  name_from_text(s, n);
  return n;
}

// Names that belong to the local network or to nobody. They never go to an upstream server.
bool stays_here(const Name& n) {
  static const std::vector<Name> kZones = {text_name("home.arpa"), text_name("internal"), text_name("local"), text_name("lan"), text_name("localhost"),
                                           text_name("invalid"), text_name("test"), text_name("onion")};
  return std::any_of(kZones.begin(), kZones.end(), [&](const Name& z) { return is_under(n, z); });
}

// Do two networks share addresses? Then the Zero would look for a machine on the wrong one.
bool overlap(const Interface& a, uint32_t ip, int prefix) {
  const uint32_t mask = 0xFFFFFFFFu << (32 - std::min(a.prefix, prefix));
  return a.prefix > 0 && ((a.address ^ ip) & mask) == 0;
}

std::string subnet_text(const Interface& i) { return ip_to_text(i.address & i.mask()) + "/" + std::to_string(i.prefix); }
}  // namespace

Server::Server(Loop& loop, Env env, Config config, std::function<bool(const Config&)> save)
    : loop_(loop), env_(std::move(env)), config_(std::move(config)), save_(std::move(save)), started_(env_.unix_time()) {
  rebuild();
  refresh_networks();
}

Server::~Server() { close_all(); }

bool Server::busy() const { return !pending_.empty() || !search_.empty() || !notifies_.empty() || env_.now_ms() < search_end_; }

// ---------- configuration ----------

void Server::rebuild() {
  tables_ = compile(config_);
  // Answers from upstream may now be ours, and the other way round.
  cache_.clear();
  cache_order_.clear();
  cache_bytes_ = 0;
}

std::string Server::apply(Config c, bool from_person) {
  const std::string wrong = check(c);
  if (!wrong.empty()) return wrong;
  for (const auto& f : c.fixed) {
    if (std::any_of(config_.fixed.begin(), config_.fixed.end(), [&](const Fixed& o) { return o.iface == f.iface && o.address == f.address; })) continue;
    if (const std::string e = clash(f); !e.empty()) return e;
  }
  const auto changed = bump_serials(config_, c, env_.unix_time());
  c.revision = config_.revision + 1;
  if (!save_(c)) return "The settings could not be saved. Is the SD card full?";
  config_ = std::move(c);
  rebuild();
  if (!config_.keep_questions) questions_.clear();
  if (from_person) last_networks_ = -1000000, refresh_networks();
  queue_notify(changed);
  return "";
}

std::string Server::gateway_mac(const Interface& i) const {
  const auto it = arp_.find(i.gateway);
  return i.gateway && it != arp_.end() ? it->second : "";
}

bool Server::always(const Interface& i) const {
  if (i.wifi) return false;
  const std::string address = ip_to_text(i.address) + "/" + std::to_string(i.prefix);
  return std::any_of(config_.fixed.begin(), config_.fixed.end(), [&](const Fixed& f) { return f.iface == i.name && f.address == address; }) ||
         std::any_of(config_.networks.begin(), config_.networks.end(), [&](const Network& n) { return n.iface == i.name && n.subnet == kAnySubnet; });
}

bool Server::agreed(const Interface& i) const {
  if (always(i)) return true;
  const std::string mac = gateway_mac(i);
  if (i.gateway && mac.empty()) return false;  // not known yet
  return std::any_of(config_.networks.begin(), config_.networks.end(), [&](const Network& n) { return n.iface == i.name && n.subnet == subnet_text(i) && n.gateway == mac; });
}

std::string Server::clash(const Fixed& f) const {
  uint32_t ip = 0;
  int prefix = 0;
  parse_fixed(f.address, ip, prefix);
  for (const auto& i : interfaces_) if (i.name != f.iface && overlap(i, ip, prefix)) return std::string(i.wifi ? "Wi-Fi" : i.name) + " already uses " + subnet_text(i);
  return "";
}

// Puts the fixed addresses on their ports while the server is on and a cable is in, and takes them away again.
void Server::hold_fixed() {
  fixed_error_.clear();
  fixed_waiting_ = false;
  if (!env_.hold_address) return;
  std::set<std::string> wanted;
  if (config_.enabled) for (const auto& f : config_.fixed) {
    uint32_t ip = 0;
    int prefix = 0;
    if (!parse_fixed(f.address, ip, prefix)) continue;
    if (const std::string e = clash(f); !e.empty()) {
      fixed_error_[f.iface] = e;
      continue;
    }
    const auto live = std::find_if(interfaces_.begin(), interfaces_.end(), [&](const Interface& i) { return i.name == f.iface && i.address == ip; });
    const bool there = live != interfaces_.end();
    const auto idle = std::find_if(idle_ports_.begin(), idle_ports_.end(), [&](const IdlePort& p) { return p.name == f.iface; });
    // Without a cable it goes away, so that the next cable starts fresh and may bring its own address.
    if (there ? !live->cable : idle != idle_ports_.end() ? idle->state == "no cable" : std::none_of(interfaces_.begin(), interfaces_.end(), [&](const Interface& i) { return i.name == f.iface && i.cable; })) continue;
    wanted.insert(f.iface);
    if (there) continue;
    held_.insert(f.iface);
    const std::string e = env_.hold_address(f.iface, ip, prefix);
    if (e.empty()) fixed_waiting_ = true;
    else fixed_error_[f.iface] = e;
  }
  for (auto it = held_.begin(); it != held_.end();) {
    if (wanted.count(*it)) {
      ++it;
      continue;
    }
    env_.hold_address(*it, 0, 0);
    last_networks_ -= 2500;  // look again soon, at what is left
    it = held_.erase(it);
  }
}

// ---------- sockets ----------

void Server::refresh_networks() {
  last_networks_ = env_.now_ms();
  interfaces_ = env_.interfaces();
  if (env_.idle_ports) idle_ports_ = env_.idle_ports();
  arp_ = env_.neighbours();
  hold_fixed();
  for (const auto& i : interfaces_) if (i.gateway && !arp_.count(i.gateway)) poke(i.gateway);

  // The network's own name servers, without ourselves: once the router hands out this device, the old one is still right.
  std::vector<uint32_t> servers;
  for (const uint32_t ip : env_.network_servers()) {
    if (std::none_of(interfaces_.begin(), interfaces_.end(), [&](const Interface& i) { return i.address == ip; })) servers.push_back(ip);
  }
  if (!servers.empty() && servers != network_servers_) {
    network_servers_ = servers;
    upstream_failures_ = 0;
  }

  for (size_t k = listeners_.size(); k-- > 0;) {
    Listener& l = listeners_[k];
    const bool there = std::find(interfaces_.begin(), interfaces_.end(), l.net) != interfaces_.end();
    // A gateway that is only missing from the neighbour table for a moment doesn't stop a running server.
    const bool ok = there && config_.enabled && (agreed(l.net) || (l.net.gateway && !arp_.count(l.net.gateway) && l.udp));
    const bool still_wanted = std::any_of(config_.networks.begin(), config_.networks.end(), [&](const Network& n) { return n.iface == l.net.name && n.subnet == subnet_text(l.net); }) || always(l.net);
    if (!ok || !still_wanted) {
      close_listener(l);
      listeners_.erase(listeners_.begin() + static_cast<long>(k));
    }
  }
  if (!config_.enabled) return;
  for (const auto& i : interfaces_) {
    auto it = std::find_if(listeners_.begin(), listeners_.end(), [&](const Listener& l) { return l.net == i; });
    if (it == listeners_.end()) {
      if (!agreed(i)) continue;
      listeners_.push_back({i, 0, 0, ""});
      it = listeners_.end() - 1;
    }
    if (!it->udp) open_listener(*it);
  }
}

void Server::open_listener(Listener& l) {
  l.error.clear();
  if (!env_.sockets) return;
  const sockaddr_in a = to_sockaddr(l.net.address, env_.port);
  const uint32_t address = l.net.address;
  const auto open = [&](int type) {
    const int fd = socket(AF_INET, type | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    const int one = 1;
    if (type == SOCK_STREAM) setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (bind(fd, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) != 0 || (type == SOCK_STREAM && listen(fd, 16) != 0)) {
      const int e = errno;
      close(fd);
      errno = e;
      return -1;
    }
    return fd;
  };
  const int udp = open(SOCK_DGRAM);
  const int tcp = udp < 0 ? -1 : open(SOCK_STREAM);
  if (tcp < 0) {
    const int e = errno;
    if (udp >= 0) close(udp);
    l.error = e == EADDRINUSE ? "Another program answers on this address already" : e == EACCES ? "No permission to use port 53" : std::strerror(e);
    log::warn("%s %s: %s", l.net.name.c_str(), ip_to_text(address).c_str(), l.error.c_str());
    return;
  }
  l.udp = loop_.add(udp, EPOLLIN, [this, address](uint32_t) { on_udp(address); });
  l.tcp = loop_.add(tcp, EPOLLIN, [this, address](uint32_t) { on_tcp(address); });
  log::info("answering on %s, %s", l.net.name.c_str(), ip_to_text(address).c_str());
}

void Server::close_listener(Listener& l) {
  if (l.udp) loop_.remove(l.udp);
  if (l.tcp) loop_.remove(l.tcp);
  l.udp = l.tcp = 0;
  std::vector<uint64_t> gone;
  for (const auto& [k, c] : connections_) if (c.here == l.net.address) gone.push_back(k);
  for (const uint64_t k : gone) close_connection(k);
}

void Server::close_all() {
  for (auto& l : listeners_) close_listener(l);
  listeners_.clear();
  for (auto& [k, p] : pending_) if (p->io) loop_.remove(p->io);
  pending_.clear();
  for (auto& n : notifies_) if (n.io) loop_.remove(n.io);
  notifies_.clear();
}

void Server::on_udp(uint32_t address) {
  for (int i = 0; i < 64; ++i) {
    const auto l = std::find_if(listeners_.begin(), listeners_.end(), [&](const Listener& x) { return x.net.address == address; });
    if (l == listeners_.end() || !l->udp) return;
    uint8_t buf[4096];
    sockaddr_in from{};
    socklen_t len = sizeof(from);
    const ssize_t n = recvfrom(loop_.fd(l->udp), buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &len);
    if (n < 0) return;
    if (from.sin_port == 0) continue;
    const uint64_t io = l->udp;
    ask(buf, static_cast<size_t>(n), ntohl(from.sin_addr.s_addr), address, false, [this, io, from](std::vector<std::string> out) {
      const int fd = loop_.fd(io);
      if (fd < 0) return;
      for (const auto& s : out) (void)!sendto(fd, s.data(), s.size(), 0, reinterpret_cast<const sockaddr*>(&from), sizeof(from));
    });
  }
}

void Server::on_tcp(uint32_t address) {
  const auto l = std::find_if(listeners_.begin(), listeners_.end(), [&](const Listener& x) { return x.net.address == address; });
  if (l == listeners_.end() || !l->tcp) return;
  sockaddr_in from{};
  socklen_t len = sizeof(from);
  const int fd = accept4(loop_.fd(l->tcp), reinterpret_cast<sockaddr*>(&from), &len, SOCK_NONBLOCK | SOCK_CLOEXEC);
  if (fd < 0) return;
  if (connections_.size() >= kMaxConnections) {
    close(fd);
    return;
  }
  const uint64_t key = next_connection_++;
  Connection c;
  c.from = ntohl(from.sin_addr.s_addr), c.here = address, c.last = env_.now_ms();
  c.io = loop_.add(fd, EPOLLIN, [this, key](uint32_t e) { on_connection(key, e); });
  if (c.io) connections_[key] = std::move(c);
}

void Server::close_connection(uint64_t key) {
  const auto it = connections_.find(key);
  if (it == connections_.end()) return;
  loop_.remove(it->second.io);
  connections_.erase(it);
}

void Server::on_connection(uint64_t key, uint32_t events) {
  auto it = connections_.find(key);
  if (it == connections_.end()) return;
  if (events & EPOLLIN) {
    char buf[4096];
    const ssize_t n = recv(loop_.fd(it->second.io), buf, sizeof(buf), 0);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) return close_connection(key);
    if (n > 0) it->second.in.append(buf, static_cast<size_t>(n)), it->second.last = env_.now_ms();
    for (;;) {
      it = connections_.find(key);  // answering may close it
      if (it == connections_.end()) return;
      Connection& c = it->second;
      if (c.in.size() < 2) break;
      const size_t len = static_cast<size_t>(static_cast<uint8_t>(c.in[0])) << 8 | static_cast<uint8_t>(c.in[1]);
      if (c.in.size() < 2 + len) break;
      if (++c.waiting > 16) return close_connection(key);
      const std::string q = c.in.substr(2, len);
      c.in.erase(0, 2 + len);
      ask(reinterpret_cast<const uint8_t*>(q.data()), q.size(), c.from, c.here, true, [this, key](std::vector<std::string> out) {
        const auto at = connections_.find(key);
        if (at == connections_.end()) return;
        --at->second.waiting;
        for (const auto& s : out) put16(at->second.out, static_cast<uint16_t>(s.size())), at->second.out += s;
        flush(key);
      });
    }
  } else if (events & (EPOLLHUP | EPOLLERR)) {
    return close_connection(key);
  }
  if (events & EPOLLOUT) flush(key);
}

void Server::flush(uint64_t key) {
  const auto it = connections_.find(key);
  if (it == connections_.end()) return;
  Connection& c = it->second;
  while (!c.out.empty()) {
    const ssize_t n = send(loop_.fd(c.io), c.out.data(), c.out.size(), MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EAGAIN) break;
      return close_connection(key);
    }
    c.out.erase(0, static_cast<size_t>(n));
    c.last = env_.now_ms();
  }
  loop_.change(c.io, EPOLLIN | (c.out.empty() ? 0u : static_cast<uint32_t>(EPOLLOUT)));
}

// ---------- answering ----------

void Server::ask(const uint8_t* p, size_t n, uint32_t from, uint32_t here, bool tcp, Reply reply) {
  // Only the network the question arrived on, this device itself, and the secondary servers of our zones.
  const auto net = std::find_if(interfaces_.begin(), interfaces_.end(), [&](const Interface& i) { return i.address == here; });
  const bool neighbour = net != interfaces_.end() && net->contains(from);
  const bool secondary = std::any_of(tables_.zones.begin(), tables_.zones.end(), [&](const Table& t) { return t.secondaries.count(from) > 0; });
  if (!neighbour && !secondary) return;

  Message q;
  int questions = 0;
  const bool good = parse(p, n, q, &questions);
  if (n < 12 || q.qr) return;  // never answer answers

  auto c = std::make_shared<Context>();
  c->from = from, c->here = here, c->tcp = tcp, c->reply = std::move(reply);
  c->limit = tcp ? 65535 : q.edns ? std::clamp<size_t>(q.udp_size, 512, kUdpLimit) : 512;
  Message& m = c->m;
  m.id = q.id, m.qr = true, m.opcode = q.opcode, m.rd = q.rd, m.cd = q.cd, m.ra = true;
  m.edns = q.edns, m.dnssec_ok = q.dnssec_ok;
  if (!good || q.opcode != 0 || questions != 1) {
    c->logged = false;
    m.edns = good && q.edns;
    return finish(c, good && q.opcode != 0 ? kNotImp : kFormErr, How::Failed);
  }
  m.has_question = true, m.qname = q.qname, m.qtype = q.qtype, m.qclass = q.qclass;
  if (q.edns && q.edns_version != 0) return finish(c, 16, How::Failed);  // BADVERS
  if (q.qclass != kIN) return finish(c, kRefused, How::Refused);

  c->target = lower(q.qname);
  c->local_only = !neighbour;
  const bool rules = std::any_of(config_.machines.begin(), config_.machines.end(), [](const Machine& k) { return k.answers != Answers::All; });
  if (rules && neighbour && !arp_.count(from) && env_.now_ms() - last_arp_ > 200) last_arp_ = env_.now_ms(), arp_ = env_.neighbours();
  const std::string mac = arp_.count(from) ? arp_[from] : "";
  for (const auto& k : config_.machines) {
    if (k.mac.empty() || mac.empty() ? k.ip != ip_to_text(from) : k.mac != mac) continue;
    if (k.answers == Answers::None) return finish(c, kRefused, How::Refused);
    if (k.answers == Answers::LocalOnly) c->local_only = true;
  }
  if (q.qtype == kAXFR || q.qtype == kIXFR) {
    for (const auto& z : tables_.zones) if (z.apex == c->target) return transfer(c, z);
    return finish(c, kRefused, How::Refused);
  }
  resolve(c);
}

void Server::transfer(const std::shared_ptr<Context>& c, const Table& z) {
  if (!z.secondaries.count(c->from)) return finish(c, kRefused, How::Refused);
  c->m.aa = true;
  c->m.answers = {z.soa()};
  if (!c->tcp) {
    // RFC 1995: over UDP the current SOA alone tells the secondary to come back over TCP.
    if (c->m.qtype == kIXFR) return finish(c, kNoError, How::Local);
    return finish(c, kRefused, How::Refused);
  }
  note(c->from, c->m.qname, c->m.qtype, How::Local, "zone copied, serial " + std::to_string(z.serial));
  std::vector<std::string> out;
  auto all = z.all(c->here);
  all.push_back(z.soa());
  size_t size = 0;
  for (auto& r : all) {
    const size_t add = r.name.size() + r.data.size() + 10;
    if (size + add > 16000) {
      out.push_back(build(c->m, 65535));
      c->m.answers.clear();
      size = 0;
    }
    size += add;
    c->m.answers.push_back(std::move(r));
  }
  out.push_back(build(c->m, 65535));
  c->reply(std::move(out));
}

void Server::resolve(std::shared_ptr<Context> c) {
  static const Name kLocalhost = text_name("localhost"), kFirefox = text_name("use-application-dns.net");
  Message& m = c->m;
  const uint16_t type = m.qtype;
  for (;;) {
    const Name name = c->target;
    if (is_under(name, kLocalhost)) {
      std::string d;
      if (type == kA) put32(d, 0x7F000001);
      if (type == kAAAA) d = std::string(15, '\0') + '\1';
      if (!d.empty()) m.answers.push_back({name, type, kIN, 3600, d});
      return finish(c, kNoError, How::Local);
    }
    // Firefox asks for this name to learn whether the network has names of its own. "No such name" keeps it with us.
    if (name == kFirefox) return finish(c, kNxDomain, How::NotFound);

    const Table* z = tables_.zone_for(name);
    if (!z && config_.short_names && label_count(name) == 1 && (type == kA || type == kAAAA)) {
      Name bare = name;
      bare.pop_back();
      for (const auto& t : tables_.zones) {
        if (t.nodes.count(bare + t.apex)) {
          // The answer must carry the asked name, so the zone's record hangs behind an alias.
          m.answers.push_back({name, kCNAME, kIN, 60, bare + t.apex});
          c->target = bare + t.apex;
          z = &t;
          break;
        }
      }
      if (!z) return finish(c, kNxDomain, How::NotFound);
    }
    if (z) {
      if (c->hops == 0) m.aa = true;
      auto f = z->find(c->target, type, c->here);
      m.answers.insert(m.answers.end(), f.records.begin(), f.records.end());
      if (f.kind == Table::Found::Kind::Alias) {
        c->target = lower(f.records[0].data);
        if (++c->hops > 8) return finish(c, kServFail, How::Failed);
        continue;
      }
      if (f.kind != Table::Found::Kind::Answer) {
        Record soa = z->soa();
        soa.ttl = std::min(soa.ttl, 300u);
        m.authority.push_back(soa);
      }
      return finish(c, f.kind == Table::Found::Kind::NoName ? kNxDomain : kNoError, f.kind == Table::Found::Kind::NoName ? How::NotFound : How::Local);
    }
    uint32_t ip = 0;
    const bool reverse = ip_from_reverse(name, ip);
    if (reverse) {
      Name found;
      const auto it = tables_.reverse.find(ip);
      if (it != tables_.reverse.end()) found = it->second;
      if (std::any_of(interfaces_.begin(), interfaces_.end(), [&](const Interface& i) { return i.address == ip; }) && found.empty() && !tables_.zones.empty()) {
        found = tables_.zones[0].ns;
      }
      if (!found.empty()) {
        if (type == kPTR || type == kANY) m.answers.push_back({name, kPTR, kIN, 60, found});
        m.aa = c->hops == 0;
        return finish(c, kNoError, How::Local);
      }
    }
    if (c->local_only) return finish(c, kNxDomain, How::Refused);
    if (!m.rd) return finish(c, kRefused, How::Refused);
    const bool own = label_count(name) == 1 && (type == kA || type == kAAAA);
    if (own || stays_here(name)) return finish(c, kNxDomain, How::NotFound);
    if (reverse && is_private(ip)) {
      // The router may know its machines; a server on the internet doesn't and shouldn't hear about them.
      const auto up = upstreams();
      if (up.empty() || !is_private(up[0])) return finish(c, kNxDomain, How::NotFound);
    }
    if (loops_back(*c)) {
      loop_seen_ = env_.unix_time();
      return finish(c, kServFail, How::Failed);
    }
    Message q;
    q.rd = true, q.cd = m.cd, q.has_question = true, q.qname = c->target, q.qtype = type;
    q.edns = true, q.dnssec_ok = m.dnssec_ok;
    forward(q, [this, c](const Message* a, bool cached) {
      if (!a) return finish(c, kServFail, How::Failed);
      Message& r = c->m;
      r.answers.insert(r.answers.end(), a->answers.begin(), a->answers.end());
      r.authority = a->authority;
      if (c->hops == 0) r.ad = a->ad;
      const auto rc = a->rcode;
      finish(c, rc, rc == kNxDomain ? How::NotFound : rc != kNoError ? How::Failed : cached ? How::Cache : How::Upstream);
    });
    return;
  }
}

void Server::finish(const std::shared_ptr<Context>& c, uint16_t rcode, How how) {
  Message& m = c->m;
  m.rcode = rcode;
  if (!m.edns && rcode > 15) m.rcode = kServFail;
  if (c->logged && m.has_question) {
    std::string answer;
    for (const auto& r : m.answers) {
      if (r.type == m.qtype || m.qtype == kANY) {
        answer = record_text(r);
        break;
      }
    }
    if (answer.empty() && !m.answers.empty()) answer = record_text(m.answers.back());
    if (answer.empty()) answer = how == How::Failed ? "no answer" : how == How::Refused ? "not allowed" : rcode == kNxDomain ? "no such name" : "nothing of this type";
    note(c->from, m.qname, m.qtype, how, answer);
  }
  if (c->reply) c->reply({build(m, c->limit)});
}

void Server::note(uint32_t from, const Name& name, uint16_t type, How how, const std::string& answer) {
  ++totals_[static_cast<size_t>(how)];
  const int64_t t = env_.unix_time();
  if (seen_.size() < kMaxSeen || seen_.count(from)) {
    Seen& s = seen_[from];
    s.last_question = s.last_seen = t;
    ++s.questions;
    const auto it = arp_.find(from);
    if (it != arp_.end()) s.mac = it->second;
  }
  if (!config_.keep_questions) return;
  Question q;
  q.id = next_question_++, q.time = t, q.from = from, q.name = name_to_text(name), q.type = type, q.how = how, q.answer = answer.substr(0, 200);
  questions_.push_back(std::move(q));
  if (questions_.size() > kMaxQuestions) questions_.pop_front();
}

// ---------- upstream ----------

std::vector<uint32_t> Server::upstreams() const {
  std::vector<uint32_t> v;
  for (const auto& s : config_.upstreams) {
    uint32_t ip = 0;
    if (ip_from_text(s, ip)) v.push_back(ip);
  }
  if (v.empty()) v = network_servers_;
  v.erase(std::remove_if(v.begin(), v.end(), [this](uint32_t ip) {
            return std::any_of(interfaces_.begin(), interfaces_.end(), [&](const Interface& i) { return i.address == ip; });
          }), v.end());
  return v;
}

// The router asks us the very question we just asked it: it sends everything back here.
bool Server::loops_back(const Context& c) const {
  const auto up = upstreams();
  if (std::find(up.begin(), up.end(), c.from) == up.end()) return false;
  return std::any_of(pending_.begin(), pending_.end(), [&](const auto& p) { return lower(p.second->q.qname) == c.target && p.second->q.qtype == c.m.qtype; });
}

std::string Server::cache_key(const Message& q) {
  std::string k = lower(q.qname);
  put16(k, q.qtype);
  k += static_cast<char>(q.dnssec_ok << 1 | q.cd);
  return k;
}

void Server::drop_cached(const std::string& key) {
  const auto it = cache_.find(key);
  if (it == cache_.end()) return;
  cache_bytes_ -= it->second.bytes;
  cache_order_.erase(it->second.order);
  cache_.erase(it);
}

void Server::remember(const std::string& key, const Message& m) {
  if (m.rcode != kNoError && m.rcode != kNxDomain) return;
  uint32_t ttl = 86400;
  size_t bytes = 200 + 2 * key.size();
  bool soa = false;
  for (const auto* l : {&m.answers, &m.authority}) {
    for (const auto& r : *l) {
      ttl = std::min(ttl, r.ttl);
      bytes += r.name.size() + r.data.size() + sizeof(Record) + 32;
      if (r.type == kSOA && r.data.size() >= 20 && l == &m.authority) {
        soa = true;
        uint32_t minimum = 0;
        for (size_t i = r.data.size() - 4; i < r.data.size(); ++i) minimum = minimum << 8 | static_cast<uint8_t>(r.data[i]);
        ttl = std::min(ttl, minimum);
      }
    }
  }
  if (m.answers.empty() || m.rcode == kNxDomain) {
    if (!soa) return;  // RFC 2308: without an SOA "no" can't be kept
    ttl = std::min(ttl, 900u);
  }
  if (ttl == 0 || bytes > kCacheBytes / 16) return;
  drop_cached(key);
  while (!cache_order_.empty() && cache_bytes_ + bytes > kCacheBytes) drop_cached(std::string(cache_order_.front()));
  Cached c;
  c.m = m, c.at = env_.now_ms(), c.until = c.at + static_cast<int64_t>(ttl) * 1000, c.bytes = bytes;
  c.order = cache_order_.insert(cache_order_.end(), key);
  cache_bytes_ += bytes;
  cache_[key] = std::move(c);
}

void Server::forward(const Message& q, Done done) {
  const std::string key = cache_key(q);
  const auto hit = cache_.find(key);
  if (hit != cache_.end()) {
    const int64_t now = env_.now_ms();
    if (now < hit->second.until) {
      Message m = hit->second.m;
      const auto age = static_cast<uint32_t>((now - hit->second.at) / 1000);
      for (auto* l : {&m.answers, &m.authority}) for (auto& r : *l) r.ttl -= std::min(r.ttl, age);
      cache_order_.splice(cache_order_.end(), cache_order_, hit->second.order);
      return done(&m, true);
    }
    drop_cached(key);
  }
  if (!env_.sockets) {
    Message a = q;
    if (!fake_upstream || !fake_upstream(q, a)) return done(nullptr, false);
    remember(key, a);
    return done(&a, false);
  }
  const auto running = pending_.find(key);
  if (running != pending_.end()) {
    if (running->second->waiting.size() >= kMaxWaiting) return done(nullptr, false);
    running->second->waiting.push_back(std::move(done));
    return;
  }
  auto p = std::make_shared<Pending>();
  p->q = q, p->key = key, p->servers = upstreams();
  if (p->servers.empty() || pending_.size() >= kMaxPending) return done(nullptr, false);
  // After failures the second server gets its turn first.
  if (upstream_failures_ > 2 && p->servers.size() > 1) std::rotate(p->servers.begin(), p->servers.begin() + upstream_failures_ % static_cast<int>(p->servers.size()), p->servers.end());
  p->waiting.push_back(std::move(done));
  pending_[key] = p;
  send_pending(p);
}

void Server::send_pending(const std::shared_ptr<Pending>& p) {
  while (p->tries < kTries) {
    if (p->io) loop_.remove(p->io), p->io = 0;
    const uint32_t to = p->servers[p->tries++ % p->servers.size()];
    // A new socket (random port) and number every time, so nobody can guess where to send a forged answer.
    p->q.id = random16();
    p->in.clear(), p->out = build(p->q, 65535);
    p->deadline = env_.now_ms() + kTryMs;
    const int fd = socket(AF_INET, (p->tcp ? SOCK_STREAM : SOCK_DGRAM) | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) break;
    const sockaddr_in a = to_sockaddr(to, 53);
    if (connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) != 0 && errno != EINPROGRESS) {
      close(fd);
      continue;
    }
    if (p->tcp) {
      std::string framed;
      put16(framed, static_cast<uint16_t>(p->out.size()));
      p->out = framed + p->out;
    } else if (send(fd, p->out.data(), p->out.size(), 0) < 0) {
      close(fd);
      continue;
    }
    std::weak_ptr<Pending> weak = p;
    p->io = loop_.add(fd, EPOLLIN | (p->tcp ? static_cast<uint32_t>(EPOLLOUT) : 0u), [this, weak](uint32_t e) {
      if (const auto s = weak.lock()) read_pending(s, e);
    });
    if (p->io) return;
  }
  end_pending(p, nullptr);
}

void Server::read_pending(const std::shared_ptr<Pending>& p, uint32_t events) {
  const int fd = loop_.fd(p->io);
  if (fd < 0) return;
  if (p->tcp && (events & EPOLLOUT) && !p->out.empty()) {
    const ssize_t n = send(fd, p->out.data(), p->out.size(), MSG_NOSIGNAL);
    if (n < 0 && errno != EAGAIN) return send_pending(p);
    if (n > 0) p->out.erase(0, static_cast<size_t>(n));
    if (p->out.empty()) loop_.change(p->io, EPOLLIN);
  }
  if (!(events & (EPOLLIN | EPOLLERR | EPOLLHUP))) return;
  char buf[4096];
  const ssize_t n = recv(fd, buf, sizeof(buf), 0);
  if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
  if (n < 0 || (n == 0 && p->tcp)) return send_pending(p);  // refused or closed: the next server
  std::string packet(buf, static_cast<size_t>(n));
  if (p->tcp) {
    p->in += packet;
    if (p->in.size() < 2) return;
    const size_t len = static_cast<size_t>(static_cast<uint8_t>(p->in[0])) << 8 | static_cast<uint8_t>(p->in[1]);
    if (p->in.size() < 2 + len) return;
    packet = p->in.substr(2, len);
  }
  Message m;
  int questions = 0;
  const bool good = parse(reinterpret_cast<const uint8_t*>(packet.data()), packet.size(), m, &questions);
  const bool ours = packet.size() >= 12 && m.qr && m.id == p->q.id && m.has_question && lower(m.qname) == lower(p->q.qname) && m.qtype == p->q.qtype;
  if (!ours) {
    if (p->tcp) send_pending(p);
    return;  // not an answer to this question; keep waiting
  }
  if ((m.tc || !good) && !p->tcp) {
    p->tcp = true;
    if (p->tries) --p->tries;  // the same server again
    if (p->tries + 1 > kTries) p->tries = kTries - 1;
    return send_pending(p);
  }
  if (!good || (m.rcode != kNoError && m.rcode != kNxDomain)) {
    // Another server may do better. The last one's "no" is passed on.
    if (p->servers.size() > 1 && p->tries < p->servers.size()) return send_pending(p);
    return end_pending(p, good ? &m : nullptr);
  }
  remember(p->key, m);
  end_pending(p, &m);
}

void Server::end_pending(const std::shared_ptr<Pending>& p, const Message* answer) {
  if (p->io) loop_.remove(p->io), p->io = 0;
  const auto it = pending_.find(p->key);
  if (it != pending_.end() && it->second == p) pending_.erase(it);
  upstream_failures_ = answer ? 0 : upstream_failures_ + 1;
  const auto waiting = std::move(p->waiting);
  for (const auto& w : waiting) w(answer, false);
}

// ---------- machines ----------

// One byte to a port nobody uses. The system must find the hardware address first, and that is all we want.
void Server::poke(uint32_t ip) {
  if (!env_.sockets) return;
  const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0) return;
  const sockaddr_in a = to_sockaddr(ip, 9);
  (void)!sendto(fd, "", 1, 0, reinterpret_cast<const sockaddr*>(&a), sizeof(a));
  close(fd);
}

void Server::look_at_neighbours() {
  last_neighbours_ = env_.now_ms();
  const auto now = env_.neighbours();
  const bool searching = last_neighbours_ < search_end_;
  for (const auto& [ip, mac] : now) {
    const auto in = std::find_if(interfaces_.begin(), interfaces_.end(), [ip = ip](const Interface& i) { return i.contains(ip) && i.address != ip; });
    if (in == interfaces_.end() || (seen_.size() >= kMaxSeen && !seen_.count(ip))) continue;
    Seen& s = seen_[ip];
    if (s.mac != mac) s.hint.clear(), s.asked_hint = false;
    if (searching || !arp_.count(ip) || !s.last_seen) s.last_seen = env_.unix_time();
    s.mac = mac;
    if (!s.asked_hint) {
      s.asked_hint = true;
      ask_hint(ip);
    }
  }
  arp_ = now;
  follow_machines(now);
}

void Server::follow_machines(const std::map<uint32_t, std::string>& arp) {
  Config c = config_;
  bool changed = false;
  for (auto& m : c.machines) {
    if (m.mac.empty() || !m.follow) continue;
    uint32_t old = 0;
    ip_from_text(m.ip, old);
    std::vector<uint32_t> at;
    for (const auto& [ip, mac] : arp) if (mac == m.mac) at.push_back(ip);
    if (at.empty() || (at.size() == 1 && at[0] == old)) continue;
    if (std::find(at.begin(), at.end(), old) != at.end()) {
      // Two addresses. The old one may be a leftover: ask, and the system forgets it when nobody answers.
      const uint32_t other = at[0] == old ? at[1] : at[0];
      const auto s_old = seen_.find(old), s_new = seen_.find(other);
      const int64_t q_old = s_old == seen_.end() ? 0 : s_old->second.last_question, q_new = s_new == seen_.end() ? 0 : s_new->second.last_question;
      if (q_new > q_old) poke(old);
      continue;
    }
    if (at.size() > 1) continue;  // unclear which one
    // With an address that another named machine has, something is wrong. Leave it to the person.
    m.ip = ip_to_text(at[0]);
    changed = true;
    log::info("a machine moved to %s", m.ip.c_str());
  }
  if (!changed) return;
  const std::string e = apply(std::move(c), false);
  if (!e.empty()) log::warn("following a machine failed: %s", e.c_str());
}

// The router often knows how a machine calls itself.
void Server::ask_hint(uint32_t ip) {
  const auto up = upstreams();
  if (up.empty() || !is_private(up[0])) return;
  Message q;
  q.rd = true, q.has_question = true, q.qname = reverse_name(ip), q.qtype = kPTR, q.edns = true;
  forward(q, [this, ip](const Message* a, bool) {
    if (!a) return;
    for (const auto& r : a->answers) {
      if (r.type != kPTR || r.data.size() < 3) continue;
      const std::string t = name_to_text(r.data);
      seen_[ip].hint = lower(t.substr(0, t.find('.')));
      return;
    }
  });
}

std::string Server::who(uint32_t ip) const {
  if (std::any_of(interfaces_.begin(), interfaces_.end(), [&](const Interface& i) { return i.address == ip; })) return "This Zero";
  const auto s = seen_.find(ip);
  for (const auto& m : config_.machines) {
    if (m.name.empty()) continue;
    if (m.mac.empty() || s == seen_.end() || s->second.mac.empty() ? m.ip == ip_to_text(ip) : m.mac == s->second.mac) return m.name;
  }
  return s != seen_.end() && !s->second.hint.empty() ? s->second.hint : ip_to_text(ip);
}

// ---------- secondary servers ----------

void Server::queue_notify(const std::vector<std::string>& zones) {
  if (!config_.enabled || !env_.sockets) return;
  for (const auto& t : tables_.zones) {
    if (std::find(zones.begin(), zones.end(), name_to_text(t.apex)) == zones.end()) continue;
    for (const uint32_t to : t.secondaries) {
      for (size_t i = notifies_.size(); i-- > 0;) {
        if (notifies_[i].zone != t.apex || notifies_[i].to != to) continue;
        if (notifies_[i].io) loop_.remove(notifies_[i].io);
        notifies_.erase(notifies_.begin() + static_cast<long>(i));
      }
      Notify n;
      n.zone = t.apex, n.to = to;
      notifies_.push_back(n);
    }
  }
}

void Server::run_notifies() {
  const int64_t now = env_.now_ms();
  for (size_t i = notifies_.size(); i-- > 0;) {
    Notify& n = notifies_[i];
    if (now < n.next) continue;
    if (n.io) loop_.remove(n.io), n.io = 0;
    const Table* z = tables_.zone_for(n.zone);
    if (n.tries++ >= 4 || !z || z->apex != n.zone) {
      notifies_.erase(notifies_.begin() + static_cast<long>(i));
      continue;
    }
    n.next = now + 3000 * n.tries;
    n.id = random16();
    Message m;
    m.id = n.id, m.opcode = 4, m.aa = true, m.has_question = true, m.qname = n.zone, m.qtype = kSOA;
    m.answers = {z->soa()};
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    const sockaddr_in a = to_sockaddr(n.to, 53);
    const std::string p = build(m, kUdpLimit);
    if (fd < 0) continue;
    if (connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) != 0 || send(fd, p.data(), p.size(), 0) < 0) {
      close(fd);
      continue;
    }
    const uint16_t id = n.id;
    n.io = loop_.add(fd, EPOLLIN, [this, id, fd](uint32_t) {
      uint8_t buf[512];
      const ssize_t len = recv(fd, buf, sizeof(buf), 0);
      Message r;
      for (size_t k = 0; k < notifies_.size(); ++k) {
        if (notifies_[k].id != id) continue;
        if (len >= 12 && parse(buf, static_cast<size_t>(len), r) && r.qr && r.id == id) {
          loop_.remove(notifies_[k].io);
          notifies_.erase(notifies_.begin() + static_cast<long>(k));
        } else if (len < 0 && errno != EAGAIN) {
          loop_.remove(notifies_[k].io);
          notifies_[k].io = 0;  // the next try comes with the timer
        }
        return;
      }
    });
  }
}

// ---------- time ----------

void Server::tick() {
  const int64_t now = env_.now_ms();
  std::vector<std::shared_ptr<Pending>> late;
  for (const auto& [k, p] : pending_) if (now >= p->deadline) late.push_back(p);
  for (const auto& p : late) send_pending(p);

  std::vector<uint64_t> idle;
  for (const auto& [k, c] : connections_) if (now - c.last > kIdleMs) idle.push_back(k);
  for (const uint64_t k : idle) close_connection(k);

  run_notifies();
  for (int i = 0; i < 16 && !search_.empty(); ++i) {
    poke(search_.front());
    search_.pop_front();
    search_end_ = now + 3000;
  }
  // NetworkManager clears a port each time its own search for an address fails: put a fixed one back soon.
  // At the start the router's hardware address may still be unknown. Look again soon.
  const bool unknown = config_.enabled && listeners_.empty() && std::any_of(interfaces_.begin(), interfaces_.end(), [this](const Interface& i) { return i.gateway && !arp_.count(i.gateway); });
  if (now - last_networks_ >= (unknown || fixed_waiting_ ? 500 : config_.enabled && !config_.fixed.empty() ? 1000 : 3000)) refresh_networks();
  if (now - last_neighbours_ >= (now < search_end_ ? 500 : 5000)) look_at_neighbours();
}

// ---------- the app's requests ----------

json Server::status() {
  json nets = json::array();
  const auto up = upstreams();
  for (const auto& i : interfaces_) {
    json n = {{"iface", i.name}, {"wifi", i.wifi}, {"address", ip_to_text(i.address)}, {"subnet", subnet_text(i)}, {"gateway", gateway_mac(i)},
              {"router", i.gateway ? ip_to_text(i.gateway) : ""}, {"known", !i.gateway || arp_.count(i.gateway) > 0}, {"agreed", agreed(i)}};
    const auto l = std::find_if(listeners_.begin(), listeners_.end(), [&](const Listener& x) { return x.net == i; });
    n["serving"] = l != listeners_.end() && (l->udp || !env_.sockets);
    n["error"] = l == listeners_.end() ? "" : l->error;
    if (l != listeners_.end() && l->udp) n["agreed"] = true;
    nets.push_back(n);
  }
  for (const auto& p : idle_ports_) {
    const auto fixed = std::find_if(config_.fixed.begin(), config_.fixed.end(), [&](const Fixed& f) { return f.iface == p.name; });
    const auto error = fixed_error_.find(p.name);
    const bool chosen = std::any_of(config_.networks.begin(), config_.networks.end(), [&](const Network& n) { return n.iface == p.name && n.subnet == kAnySubnet; });
    nets.push_back({{"iface", p.name}, {"wifi", false}, {"address", ""}, {"subnet", kAnySubnet}, {"gateway", ""}, {"router", ""}, {"known", true},
                    {"agreed", chosen || fixed != config_.fixed.end()}, {"serving", false}, {"error", error == fixed_error_.end() ? "" : error->second}, {"idle", p.state}});
  }
  json servers = json::array(), network = json::array();
  for (const uint32_t ip : up) servers.push_back(ip_to_text(ip));
  for (const uint32_t ip : network_servers_) network.push_back(ip_to_text(ip));
  const auto count = [this](How h) { return totals_[static_cast<size_t>(h)]; };
  uint64_t all = 0;
  for (const uint64_t t : totals_) all += t;
  return {{"ok", true}, {"version", ZONEKEEPER_VERSION}, {"enabled", config_.enabled}, {"revision", config_.revision}, {"networks", nets},
          {"upstreams", servers}, {"network_servers", network}, {"upstream_failures", upstream_failures_},
          {"loop", loop_seen_ != 0 && env_.unix_time() - loop_seen_ < 300}, {"searching", !search_.empty() || env_.now_ms() < search_end_},
          {"since", started_}, {"cached", cache_.size()},
          {"totals", {{"all", all}, {"local", count(How::Local)}, {"cache", count(How::Cache)}, {"upstream", count(How::Upstream)},
                      {"not_found", count(How::NotFound)}, {"refused", count(How::Refused)}, {"failed", count(How::Failed)}}}};
}

json Server::machines() {
  json out = json::array();
  std::set<std::string> done;
  const auto row = [&](uint32_t ip, const Seen* s, const Machine* m) {
    out.push_back({{"ip", m && !(s && s->mac == m->mac) ? m->ip : ip_to_text(ip)}, {"mac", m ? m->mac : s ? s->mac : ""}, {"hint", s ? s->hint : ""},
                   {"last_question", s ? s->last_question : 0}, {"last_seen", s ? s->last_seen : 0}, {"questions", s ? s->questions : 0},
                   {"name", m ? m->name : ""}, {"zone", m ? m->zone : ""}, {"follow", m ? m->follow : true}, {"saved", m != nullptr},
                   {"answers", !m || m->answers == Answers::All ? "all" : m->answers == Answers::LocalOnly ? "local" : "none"}});
  };
  for (const auto& m : config_.machines) {
    // The saved address first, else the place where its hardware address was seen last.
    uint32_t ip = 0;
    ip_from_text(m.ip, ip);
    auto s = seen_.find(ip);
    if (!m.mac.empty() && (s == seen_.end() || (!s->second.mac.empty() && s->second.mac != m.mac))) {
      s = seen_.end();
      for (auto k = seen_.begin(); k != seen_.end(); ++k) if (k->second.mac == m.mac && (s == seen_.end() || k->second.last_seen > s->second.last_seen)) s = k;
    }
    row(s == seen_.end() ? ip : s->first, s == seen_.end() ? nullptr : &s->second, &m);
    if (!m.mac.empty()) done.insert(m.mac);
    done.insert(m.ip);
  }
  for (const auto& [ip, s] : seen_) {
    if (std::any_of(interfaces_.begin(), interfaces_.end(), [ip = ip](const Interface& i) { return i.address == ip; })) continue;
    if (done.count(ip_to_text(ip)) || (!s.mac.empty() && done.count(s.mac))) continue;
    row(ip, &s, nullptr);
  }
  return {{"ok", true}, {"machines", out}, {"now", env_.unix_time()}, {"searching", !search_.empty() || env_.now_ms() < search_end_}};
}

json Server::questions(int64_t after) const {
  static const char* const kHow[] = {"local", "cache", "upstream", "not_found", "refused", "failed"};
  json out = json::array();
  for (const auto& q : questions_) {
    if (q.id <= after) continue;
    out.push_back({{"id", q.id}, {"time", q.time}, {"from", ip_to_text(q.from)}, {"who", who(q.from)}, {"name", q.name}, {"type", type_name(q.type)},
                   {"how", kHow[static_cast<size_t>(q.how)]}, {"answer", q.answer}});
  }
  return {{"ok", true}, {"questions", out}, {"now", env_.unix_time()}};
}

void Server::request(const json& r, std::function<void(json)> reply) {
  const auto fail = [&reply](const std::string& e) { reply({{"ok", false}, {"error", e}}); };
  try {
    const std::string what = r.value("do", "");
    if (what == "status") return reply(status());
    if (what == "config") return reply({{"ok", true}, {"config", to_json(config_)}});
    if (what == "machines") return reply(machines());
    if (what == "questions") return reply(questions(r.value("after", int64_t{0})));
    if (what == "set") {
      Config c = from_json(r.at("config"));
      if (c.revision != config_.revision) return reply({{"ok", false}, {"stale", true}, {"error", "The settings changed in the meantime"}});
      const std::string e = apply(std::move(c), true);
      if (!e.empty()) return fail(e);
      return reply({{"ok", true}, {"config", to_json(config_)}});
    }
    if (what == "search") {
      search_.clear();
      for (const auto& i : interfaces_) {
        if (i.prefix < 22) continue;  // too many addresses to try
        for (uint32_t ip = (i.address & i.mask()) + 1; ip < (i.address | ~i.mask()); ++ip) if (ip != i.address) search_.push_back(ip);
      }
      search_end_ = env_.now_ms() + 3000;
      return reply({{"ok", true}, {"addresses", search_.size()}});
    }
    if (what == "clear_cache") {
      rebuild();
      return reply({{"ok", true}});
    }
    if (what == "export") {
      const uint32_t here = interfaces_.empty() ? 0 : interfaces_[0].address;
      return reply({{"ok", true}, {"text", zone_file(config_, r.value("zone", ""), here)}});
    }
    if (what == "lookup") {
      Message q;
      if (!name_from_text(r.value("name", ""), q.qname)) return fail("This is not a name");
      q.qtype = type_from_name(r.value("type", "A"));
      if (!q.qtype || q.qtype == kAXFR || q.qtype == kIXFR) return fail("This record type can't be tested");
      auto c = std::make_shared<Context>();
      c->here = interfaces_.empty() ? 0 : interfaces_[0].address;
      c->from = 0, c->tcp = true, c->limit = 65535, c->logged = false;
      c->target = lower(q.qname);
      c->m.qr = true, c->m.rd = true, c->m.ra = true, c->m.has_question = true, c->m.qname = q.qname, c->m.qtype = q.qtype;
      const int64_t start = env_.now_ms();
      c->reply = [this, c_weak = std::weak_ptr<Context>(c), reply, start](std::vector<std::string>) {
        const auto k = c_weak.lock();
        if (!k) return;
        json list = json::array();
        for (const auto& a : k->m.answers) list.push_back({{"name", name_to_text(a.name)}, {"type", type_name(a.type)}, {"ttl", a.ttl}, {"value", record_text(a)}});
        reply({{"ok", true}, {"rcode", k->m.rcode}, {"own", k->m.aa}, {"ms", env_.now_ms() - start}, {"answers", list}});
      };
      return resolve(c);
    }
    fail("Unknown request");
  } catch (const std::exception& e) {
    fail(std::string("The request could not be read: ") + e.what());
  }
}

}  // namespace zonekeeper::dns
