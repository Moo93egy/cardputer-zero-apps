// The slave roles: a Modbus TCP server and a Modbus RTU slave over the same register memory.
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <map>
#include <thread>

#include "modbus/engines.h"
#include "modbus/serial.h"
#include "net/net.h"

namespace fieldrack::modbus {

using namespace sim;

namespace {

class Slave : public Engine {
 public:
  explicit Slave(const Profile& p) : p_(p) {
    for (const auto& s : p_.signals) {
      mem_.list(s);
      mem_.write(s, s.value);
    }
  }
  ~Slave() override { if (wake_ >= 0) ::close(wake_); }

  std::string start() override {
    wake_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (const std::string e = open(); !e.empty()) return shut(), e;
    t0_ = now_ms();
    tick();
    running_ = true;
    thread_ = std::thread([this] { loop(); });
    return "";
  }

  void stop() override {
    if (!running_.exchange(false)) return;
    const uint64_t one = 1;
    (void)!write(wake_, &one, 8);
    thread_.join();
    shut();
    log.add("Stopped");
  }

  std::vector<Value> values() const override {
    std::lock_guard<std::mutex> l(m_);
    std::vector<Value> v;
    for (const auto& s : p_.signals) v.push_back({mem_.read(s), true, ""});
    return v;
  }

  std::string set_value(size_t i, double v) override {
    std::lock_guard<std::mutex> l(m_);
    if (i >= p_.signals.size()) return "No such signal";
    p_.signals[i].wave = Wave::Manual;
    mem_.write(p_.signals[i], v);
    return "";
  }
  bool can_set(size_t i) const override { return i < p_.signals.size(); }
  void set_signals(const std::vector<Signal>& signals, const std::vector<int>& from) override {
    std::lock_guard<std::mutex> l(m_);
    p_.signals = signals;
    mem_.unlist();
    for (size_t i = 0; i < signals.size(); ++i) {
      mem_.list(signals[i]);
      if (from[i] < 0) mem_.write(signals[i], signals[i].value);
    }
  }

  std::vector<std::string> faults() const override {
    return {"None", "Don't answer", "Answer: device busy (6)", "Answer: device failure (4)", "Answer: illegal address (2)"};
  }
  int fault() const override { return fault_; }
  void set_fault(int f) override {
    fault_ = f;
    log.add("Fault: " + faults()[static_cast<size_t>(f)]);
  }

 protected:
  virtual std::string open() = 0;
  virtual void shut() = 0;
  virtual void loop() = 0;

  // Moves the automatic signals. Called at least every 50 ms.
  void tick() {
    const double t = static_cast<double>(now_ms() - t0_) / 1000.0;
    std::lock_guard<std::mutex> l(m_);
    for (size_t i = 0; i < p_.signals.size(); ++i)
      if (p_.signals[i].wave != Wave::Manual) mem_.write(p_.signals[i], wave_value(p_.signals[i], t, static_cast<unsigned>(i) + 1));
  }

  // The answer to one request, or nothing when the slave stays silent.
  Bytes reply(const std::string& who, const Bytes& pdu) {
    std::string wrote;
    Bytes out;
    {
      std::lock_guard<std::mutex> l(m_);
      ++requests_;
      last_ = now_ms();
      const int f = fault_;
      if (f == 1) return {};
      if (f > 1) out = exception(pdu[0], static_cast<uint8_t>(f == 2 ? kBusy : f == 3 ? kDeviceFailure : kIllegalAddress));
      else out = answer(mem_, pdu, !p_.allow_unlisted, &wrote);
      if (!out.empty() && out[0] & 0x80) ++exceptions_;
      if (!wrote.empty()) ++writes_;
    }
    if (!wrote.empty()) log.add(who + " wrote " + wrote);
    if (!out.empty() && out[0] & 0x80) {
      // The same mistake is often polled many times a second: write each one down once.
      const std::string what = who + ": " + function_name(pdu[0]) + (pdu.size() >= 5 ? " at " + std::to_string(pdu[1] << 8 | pdu[2]) + " x" + std::to_string(pdu[3] << 8 | pdu[4]) : "") +
                               " -> " + exception_text(out[1]);
      if (what != last_error_) log.add(what);
      last_error_ = what;
    }
    return out;
  }

