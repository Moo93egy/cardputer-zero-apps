#pragma once

#include <string>
#include <vector>

#include "sim/bytes.h"
#include "sim/signal.h"

namespace fieldrack::sim {

enum class Role { TcpServer, TcpClient, RtuSlave, RtuMaster, PnDevice, PnController, UaServer, UaClient, DaServer, DaClient, AeServer, AeClient };
constexpr int kRoles = 12;
enum class Protocol { ModbusTcp, ModbusRtu, Profinet, OpcUa, OpcDa, OpcAe };
constexpr int kProtocols = 6;
bool exists(Role r);               // FieldRack can't be an AE server
Protocol protocol(Role r);
Role role_of(Protocol p, bool master);
const char* protocol_name(Protocol p);  // "Modbus TCP"
const char* role_short(Role r);   // "Modbus TCP device": the name of a new configuration
std::string role_name(Role r);    // "Modbus TCP, simulated device"
bool is_master(Role r);           // asks or controls other equipment
bool is_modbus(Role r);
bool is_profinet(Role r);
bool is_opc(Role r);
bool is_classic(Role r);          // OPC DA and AE: Windows programs
bool fits(Role r, Area a);        // the role can have signals there
bool uses_network(Role r);

// A PROFINET device as its GSDML file describes it: what a controller expects, or what a simulated device copies.
struct PnParam {          // a start-up parameter record
  uint16_t index = 0;
  Bytes data;
};
struct PnSubmodule {
  uint16_t subslot = 1;
  uint32_t ident = 0;
  uint16_t in = 0, out = 0;  // bytes, seen from the controller
  std::vector<PnParam> params;
};
struct PnModule {
  uint16_t slot = 0;
  uint32_t ident = 0;
  std::string name;
  std::vector<PnSubmodule> subs;
};
struct PnStation {
  std::string file;               // the GSDML file in ~/FieldRack/gsdml; "": FieldRack's own device
  uint16_t vendor = 0, device = 0;
  std::string product, order;     // its name, and its order number
  std::vector<PnModule> modules;  // slot 0 (the head) first
  unsigned min_interval = 32;     // fastest cycle, in 31.25 us units
  bool advanced = true;           // start-up mode; old devices only know the legacy one
};

struct Profile {
  std::string name = "New";
  Role role = Role::TcpServer;
  // Network
  std::string iface;            // "" = the Ethernet port
  bool set_ip = true;           // add `ip` to the port while running; false: use what the port has
  std::string ip = "192.168.0.10";
  int prefix = 24;
  // Modbus
  std::string server_ip = "192.168.0.1";
  int port = 502;
  int unit = 1;
  bool any_unit = false;        // server: answer every unit ID
  bool allow_unlisted = false;  // server: addresses without a signal work too
  int delay_ms = 0;             // server: wait before each answer
  int poll_ms = 1000, timeout_ms = 1000;
  bool one_based = false;       // show 40001 instead of HR 0
  std::string serial;           // "" = the first adapter
  int baud = 19200;
  char parity = 'E';
  int stop_bits = 1;
  // PROFINET
  std::string station = "fieldrack";  // own name of station
  std::string peer = "";              // controller: the device's name of station
  std::string peer_ip = "0.0.0.0";    // its last known address; a device that has none gets it back
  int cycle_ms = 8;                   // controller: update time (1, 2, 4 ... 512)
  PnStation expected;                 // controller: the device's modules. Device: the one it copies, none: FieldRack's own
  std::vector<PnModule> plugged;      // device: modules the last PLC configured (kept for the next start)

  // OPC
  std::string endpoint = "opc.tcp://192.168.0.10:4840";  // client: the server's address
  std::string user, password;         // "" = nobody signs in
  bool encrypt = false;               // client: encrypted connection. Server: accept no other
  // OPC DA and AE clients: the program on the computer `server_ip`
  std::string opc_class, opc_name;    // its class ID and its name
  int severity = 1;                   // AE client: events below this one stay out (1 to 1000)

  std::vector<Signal> signals;
};

// "192.168.0.5" -> "opc.tcp://192.168.0.5:4840". "" when it can't be an address.
std::string endpoint_url(const std::string& text);

// Ready-made starting points for each role.
Profile sample(Role role);

std::string check(const Profile& p);  // "" or the first problem

std::string to_json(const Profile& p);
bool from_json(const std::string& text, Profile& p, std::string& error);

// Signal lists as CSV, for editing on a computer.
std::string to_csv(const std::vector<Signal>& s);
// Reads a CSV with a header line; columns may come in any order. Comma or semicolon.
bool from_csv(const std::string& text, std::vector<Signal>& s, std::string& error);

bool parse_ip(const std::string& text, uint32_t& host_order);
std::string ip_text(uint32_t host_order);
// "" or why it can't be a PROFINET name of station (lower case letters, digits, hyphens, dots).
std::string check_station_name(const std::string& name);

}  // namespace fieldrack::sim
