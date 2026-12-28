// The settings. Which services are on is not one of them: that is forgotten when the Zero restarts.
#pragma once

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace sitebox {

struct Device {
  std::string mac;
  std::string name;
  std::string ip;  // always this address; "": any free one
};

enum class Store { No, NewOnly, Replace };  // what devices may write

struct Config {
  std::string port;                         // "eth0"; "": the first Ethernet port
  bool fixed = true;                        // false: the address the network gave
  std::string address = "192.168.50.1/24";  // of the Zero, when fixed

  std::string first, last;  // addresses to hand out; "": chosen from the Zero's own
  int lease = 3600;         // seconds
  std::string router, dns, bootfile;
  std::vector<Device> devices;

  bool tftp = true, ftp = true;
  Store store = Store::No;
  std::string user, password;  // for FTP; "": any name and password will do

  int64_t revision = 0;
};

nlohmann::json to_json(const Config& c);
Config from_json(const nlohmann::json& j);  // throws on a wrong type
std::string check(Config& c);               // tidies; "" or what is wrong

struct Range {
  uint32_t first = 0, last = 0;
};
// The addresses to hand out next to the Zero's own.
Range range_of(const Config& c, uint32_t own, int prefix);

}  // namespace sitebox
