#pragma once

#include <netinet/in.h>
#include <pthread.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "profinet/wire.h"

namespace fieldrack::profinet {

int64_t now_us();  // monotonic

// A mutex that lends its priority: the UI thread can't hold up the cyclic thread for long.
class PiMutex {
 public:
  PiMutex();
  ~PiMutex() { pthread_mutex_destroy(&m_); }
  PiMutex(const PiMutex&) = delete;
  PiMutex& operator=(const PiMutex&) = delete;
  void lock() { pthread_mutex_lock(&m_); }
  void unlock() { pthread_mutex_unlock(&m_); }
  bool try_lock() { return pthread_mutex_trylock(&m_) == 0; }

 private:
  pthread_mutex_t m_;
};

// Sends one cyclic frame per period and measures how punctual that is.
struct Cycle {
  double period_us = 0;
  uint16_t ticks = 0;         // send clock x reduction, in 31.25 us
  uint16_t counter = 0;
  int64_t start = 0;
  uint64_t n = 0;             // cycles since the start
  uint64_t sent = 0, missed = 0, late = 0;  // late: by more than half a cycle
  int64_t worst_us = 0;

  void begin(const Iocr& cr, int64_t now);
  int64_t due() const { return start + static_cast<int64_t>(static_cast<double>(n) * period_us); }
  // Accounts for a frame that goes out now.
  void tick(int64_t now);
  std::vector<std::string> lines() const;
};

// Watches the partner's frames.
struct Watch {
  int64_t limit_us = 0, last = 0;
  uint64_t received = 0, lost = 0;
  uint16_t ticks = 0, counter = 0;
  void begin(const Iocr& cr, int64_t now);
  bool frame(uint16_t cycle_counter, int64_t now);  // false: old or repeated
  bool expired(int64_t now) const { return limit_us && now - last > limit_us; }
};

// The sockets and the one thread of a PROFINET role. The thread asks for real-time priority.
class Runtime {
 public:
  virtual ~Runtime();

 protected:
  std::string open(const std::string& iface);
  // (Re)opens the RPC sockets. ip 0: any address of the port.
  std::string open_rpc(uint32_t ip);
  void close_all();
  void run_thread();
  void stop_thread();
  bool realtime() const { return realtime_; }

  void send_raw(const Bytes& frame);
  // From the well-known port, or from the second one used for own calls.
  void send_rpc(const Bytes& pdu, const sockaddr_in& to, bool own_call);

  // All called on the thread.
  virtual void on_frame(const Frame& f) = 0;
  virtual void on_rpc(const Bytes& pdu, const sockaddr_in& from, bool own_call) = 0;
  virtual int64_t on_time(int64_t now) = 0;  // returns when to be called again

  std::string iface_;
  Mac mac_{};
  std::atomic<bool> running_{false};

 private:
  void loop();
  void wake();
  int raw_ = -1, rpc_ = -1, call_ = -1, wake_ = -1, index_ = 0;
  std::atomic<bool> realtime_{false};
  std::thread thread_;
};

}  // namespace fieldrack::profinet
