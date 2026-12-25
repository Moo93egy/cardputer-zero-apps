#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "modbus/pdu.h"
#include "sim/engine.h"

namespace fieldrack::modbus {

std::unique_ptr<sim::Engine> make_slave(const sim::Profile& p);
std::unique_ptr<sim::Engine> make_master(const sim::Profile& p);

// One question and answer as a master, over TCP or a serial line.
class Link {
 public:
  virtual ~Link() = default;
  virtual std::string open() = 0;  // "" or the error; may block up to the timeout
  virtual void close() = 0;
  virtual bool is_open() const = 0;
  // Sends `request` and waits for the answer. Returns "" or what went wrong; a lost connection closes the link.
  virtual std::string transact(int unit, const Bytes& request, Bytes& answer) = 0;
  virtual std::string name() const = 0;
};
std::unique_ptr<Link> make_link(const sim::Profile& p);

// Asks every unit ID from `first` to `last` for one register and reports the ones that answer
// (an exception is an answer too). Reads only. `progress` returns false to stop.
struct Found {
  int unit;
  std::string answer;
};
std::string scan_units(const sim::Profile& p, int first, int last, std::vector<Found>& found, const std::function<bool(int unit)>& progress);

}  // namespace fieldrack::modbus
