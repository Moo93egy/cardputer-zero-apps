// The master roles: polls the signals of a Modbus TCP server or an RTU slave, and writes when allowed.
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstring>
#include <thread>

#include "modbus/engines.h"
#include "modbus/serial.h"
#include "net/net.h"

namespace fieldrack::modbus {

using namespace sim;

namespace {

class TcpLink : public Link {
 public:
  explicit TcpLink(const Profile& p) : p_(p) {}
  ~TcpLink() override { TcpLink::close(); }
  std::string name() const override { return p_.server_ip + ":" + std::to_string(p_.port); }
  bool is_open() const override { return fd_ >= 0; }
  void close() override {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
  }

  std::string open() override {
    close();
    const std::string iface = net::resolve(p_.iface);
    fd_ = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd_ < 0) return strerror(errno);
    std::string e = net::bind_to(fd_, iface);
    uint32_t ip = 0;
    parse_ip(p_.server_ip, ip);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(p_.port));
    a.sin_addr.s_addr = htonl(ip);
    if (e.empty() && connect(fd_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
      if (errno == EINPROGRESS) {
        pollfd f{fd_, POLLOUT, 0};
        int err = 0;
        socklen_t n = sizeof err;
        if (poll(&f, 1, p_.timeout_ms) <= 0) e = "No answer from " + name();
        else if (getsockopt(fd_, SOL_SOCKET, SO_ERROR, &err, &n) == 0 && err)
          e = err == ECONNREFUSED ? name() + " refuses the connection" : name() + ": " + strerror(err);
      } else {
        e = errno == ENETUNREACH ? "No route to " + p_.server_ip + ": check the port's IP address" : name() + ": " + strerror(errno);
      }
    }
    if (!e.empty()) return close(), e;
    const int one = 1;
    setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    return "";
  }

  std::string transact(int unit, const Bytes& request, Bytes& answer) override {
    const uint16_t tid = ++tid_;
    const Bytes tx = tcp_frame(tid, static_cast<uint8_t>(unit), request);
    if (send(fd_, tx.data(), tx.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(tx.size())) return close(), "The connection was lost";
    const int64_t end = now_ms() + p_.timeout_ms;
    Bytes in;
    for (;;) {
      while (in.size() >= 7) {
        Reader r(in);
        const uint16_t got = r.u16(), proto = r.u16(), len = r.u16();
        const uint8_t from = r.u8();
        if (proto != 0 || len < 2 || len > kMaxPdu + 1) return close(), "The answer isn't Modbus TCP";
        if (in.size() < 6u + len) break;
        const Bytes pdu(in.begin() + 7, in.begin() + 6 + len);
        in.erase(in.begin(), in.begin() + 6 + len);
        if (got != tid) continue;  // a late answer to an earlier request
        if (from != unit) return "The answer came from device ID " + std::to_string(from);
        answer = pdu;
        return "";
      }
      const int64_t left = end - now_ms();
      pollfd f{fd_, POLLIN, 0};
      if (left <= 0 || poll(&f, 1, static_cast<int>(left)) <= 0) return "No answer in time";
      uint8_t buf[600];
      const ssize_t n = recv(fd_, buf, sizeof buf, 0);
      if (n == 0) return close(), "The server closed the connection";
      if (n < 0 && errno != EAGAIN && errno != EINTR) return close(), "The connection was lost";
      if (n > 0) in.insert(in.end(), buf, buf + n);
    }
  }

 private:
  Profile p_;
  int fd_ = -1;
  uint16_t tid_ = 0;
};

class RtuLink : public Link {
 public:
  explicit RtuLink(const Profile& p) : p_(p) {}
  ~RtuLink() override { RtuLink::close(); }
  std::string name() const override { return path_.empty() ? "the serial line" : path_; }
  bool is_open() const override { return fd_ >= 0; }
  void close() override {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
  }
  std::string open() override {
    close();
    std::string e;
    fd_ = open_serial(p_, path_, e);
    return fd_ < 0 ? e : "";
  }

