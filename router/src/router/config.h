// Everything the person can set. Checked in one place, so that the rest can rely on it.
#pragma once

#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace zerorouter {

// A port is named by its hardware address ("00:e0:4c:68:01:02"), so that an adapter keeps its job in another USB socket.
// The built-in Wi-Fi is "wlan0", a Wi-Fi dongle is "wl" and its address without colons. "/20" at the end means VLAN 20 on that port.
struct PortKey {
  std::string base;
  int vlan = 0;
};
PortKey split_key(const std::string& key);
bool good_key(const std::string& key);
bool is_wifi_key(const std::string& key);

struct Outside {  // the internet side, or the plant's network
  std::string port;
  bool fixed = false;  // cable: a fixed address instead of DHCP
  std::string address, gateway, dns;
  bool nat = true;   // the machines share the Zero's address
  bool main = true;  // the Zero's own internet goes this way too
  bool ssh = true;   // SSH to the Zero from there
  std::string backup;  // the port that takes over when this one has no internet
  std::string wifi_name, wifi_password;  // Wi-Fi: the network to join. Empty: the one the Zero is in
};

struct Network {  // a network behind the Zero
  int id = 1;     // 1..9, the bridge is called zr<id>
  std::string name, address;
  std::vector<std::string> ports;
  bool dhcp = true;
  std::string first, last;
  int lease = 3600;
  bool internet = true;    // machines may go out
  bool reach = false;      // machines may open connections to the other networks
  bool open = false;       // the outside may open connections to the machines
  bool no_gateway = false; // machines don't know the Zero as their router: they see its address as the sender
  int limit = 0;           // Mbit/s towards the machines; 0: none
  int limit_up = 0;        // and from them
  bool guest = false;      // internet only: not the Zero, not other private networks
  std::string away;        // from home the machines have these addresses, "10.77.1.0/24". Empty: their own ones
};

struct Hotspot {
  std::string port, name, password;
  bool five = false;  // 5 GHz
  int channel = 0;    // 0: automatic
  bool hidden = false;
};

struct Machine {
  std::string mac, name, ip;
  bool blocked = false;
};
struct Forward {
  std::string name;
  bool udp = false;
  int port = 0;
  std::string ip;
  int to = 0;
};
struct Mapping {  // 1:1: every address of `outside` stands for the same one of `inside`
  std::string outside, inside;
};
struct Route {
  std::string to, via;
};
struct Name {
  std::string name, ip;
};

struct Dynamic {  // open source routing protocols, by FRRouting
  std::string protocol = "off";  // ospf, rip, bgp
  bool announce = true;          // tell the neighbours about the networks behind the Zero
  bool inside = false;           // look for neighbours in the networks behind the Zero too
  std::string area = "0.0.0.0", key;
  int hello = 10, dead = 40;
  int64_t own_as = 65001, peer_as = 65000;
  std::string peer;
};

struct Share {  // what can be reached from home: a whole network, a machine, or one port of a machine
  int net = 0;
  std::string ip;
  int port = 0;
  bool udp = false;
  int at = 0;  // the Zero's port that leads there
};
struct Remote {
  std::vector<Share> shares;
  int hours = 8;      // closes by itself after that. 0: never
  bool keep = false;  // open again after a restart of the Zero
};

struct Web {
  bool on = false;
  int port = 80;
  bool outside = false;  // also from the outside port
  bool tailscale = false;
  std::string password;  // salted hash, see web/auth.h
};

struct Config {
  bool advanced = false;  // which settings the screen and the web page show
  bool boot = false;
  bool probe = true;      // look regularly whether the internet answers
  std::string dns;        // name servers for the machines. Empty: those of the internet side
  bool tailnet = false;  // machines in the person's Tailscale network may reach the networks
  Outside out;
  std::vector<Network> networks;
  std::vector<Hotspot> hotspots;
  std::vector<std::string> vlans;  // port keys with a VLAN, also when they have no job yet
  std::vector<Machine> machines;
  std::vector<Forward> forwards;
  std::vector<Mapping> maps;
  std::vector<Route> routes;
  std::vector<Name> names;
  Dynamic dyn;
  Remote remote;
  Web web;
  int64_t revision = 0;
};

nlohmann::json to_json(const Config& c);
Config from_json(const nlohmann::json& j);
// Tidies the settings. Returns "" or what is wrong, in words for the person.
std::string check(Config& c);
// The guided setup: `from` is the internet side, `to` the ports with machines. Returns what is wrong, or "".
// `used`: networks the Zero is in, like "192.168.10.0/24", which must not be chosen again.
std::string quick_setup(Config& c, const nlohmann::json& how, const std::vector<std::string>& used);

struct Range {
  uint32_t first = 0, last = 0;
};
Range range_of(const Network& n);
const Network* network_of(const Config& c, uint32_t ip);
std::string net_text(uint32_t ip, int prefix);  // "192.168.10.0/24"

}  // namespace zerorouter
