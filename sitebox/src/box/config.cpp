#include "box/config.h"

#include <algorithm>
#include <set>

#include "net/ip.h"

namespace sitebox {
using nlohmann::json;
using namespace net;
namespace {
std::string trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
const char* const kStore[] = {"no", "new", "replace"};
}  // namespace

json to_json(const Config& c) {
  json devices = json::array();
  for (const auto& d : c.devices) devices.push_back({{"mac", d.mac}, {"name", d.name}, {"ip", d.ip}});
  return {{"port", c.port}, {"fixed", c.fixed}, {"address", c.address}, {"first", c.first}, {"last", c.last}, {"lease", c.lease}, {"router", c.router},
          {"dns", c.dns}, {"bootfile", c.bootfile}, {"devices", devices}, {"tftp", c.tftp}, {"ftp", c.ftp}, {"store", kStore[static_cast<int>(c.store)]},
          {"user", c.user}, {"password", c.password}, {"revision", c.revision}};
}

Config from_json(const json& j) {
  Config c;
  c.port = j.value("port", c.port), c.fixed = j.value("fixed", c.fixed), c.address = j.value("address", c.address);
  c.first = j.value("first", c.first), c.last = j.value("last", c.last), c.lease = j.value("lease", c.lease);
  c.router = j.value("router", c.router), c.dns = j.value("dns", c.dns), c.bootfile = j.value("bootfile", c.bootfile);
  for (const auto& d : j.value("devices", json::array())) c.devices.push_back({d.value("mac", ""), d.value("name", ""), d.value("ip", "")});
  c.tftp = j.value("tftp", c.tftp), c.ftp = j.value("ftp", c.ftp);
  const std::string s = j.value("store", "no");
  c.store = s == "replace" ? Store::Replace : s == "new" ? Store::NewOnly : Store::No;
  c.user = j.value("user", c.user), c.password = j.value("password", c.password), c.revision = j.value("revision", c.revision);
  return c;
}

Range range_of(const Config& c, uint32_t own, int prefix) {
  Range r;
  if (ip_from_text(c.first, r.first) && ip_from_text(c.last, r.last)) return r;
  const uint32_t net = own & mask_of(prefix), all = own | ~mask_of(prefix);
  if (prefix <= 24) return {(own & 0xFFFFFF00u) | 100, (own & 0xFFFFFF00u) | 199};
  return {net + 1, all - 1};
}

std::string check(Config& c) {
  for (std::string* s : {&c.address, &c.first, &c.last, &c.router, &c.dns, &c.bootfile, &c.user}) *s = trim(*s);
  uint32_t own = 0, a = 0, b = 0;
  int prefix = 24;
  if (!address_from_text(c.address, own, prefix)) return "The Zero's address must look like 192.168.50.1";
  if (!good_fixed_address(own, prefix)) return "Use a private address, like 192.168.50.1 or 10.0.0.1/16";
  c.address = ip_to_text(own) + "/" + std::to_string(prefix);
  const auto inside = [&](uint32_t ip) { return ((ip ^ own) & mask_of(prefix)) == 0 && ip != (own & mask_of(prefix)) && ip != (own | ~mask_of(prefix)); };
  if (c.first.empty() != c.last.empty()) return "Type the first and the last address, or neither";
  if (!c.first.empty()) {
    if (!ip_from_text(c.first, a) || !ip_from_text(c.last, b)) return "An address must look like 192.168.50.100";
    if (a > b) return "The first address must be below the last";
    if (!inside(a) || !inside(b)) return "First and last must be in the Zero's network, " + ip_to_text(own & mask_of(prefix)) + "/" + std::to_string(prefix);
  }
  if (!c.router.empty() && (!ip_from_text(c.router, a) || !inside(a))) return "The router must be an address in the Zero's network";
  if (!c.dns.empty() && !ip_from_text(c.dns, a)) return "The name server must be an address, like 192.168.50.1";
  c.lease = std::clamp(c.lease, 120, 7 * 86400);
  if (c.bootfile.size() > 120) return "The file name is too long";
  if (c.user.empty() != c.password.empty()) return "Type a name and a password, or neither";
  if (!c.tftp && !c.ftp) return "Offer TFTP, FTP or both";
  std::set<std::string> macs, ips;
  for (auto& d : c.devices) {
    const std::string mac = mac_from_text(d.mac);
    if (mac.empty()) return "A hardware address looks like 00:80:63:12:34:56";
    d.mac = mac, d.name = trim(d.name), d.ip = trim(d.ip);
    if (d.name.size() > 40) d.name.resize(40);
    if (!macs.insert(mac).second) return "This device is already in the list";
    if (d.ip.empty()) continue;
    if (!ip_from_text(d.ip, a)) return "An address must look like 192.168.50.20";
    if (!inside(a)) return d.ip + " is not in the Zero's network, " + ip_to_text(own & mask_of(prefix)) + "/" + std::to_string(prefix);
    if (a == own) return d.ip + " is the Zero's own address";
    if (!ips.insert(d.ip).second) return d.ip + " is already given to another device";
  }
  if (c.devices.size() > 500) return "That is too many devices";
  return "";
}

}  // namespace sitebox