  std::string transact(int unit, const Bytes& request, Bytes& answer) override {
    usleep(static_cast<useconds_t>(frame_gap_us(p_.baud)));
    tcflush(fd_, TCIFLUSH);
    const Bytes tx = rtu_frame(static_cast<uint8_t>(unit), request);
    for (size_t at = 0; at < tx.size();) {
      const ssize_t n = write(fd_, tx.data() + at, tx.size() - at);
      if (n > 0) at += static_cast<size_t>(n);
      else if (n < 0 && errno != EAGAIN && errno != EINTR) return close(), "The serial adapter is gone";
      else usleep(1000);
    }
    // The timeout starts when the last byte is on the wire.
    const int64_t end = now_ms() + p_.timeout_ms + static_cast<int64_t>(tx.size()) * 11000 / p_.baud;
    Bytes in;
    bool echo_possible = true;  // some two-wire adapters hear what they send
    for (;;) {
      if (echo_possible && in.size() >= tx.size() && std::equal(tx.begin(), tx.end(), in.begin())) {
        // FC 5, 6 and 22 are answered with the same bytes, so an echo looks like the answer; then
        // only drop it when a second copy follows.
        const bool same_answer = request[0] == 5 || request[0] == 6 || request[0] == 22 || request[0] == 8;
        if (!same_answer || in.size() >= 2 * tx.size()) in.erase(in.begin(), in.begin() + static_cast<long>(tx.size()));
        if (!same_answer) echo_possible = false;
      }
      const int n = rtu_length(in.data(), in.size(), false);
      if (n > 0 && in.size() >= static_cast<size_t>(n)) {
        if (crc16(in.data(), static_cast<size_t>(n)) != 0) return "Damaged answer (checksum). Check speed, parity and wiring";
        if (in[0] != unit) return "The answer came from ID " + std::to_string(in[0]);
        answer.assign(in.begin() + 1, in.begin() + n - 2);
        return "";
      }
      if (n < 0) return "Damaged answer. Check speed, parity and wiring";
      const int64_t left = end - now_ms();
      pollfd f{fd_, POLLIN, 0};
      if (left <= 0 || poll(&f, 1, static_cast<int>(left)) <= 0) return in.empty() ? "No answer in time" : "Only part of an answer arrived";
      if (f.revents & (POLLHUP | POLLERR | POLLNVAL)) return close(), "The serial adapter is gone";
      uint8_t buf[300];
      const ssize_t got = read(fd_, buf, sizeof buf);
      if (got > 0) in.insert(in.end(), buf, buf + got);
    }
  }

 private:
  Profile p_;
  std::string path_;
  int fd_ = -1;
};

class Master : public Engine {
 public:
  explicit Master(const Profile& p) : p_(p), link_(make_link(p)), blocks_(plan(p.signals)), values_(p.signals.size()) {
    for (auto& v : values_) v.error = "Not read yet";
  }

  std::string start() override {
    if (p_.role == Role::TcpClient && p_.set_ip) {
      const std::string iface = net::resolve(p_.iface);
      if (iface.empty()) return "This device has no Ethernet port";
      uint32_t ip = 0;
      parse_ip(p_.ip, ip);
      if (const std::string e = address_.add(iface, ip, p_.prefix); !e.empty()) return e;
    }
    if (p_.role == Role::RtuMaster)  // a missing adapter is worth saying at once
      if (const std::string e = link_->open(); !e.empty()) return e;
    running_ = true;
    log.add("Polling " + link_->name() + ", ID " + std::to_string(p_.unit) + ", every " + std::to_string(p_.poll_ms) + " ms. Writing is off");
    thread_ = std::thread([this] { loop(); });
    return "";
  }

  void stop() override {
    if (!running_.exchange(false)) return;
    {
      std::lock_guard<std::mutex> l(m_);
      queue_.clear();
    }
    cv_.notify_all();
    thread_.join();
    link_->close();
    address_.remove();
    log.add("Stopped");
  }

  Status status() const override {
    std::lock_guard<std::mutex> l(m_);
    Status s;
    s.level = !connected_ ? Status::Level::Error : bad_blocks_ ? Status::Level::Warning : polls_ ? Status::Level::Ok : Status::Level::Waiting;
    s.text = !connected_ ? (error_.empty() ? "Connecting to " + link_->name() : error_)
                         : bad_blocks_ ? std::to_string(bad_blocks_) + " of " + std::to_string(blocks_.size()) + " reads fail: " + error_
                                       : "Reading " + link_->name();
    char t[64];
    snprintf(t, sizeof t, "Answer time: %.1f ms average, %.1f ms longest", ok_ ? total_ms_ / static_cast<double>(ok_) : 0.0, max_ms_);
    s.details = {"Device " + link_->name() + ", ID " + std::to_string(p_.unit), "Rounds: " + std::to_string(polls_), "Requests: " + std::to_string(ok_ + failed_),
                 "Failed: " + std::to_string(failed_), t, "Writes sent: " + std::to_string(writes_sent_), "Requests per round: " + std::to_string(blocks_.size())};
    return s;
  }

