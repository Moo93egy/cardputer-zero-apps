#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "sim/profile.h"

namespace fieldrack::sim {

int64_t now_ms();  // monotonic

// Short lines about what happens on the wire, newest last. Thread-safe; keeps the last 300.
class EventLog {
 public:
  void add(const std::string& text);
  std::vector<std::string> lines() const;
  uint64_t count() const;

 private:
  mutable std::mutex m_;
  std::deque<std::string> lines_;
  uint64_t count_ = 0;
};

struct Value {
  double v = 0;
  bool good = false;       // the value is current
  std::string error;       // why not ("Illegal data address")
  std::string text;        // OPC: a value that isn't a number, as it is
};

struct Status {
  enum class Level { Idle, Waiting, Ok, Warning, Error };
  Level level = Level::Idle;
  std::string text;        // one line: "2 clients", "Connected to 192.168.0.1"
  std::vector<std::string> details;  // the statistics page
};

// One running role. Everything here may be called from the UI thread; the engine does its work on
// its own threads.
struct Event {
  std::string time, source, message, condition, state;  // condition, state: only for alarms
  int severity = 0;
  bool alarm = false, active = false, acked = true, can_ack = false;
  std::vector<std::string> details;
  uint32_t cookie = 0;        // what acknowledging needs
  uint64_t active_time = 0;
};

class Engine {
 public:
  virtual ~Engine() = default;
  virtual std::string start() = 0;                 // "" or what is wrong
  virtual void stop() = 0;
  virtual Status status() const = 0;
  virtual std::vector<Value> values() const = 0;   // same order as profile().signals
  // Sets a value by hand. For a master this writes to the equipment, and only while writes are on.
  virtual std::string set_value(size_t signal, double v) = 0;
  // True when set_value makes sense for this signal in this role. A signal that changes by itself
  // keeps the value from then on.
  virtual bool can_set(size_t signal) const = 0;
  // Replaces the signal list while it runs. `from[i]` is the place signal i had in the old list, or -1
  // when it is new or edited; those get their `value`, the others keep what they have. A master
  // switches writing off, so that no value goes to a new address unasked.
  virtual void set_signals(const std::vector<Signal>& signals, const std::vector<int>& from) = 0;
  // Masters start with writing off.
  virtual bool writes_on() const { return true; }
  virtual void set_writes(bool on) { (void)on; }
  // Alarms and events from the other side, newest last. Only OPC AE has them.
  virtual std::vector<Event> events() const { return {}; }
  virtual uint64_t event_count() const { return 0; }  // grows with each change
  // Tells the server that somebody has seen this alarm. The caller asks the user first.
  virtual std::string acknowledge(const Event& e, const std::string& comment) { (void)e, (void)comment; return "Not possible here"; }
  // Servers can fake a fault. Names of the choices; empty: none.
  virtual std::vector<std::string> faults() const { return {}; }
  virtual int fault() const { return 0; }
  virtual void set_fault(int f) { (void)f; }
  // A changed profile worth saving (PROFINET: new name, new modules). Clears the flag.
  virtual bool take_profile_change(Profile& p) { (void)p; return false; }

  EventLog log;
};

std::unique_ptr<Engine> make_engine(const Profile& p);

}  // namespace fieldrack::sim
