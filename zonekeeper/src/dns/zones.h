// What the person configured (zones, records, machines, networks) and the tables the server answers from.
#pragma once

#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <vector>

#include "dns/wire.h"

namespace zonekeeper::dns {

struct Entry {          // one record as typed
  std::string name;     // relative to the zone; "@" is the zone itself, "*" everything else
  std::string type;     // "A", "CNAME", ...
  std::string value;
  uint32_t ttl = 0;     // 0: the zone's
};

struct Zone {
  std::string name;     // "home.arpa"
  uint32_t ttl = 300;
  uint32_t serial = 1;
  std::vector<std::string> secondaries;  // addresses that may copy the zone and are told about changes
  std::vector<Entry> entries;
};

enum class Answers { All, LocalOnly, None };

struct Machine {
  std::string mac;      // "" when it was added by hand and never seen
  std::string name;     // "nas"; "" when only `answers` is set
  std::string zone;
  std::string ip;
  bool follow = true;   // the name follows the machine to a new address
  Answers answers = Answers::All;
};

inline constexpr const char* kAnySubnet = "*";

struct Network {        // a network the person agreed to serve
  std::string iface;
  std::string subnet;   // "192.168.1.0/24", or kAnySubnet: whatever network the cable brings (wired ports only)
  std::string gateway;  // the router's hardware address, so a different network with the same numbers isn't served
};

struct Fixed {          // an address for a wired port that gets none from its network. Its machines are answered.
  std::string iface;
  std::string address;  // "192.168.50.1/24"
};

struct Config {
  uint64_t revision = 0;
  bool enabled = false;
  std::vector<Zone> zones;
  std::vector<Machine> machines;
  std::vector<Network> networks;
  std::vector<Fixed> fixed;            // at most one per port
  std::vector<std::string> upstreams;  // empty: the name server the network announces
  bool short_names = true;             // "nas" finds "nas.home.arpa"
  bool keep_questions = true;          // the list of recent questions (memory only)
};

// "192.168.50.1" (then /24) or "10.1.2.3/16".
bool parse_fixed(const std::string& text, uint32_t& ip, int& prefix);
// A private address of a machine, so a typing error can't take the way to the internet or to Tailscale.
bool good_fixed_address(uint32_t ip, int prefix);

nlohmann::json to_json(const Config& c);
// Throws nlohmann's exceptions on wrong types.
Config from_json(const nlohmann::json& j);
// "" or why the configuration can't be used. Also brings names to lower case.
std::string check(Config& c);

// A value as typed -> record data. Names without a dot are inside the zone.
bool encode_value(uint16_t type, const std::string& value, const Name& zone, std::string& data, std::string& error);
// "@", "nas", "nas.home.arpa" -> full lower case name inside the zone.
bool full_name(const std::string& name, const Name& zone, Name& out);

struct Table {  // one zone, ready to answer
  Name apex;
  uint32_t serial = 1, ttl = 300;
  std::set<uint32_t> secondaries;
  std::map<Name, std::vector<Record>> records;  // lower case names; without SOA
  std::set<Name> nodes;                         // every existing name, also empty ones in between
  bool own_ns = false;                          // "ns" is ours: its address is where the question arrived
  Name ns;

  Record soa() const;
  struct Found {
    enum class Kind { Answer, Alias, NoData, NoName } kind = Kind::NoName;
    std::vector<Record> records;
  };
  // `here`: our address on the network the question came from.
  Found find(const Name& name, uint16_t type, uint32_t here) const;
  std::vector<Record> all(uint32_t here) const;  // for a zone transfer, without SOA
};

struct Tables {
  std::vector<Table> zones;
  std::map<uint32_t, Name> reverse;       // address -> name, for zones without a reverse zone
  const Table* zone_for(const Name& lower_name) const;  // the longest match
};
Tables compile(const Config& c);

// Gives every zone whose content differs from `before` a higher serial. Returns their names.
std::vector<std::string> bump_serials(const Config& before, Config& after, int64_t unix_time);

std::string zone_file(const Config& c, const std::string& zone, uint32_t here);

}  // namespace zonekeeper::dns