  std::vector<Value> values() const override {
    std::lock_guard<std::mutex> l(m_);
    return values_;
  }
  bool can_set(size_t i) const override {
    return i < p_.signals.size() && (p_.signals[i].area == Area::Coil || p_.signals[i].area == Area::Holding);
  }
  bool writes_on() const override { return writes_; }
  void set_writes(bool on) override {
    std::lock_guard<std::mutex> l(m_);
    if (writes_ == on) return;
    writes_ = on;
    queue_.clear();
    t0_ = now_ms();
    log.add(on ? "Writing switched on" : "Writing switched off");
  }
  std::string set_value(size_t i, double v) override {
    if (!can_set(i)) return "This is a read-only address";
    std::lock_guard<std::mutex> l(m_);
    if (!writes_) return "Writing is off";
    if (!connected_) return "Not connected";
    if (queue_.size() >= 50) return "Still sending earlier writes";
    p_.signals[i].wave = Wave::Manual;
    queue_.push_back({i, v});
    cv_.notify_all();
    return "";
  }
  void set_signals(const std::vector<Signal>& signals, const std::vector<int>& from) override {
    // The thread reads the list without a lock, so it pauses. The connection stays open.
    set_writes(false);
    const bool was = running_.exchange(false);
    cv_.notify_all();
    if (was) thread_.join();
    {
      std::lock_guard<std::mutex> l(m_);
      std::vector<Value> v(signals.size());
      for (size_t i = 0; i < v.size(); ++i)
        if (from[i] >= 0) v[i] = values_[static_cast<size_t>(from[i])];
        else v[i].error = "Not read yet";
      values_ = std::move(v);
      p_.signals = signals;
      blocks_ = plan(signals);
      bad_blocks_ = 0;
    }
    if (!was) return;
    running_ = true;
    thread_ = std::thread([this] { loop(); });
  }

 private:
  struct Write {
    size_t signal;
    double value;
  };

  std::string ask(const Bytes& request, Bytes& answer) {
    const auto t = std::chrono::steady_clock::now();
    const std::string e = link_->transact(p_.unit, request, answer);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    std::lock_guard<std::mutex> l(m_);
    if (e.empty()) {
      ++ok_;
      total_ms_ += ms;
      max_ms_ = std::max(max_ms_, ms);
    } else {
      ++failed_;
    }
    return e;
  }

  void write_one(const Write& w, bool by_hand) {
    const Signal& s = p_.signals[w.signal];
    Bytes request = write_request(s, w.value), answer;
    std::string e = ask(request, answer);
    if (e.empty() && request[0] == 22 && answer == exception(22, kIllegalFunction)) {
      // No Mask Write: read the register, change the bit, write it back.
      Block b{s.area, s.address, 1, {}};
      Bytes data;
      e = ask(read_request(b), answer);
      if (e.empty()) e = read_answer(b, answer, data);
      if (e.empty()) {
        encode(s, w.value, data.data());
        request = Writer().u8(6).u16(static_cast<unsigned>(s.address)).bytes(data).b;
        e = ask(request, answer);
      }
    }
    if (e.empty()) e = check_answer(request, answer);
    {
      std::lock_guard<std::mutex> l(m_);
      if (e.empty()) ++writes_sent_;
    }
    if (by_hand || !e.empty()) log.add((e.empty() ? "Wrote " : "Could not write ") + s.name + " = " + value_text(s, w.value) + (e.empty() ? "" : ": " + e));
  }

  bool moves(size_t i) const {
    std::lock_guard<std::mutex> l(m_);
    return p_.signals[i].wave != Wave::Manual;
  }

  void run_writes() {
    for (;;) {
      Write w{};
      {
        std::lock_guard<std::mutex> l(m_);
        if (queue_.empty() || !writes_) return;
        w = queue_.front();
        queue_.pop_front();
      }
      if (!link_->is_open()) return;
      write_one(w, true);
    }
  }