  Profile p_;
  mutable std::mutex m_;
  Memory mem_;
  int wake_ = -1;
  std::atomic<bool> running_{false};
  std::atomic<int> fault_{0};
  std::thread thread_;
  int64_t t0_ = 0;
  uint64_t requests_ = 0, exceptions_ = 0, writes_ = 0;
  int64_t last_ = 0;
  std::string last_error_;
};

// ---------- TCP ----------

class TcpServer : public Slave {
 public:
  using Slave::Slave;

  Status status() const override {
    std::lock_guard<std::mutex> l(m_);
    Status s;
    const bool busy = last_ && now_ms() - last_ < 5000;
    s.level = clients_.empty() ? Status::Level::Waiting : busy ? Status::Level::Ok : Status::Level::Warning;
    s.text = clients_.empty() ? "Waiting for a client" : std::to_string(clients_.size()) + (clients_.size() == 1 ? " client" : " clients") + (busy ? "" : ", no requests");
    s.details = {"Listening on " + where_, "Requests answered: " + std::to_string(requests_), "Error answers: " + std::to_string(exceptions_),
                 "Writes received: " + std::to_string(writes_)};
    for (const auto& [fd, c] : clients_) s.details.push_back("Client " + c.name + ", " + std::to_string(c.requests) + " requests");
    return s;
  }

 protected:
  struct Client {
    std::string name;
    Bytes in, out;
    uint64_t requests = 0;
    struct Due { int64_t at; Bytes frame; };
    std::deque<Due> due;  // answers held back by the delay setting
  };

  std::string open() override {
    const std::string iface = net::resolve(p_.iface);
    if (iface.empty()) return "This device has no Ethernet port";
    uint32_t ip = 0;
    parse_ip(p_.ip, ip);
    if (p_.set_ip)
      if (const std::string e = address_.add(iface, ip, p_.prefix); !e.empty()) return e;
    listen_ = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (listen_ < 0) return std::string("Socket: ") + strerror(errno);
    const int one = 1;
    setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (const std::string e = net::bind_to(listen_, iface); !e.empty()) return e;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(p_.port));
    if (bind(listen_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || listen(listen_, 8) != 0)
      return errno == EACCES ? "No permission for port " + std::to_string(p_.port) + ". Reinstall the package, or use a port above 1023"
                             : "Port " + std::to_string(p_.port) + ": " + strerror(errno);
    std::string shown = p_.set_ip ? p_.ip : "";
    net::Interface i;
    if (shown.empty() && net::find(iface, i) && !i.addresses.empty()) shown = ip_text(i.addresses.front().ip);
    if (shown.empty()) shown = iface;
    where_ = shown + ":" + std::to_string(p_.port) + (p_.any_unit ? ", any unit ID" : ", unit ID " + std::to_string(p_.unit));
    log.add("Listening on " + where_);
    return "";
  }

  void shut() override {
    std::lock_guard<std::mutex> l(m_);
    for (const auto& [fd, c] : clients_) ::close(fd);
    clients_.clear();
    if (listen_ >= 0) ::close(listen_);
    listen_ = -1;
    address_.remove();
  }

  void loop() override {
    int64_t next_check = 0;
    while (running_) {
      const int64_t now = now_ms();
      std::vector<pollfd> fds{{wake_, POLLIN, 0}, {listen_, POLLIN, 0}};
      int wait = 50;
      for (auto& [fd, c] : clients_) {
        while (!c.due.empty() && c.due.front().at <= now) {
          c.out.insert(c.out.end(), c.due.front().frame.begin(), c.due.front().frame.end());
          c.due.pop_front();
        }
        if (!c.due.empty()) wait = std::min(wait, static_cast<int>(c.due.front().at - now));
        // A client that doesn't read its answers gets no new ones.
        fds.push_back({fd, static_cast<short>((c.out.size() < 65536 && c.due.size() < 64 ? POLLIN : 0) | (c.out.empty() ? 0 : POLLOUT)), 0});
      }
      poll(fds.data(), fds.size(), wait);
      if (!running_) return;
      tick();
      if (now >= next_check) {
        address_.keep();
        next_check = now + 1000;
      }
      if (fds[1].revents & POLLIN) accept_one();
      for (size_t i = 2; i < fds.size(); ++i)
        if (fds[i].revents && !serve(fds[i].fd, fds[i].revents)) drop(fds[i].fd);
    }
  }

