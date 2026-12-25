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
};

struct Status {
  enum class Level { Idle, Waiting, Ok, Warning, Error };
  Level level = Level::Idle;
  std::string text;        // one line: "2 clients", "Connected to 192.168.0.1"
  std::vector<std::string> details;  // the statistics page
};

// One running role. Everything here may be called from the UI thread; the engine does its work on
// its own threads.
class Engine {
 public:
  virtual ~Engine() = default;
  virtual std::string start() = 0;                 // "" or what is wrong
  virtual void stop() = 0;
  virtual Status status() const = 0;
  virtual std::vector<Value> values() const = 0;   // same order as profile().signals
  // Sets a value by hand. For a master this writes to the equipment, and only while writes are on.
  virtual std::string set_value(size_t signal, double v) = 0;
  // True when set_value makes sense for this signal in this role.
  virtual bool can_set(size_t signal) const = 0;
  // Masters start with writing off.
  virtual bool writes_on() const { return true; }
  virtual void set_writes(bool on) { (void)on; }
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