  void loop() {
    int64_t retry = 500;
    std::string last_error;
    while (running_) {
      if (!link_->is_open()) {
        address_.keep();
        const std::string e = link_->open();
        if (!e.empty()) {
          if (e != last_error) log.add(e);
          last_error = e;
          fail_all(e);
          wait(retry);
          retry = std::min<int64_t>(retry * 2, 5000);
          continue;
        }
        log.add("Connected to " + link_->name());
        last_error.clear();
        retry = 500;
      }
      {
        std::lock_guard<std::mutex> l(m_);
        connected_ = true;
      }
      const int64_t next = now_ms() + p_.poll_ms;
      run_writes();
      if (writes_) {
        const double t = static_cast<double>(now_ms() - t0_) / 1000.0;
        for (size_t i = 0; i < p_.signals.size() && link_->is_open() && writes_ && running_; ++i)
          if (moves(i) && can_set(i)) write_one({i, wave_value(p_.signals[i], t, static_cast<unsigned>(i) + 1)}, false);
      }
      size_t bad = 0;
      std::string error;
      for (const auto& b : blocks_) {
        if (!running_ || !link_->is_open()) break;
        Bytes answer, data;
        std::string e = ask(read_request(b), answer);
        if (e.empty()) e = read_answer(b, answer, data);
        if (!e.empty()) {
          ++bad;
          error = e;
        }
        {
          std::lock_guard<std::mutex> l(m_);
          for (size_t i : b.signals) {
            values_[i].good = e.empty();
            values_[i].error = e;
            if (e.empty()) values_[i].v = block_value(b, data, p_.signals[i]);
          }
        }
        run_writes();
      }
      if (!running_) return;
      if (error != last_error && !error.empty()) log.add(error);
      last_error = error;
      if (!link_->is_open()) {
        fail_all(error);
        wait(500);
        continue;
      }
      {
        std::lock_guard<std::mutex> l(m_);
        bad_blocks_ = bad;
        error_ = error;
        ++polls_;
      }
      // Wait for the next round; a write by hand goes out at once.
      while (running_) {
        const int64_t left = next - now_ms();
        if (left <= 0) break;
        wait(left);
        run_writes();
      }
    }
  }

  void wait(int64_t ms) {
    std::unique_lock<std::mutex> l(m_);
    cv_.wait_for(l, std::chrono::milliseconds(ms), [this] { return !running_ || (!queue_.empty() && writes_); });
  }

  void fail_all(const std::string& e) {
    std::lock_guard<std::mutex> l(m_);
    connected_ = false;
    error_ = e;
    queue_.clear();  // a value typed before the line broke must not be sent minutes later
    for (auto& v : values_) v.good = false, v.error = e;
  }

  Profile p_;
  std::unique_ptr<Link> link_;
  std::vector<Block> blocks_;
  net::TemporaryAddress address_;
  std::thread thread_;
  std::atomic<bool> running_{false}, writes_{false};
  std::atomic<int64_t> t0_{0};
  mutable std::mutex m_;
  std::condition_variable cv_;
  std::vector<Value> values_;
  std::deque<Write> queue_;
  bool connected_ = false;
  std::string error_;
  size_t bad_blocks_ = 0;
  uint64_t polls_ = 0, ok_ = 0, failed_ = 0, writes_sent_ = 0;
  double total_ms_ = 0, max_ms_ = 0;
};

}  // namespace

std::unique_ptr<Link> make_link(const Profile& p) {
  if (p.role == Role::RtuMaster) return std::make_unique<RtuLink>(p);
  return std::make_unique<TcpLink>(p);
}

std::unique_ptr<Engine> make_master(const Profile& p) { return std::make_unique<Master>(p); }

std::string scan_units(const Profile& p, int first, int last, std::vector<Found>& found, const std::function<bool(int)>& progress) {
  net::TemporaryAddress address;
  if (p.role == Role::TcpClient && p.set_ip) {
    uint32_t ip = 0;
    parse_ip(p.ip, ip);
    if (const std::string e = address.add(net::resolve(p.iface), ip, p.prefix); !e.empty()) return e;
  }
  const auto link = make_link(p);
  for (int unit = first; unit <= last; ++unit) {
    if (!progress(unit)) return "";
    if (!link->is_open())
      if (const std::string e = link->open(); !e.empty()) return e;
    Bytes answer;
    const std::string e = link->transact(unit, {3, 0, 0, 0, 1}, answer);
    if (!e.empty() || answer.empty()) continue;
    if (answer[0] == 0x83 && answer.size() > 1 && (answer[1] == kGatewayPath || answer[1] == kGatewayTarget)) continue;  // nobody there
    found.push_back({unit, answer[0] == 3 ? "answers" : std::string("answers: ") + exception_text(answer.size() > 1 ? answer[1] : 0)});
  }
  return "";
}

}  // namespace fieldrack::modbus