  void accept_one() {
    sockaddr_in a{};
    socklen_t n = sizeof a;
    const int fd = accept4(listen_, reinterpret_cast<sockaddr*>(&a), &n, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) return;
    if (clients_.size() >= 16) {
      ::close(fd);
      log.add("Refused a 17th client");
      return;
    }
    const int one = 1, idle = 30, every = 10, tries = 3;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);  // notices a pulled cable
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof idle);
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &every, sizeof every);
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &tries, sizeof tries);
    Client c;
    c.name = ip_text(ntohl(a.sin_addr.s_addr));
    log.add("Client " + c.name + " connected");
    std::lock_guard<std::mutex> l(m_);
    clients_[fd] = std::move(c);
  }

  void drop(int fd) {
    log.add("Client " + clients_[fd].name + " disconnected");
    std::lock_guard<std::mutex> l(m_);
    ::close(fd);
    clients_.erase(fd);
  }

  bool serve(int fd, short events) {
    Client& c = clients_[fd];
    if (events & POLLIN) {
      uint8_t buf[2048];
      const ssize_t n = recv(fd, buf, sizeof buf, 0);
      if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) return false;
      if (n > 0) c.in.insert(c.in.end(), buf, buf + n);
      while (c.in.size() >= 8) {
        Reader r(c.in);
        const uint16_t tid = r.u16(), proto = r.u16(), len = r.u16();
        const uint8_t unit = r.u8();
        if (proto != 0 || len < 2 || len > kMaxPdu + 1) {
          log.add("Client " + c.name + " sent something that isn't Modbus TCP");
          return false;
        }
        if (c.in.size() < 6u + len) break;
        const Bytes pdu(c.in.begin() + 7, c.in.begin() + 6 + len);
        c.in.erase(c.in.begin(), c.in.begin() + 6 + len);
        {
          std::lock_guard<std::mutex> l(m_);
          ++c.requests;
        }
        // 255 (and 0) address the server itself when there is no gateway behind it.
        const bool mine = p_.any_unit || unit == p_.unit || unit == 255 || unit == 0;
        const Bytes out = mine ? reply(c.name, pdu) : exception(pdu[0], kGatewayTarget);
        if (!mine && unit != last_foreign_) log.add(c.name + " asked for unit ID " + std::to_string(unit) + ", this is " + std::to_string(p_.unit));
        if (!mine) last_foreign_ = unit;
        if (!out.empty()) c.due.push_back({now_ms() + p_.delay_ms, tcp_frame(tid, unit, out)});
      }
      const int64_t now = now_ms();
      while (!c.due.empty() && c.due.front().at <= now) {
        c.out.insert(c.out.end(), c.due.front().frame.begin(), c.due.front().frame.end());
        c.due.pop_front();
      }
    }
    if (!c.out.empty()) {
      const ssize_t n = send(fd, c.out.data(), c.out.size(), MSG_NOSIGNAL);
      if (n < 0 && errno != EAGAIN && errno != EINTR) return false;
      if (n > 0) c.out.erase(c.out.begin(), c.out.begin() + n);
    }
    return (events & (POLLHUP | POLLERR | POLLNVAL)) == 0 || (events & POLLIN);
  }

  net::TemporaryAddress address_;
  int listen_ = -1;
  int last_foreign_ = -1;
  std::map<int, Client> clients_;
  std::string where_;
};

// ---------- RTU ----------

class RtuSlave : public Slave {
 public:
  using Slave::Slave;

  Status status() const override {
    std::lock_guard<std::mutex> l(m_);
    Status s;
    const int64_t now = now_ms();
    const bool busy = last_ && now - last_ < 5000, traffic = seen_ && now - seen_ < 5000;
    s.level = lost_ ? Status::Level::Error : busy ? Status::Level::Ok : traffic ? Status::Level::Warning : Status::Level::Waiting;
    s.text = lost_ ? "The serial adapter is gone" : busy ? "Answering a master" : traffic ? "Traffic, but not for ID " + std::to_string(p_.unit) : "Waiting for a master";
    s.details = {"Port " + where_, "Requests answered: " + std::to_string(requests_), "Error answers: " + std::to_string(exceptions_),
                 "Writes received: " + std::to_string(writes_), "Frames for other IDs: " + std::to_string(others_),
                 "Damaged bytes skipped: " + std::to_string(garbage_)};
    return s;
  }

