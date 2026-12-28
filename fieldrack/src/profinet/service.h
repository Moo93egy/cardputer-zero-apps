#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "net/net.h"
#include "profinet/gsdml.h"
#include "profinet/wire.h"

// Service data of a PROFINET device: who made it, what is plugged, what is wrong, who is next to
// it. It is read beside a running controller, which isn't disturbed.
namespace fieldrack::profinet {

struct Identity {  // identification and maintenance data (I&M)
  bool known = false;
  uint16_t vendor = 0, hardware = 0, supported = 0;  // supported: bit n is I&Mn
  std::string order, serial, software;
  std::string tag, location, date, description;      // I&M1 to 3: a person writes these
};
struct Plugged {
  uint16_t slot = 0, subslot = 0;
  uint32_t module = 0, submodule = 0;
  std::string order, serial;  // from its own I&M0
};
struct Neighbour {
  std::string port, station, peer_port, state;  // state: "link up"
};
struct Service {
  Identity id;
  std::vector<Plugged> plugged;
  std::vector<Neighbour> ports;
  std::vector<std::string> problems, log;
  std::vector<std::string> missing;  // what the device doesn't tell
};

bool parse_identity(const Bytes& record, Identity& id);  // I&M0 to 3, one record a call
bool parse_plugged(const Bytes& record, std::vector<Plugged>& out);
bool parse_ports(const Bytes& record, std::vector<Neighbour>& out);
bool parse_problems(const Bytes& record, std::vector<std::string>& out);
bool parse_log(const Bytes& record, std::vector<std::string>& out);
// The data of an input record, and whether the device calls it good.
bool parse_inputs(const Bytes& record, Bytes& data, bool& good);
std::string hex_lines(const Bytes& data);  // 8 bytes a line, with the readable characters

// The connection to one device for reading and writing records. Every call blocks: use a worker.
class Visit {
 public:
  Visit(std::string iface, Station s);
  ~Visit();
  Visit(const Visit&) = delete;
  Visit& operator=(const Visit&) = delete;
  const Station& station() const { return s_; }

  // True when the port has an address in the device's network.
  bool reachable() const;
  // An address there that nobody answers for, 0 when there is none.
  uint32_t free_address() const;
  // Takes this address for as long as the object lives.
  std::string borrow(uint32_t ip);

  std::string read(uint16_t slot, uint16_t subslot, uint16_t index, Bytes& data);
  // Gives the input signals the values the device has now, where it tells them. How many it told.
  int read_inputs(const sim::PnStation& station, std::vector<sim::Signal>& signals);
  // Writes the texts of I&M1 to 3 that differ from `now`.
  std::string write_identity(const Identity& now, const Identity& wanted);
  std::string read_all(Service& out, const std::function<bool(const std::string&)>& progress);  // false: stop

 private:
  std::string open();
  std::string call(uint16_t op, const Bytes& blocks, uint32_t& status, Bytes& answer);
  std::string connect();  // an access without cyclic data, needed for writing
  void release();

  std::string iface_;
  Station s_;
  net::TemporaryAddress address_;
  int fd_ = -1;
  Uuid activity_{}, ar_{};
  uint32_t seq_ = 0;
  uint16_t session_ = 0, record_ = 0;
  bool connected_ = false, silent_ = false;
};

std::string report(const Station& s, const Service& d);

// The option to set: name, address and the other communication settings back as delivered.
std::string factory_reset(const std::string& iface, const Mac& to);

// Looks for a link to a GSDML file on the device's own web page. Few devices have one.
std::string web_gsdml(const std::string& iface, uint32_t ip, std::string& name, std::string& content);
// Same file, same device: the vendor and device IDs match.
bool describes(const Gsdml& g, const Station& s);
// The controller's view of the device: the head and modules as they are plugged. "" or what is missing.
std::string station_from_plugged(const Gsdml& g, const std::vector<Plugged>& plugged, sim::PnStation& out, std::vector<sim::Signal>& signals);

}  // namespace fieldrack::profinet