 protected:
  std::string open() override {
    std::string path, error;
    fd_ = open_serial(p_, path, error);
    if (fd_ < 0) return error;
    where_ = path + " " + std::to_string(p_.baud) + " 8" + p_.parity + std::to_string(p_.stop_bits);
    log.add("Slave ID " + std::to_string(p_.unit) + " on " + where_);
    return "";
  }
  void shut() override {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
  }

  void loop() override {
    Bytes in;
    // USB adapters deliver bytes in lumps up to 16 ms apart, so a pause only ends a frame after a while.
    const int64_t gap = std::max(25, frame_gap_us(p_.baud) / 1000 + 20);
    int64_t last_rx = 0;
    while (running_) {
      pollfd f[2] = {{wake_, POLLIN, 0}, {fd_, POLLIN, 0}};
      poll(f, 2, in.empty() ? 50 : 5);
      if (!running_) return;
      tick();
      if (f[1].revents & (POLLHUP | POLLERR | POLLNVAL)) {
        log.add("The serial adapter was unplugged");
        std::lock_guard<std::mutex> l(m_);
        lost_ = true;
        return;
      }
      if (f[1].revents & POLLIN) {
        uint8_t buf[512];
        const ssize_t n = read(fd_, buf, sizeof buf);
        if (n > 0) {
          in.insert(in.end(), buf, buf + n);
          last_rx = now_ms();
          std::lock_guard<std::mutex> l(m_);
          seen_ = last_rx;
        }
      } else if (!in.empty() && now_ms() - last_rx > gap) {
        std::lock_guard<std::mutex> l(m_);
        garbage_ += in.size();
        in.clear();
      }
      parse(in);
    }
  }

  // Finds whole frames by their length and checksum. Other slaves' answers pass on the same wires,
  // so a frame may be a request or an answer.
  void parse(Bytes& in) {
    while (in.size() >= 4) {
      const auto whole = [&](bool request) {
        const int n = rtu_length(in.data(), in.size(), request);
        return n > 0 && in.size() >= static_cast<size_t>(n) && crc16(in.data(), static_cast<size_t>(n)) == 0 ? n : 0;
      };
      const int req = whole(true), ans = req ? 0 : whole(false);
      if (const int n = req ? req : ans) {
        const Bytes frame(in.begin(), in.begin() + n);
        in.erase(in.begin(), in.begin() + n);
        if (req) handle(frame);
        continue;
      }
      // An unknown function that is addressed to us gets its exception when the bytes check out.
      if (rtu_length(in.data(), in.size(), true) < 0 && crc16(in.data(), in.size()) == 0) {
        handle(in);
        in.clear();
        return;
      }
      if (in.size() < 256) return;  // more bytes may complete it
      std::lock_guard<std::mutex> l(m_);
      in.erase(in.begin());
      ++garbage_;
    }
  }

  void handle(const Bytes& frame) {
    const uint8_t unit = frame[0];
    if (unit != p_.unit && unit != 0) {
      std::lock_guard<std::mutex> l(m_);
      ++others_;
      return;
    }
    const Bytes pdu(frame.begin() + 1, frame.end() - 2);
    const Bytes out = reply("Master", pdu);
    if (unit == 0 || out.empty()) return;  // broadcasts are never answered
    const int wait_us = std::max(frame_gap_us(p_.baud), p_.delay_ms * 1000);
    usleep(static_cast<useconds_t>(wait_us));
    const Bytes tx = rtu_frame(static_cast<uint8_t>(p_.unit), out);
    for (size_t at = 0; at < tx.size();) {
      const ssize_t n = write(fd_, tx.data() + at, tx.size() - at);
      if (n > 0) at += static_cast<size_t>(n);
      else if (errno == EAGAIN || errno == EINTR) usleep(1000);
      else return;
    }
  }

  int fd_ = -1;
  bool lost_ = false;
  uint64_t others_ = 0, garbage_ = 0;
  int64_t seen_ = 0;
  std::string where_;
};

}  // namespace

std::unique_ptr<Engine> make_slave(const Profile& p) {
  if (p.role == Role::RtuSlave) return std::make_unique<RtuSlave>(p);
  return std::make_unique<TcpServer>(p);
}

}  // namespace fieldrack::modbus
