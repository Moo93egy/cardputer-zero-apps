#include "sim/profile.h"

#include <arpa/inet.h>

#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>
#include <nlohmann/json.hpp>
#include <sstream>

namespace fieldrack::sim {

using json = nlohmann::json;

// Each protocol has two roles: first the simulated side, then the one that connects.
Protocol protocol(Role r) { return static_cast<Protocol>(static_cast<int>(r) / 2); }
Role role_of(Protocol p, bool master) { return static_cast<Role>(static_cast<int>(p) * 2 + master); }
const char* protocol_name(Protocol p) {
  static const char* n[] = {"Modbus TCP", "Modbus RTU", "PROFINET", "OPC UA", "OPC DA", "OPC AE"};
  return n[static_cast<int>(p)];
}
std::string role_name(Role r) {
  const char* other = is_opc(r) ? "server" : "device";
  return std::string(protocol_name(protocol(r))) + (is_master(r) ? ", connects to a " : ", simulates a ") + other;
}
const char* role_short(Role r) {
  static const char* n[] = {"Modbus TCP device", "Modbus TCP reader", "Modbus RTU device", "Modbus RTU reader",
                            "PROFINET device", "PROFINET controller", "OPC UA server", "OPC UA client", "OPC DA server", "OPC DA client", "", "OPC AE client"};
  return n[static_cast<int>(r)];
}
bool is_master(Role r) { return static_cast<int>(r) % 2 == 1; }
bool is_modbus(Role r) { return r <= Role::RtuMaster; }
bool is_profinet(Role r) { return r == Role::PnDevice || r == Role::PnController; }
bool is_opc(Role r) { return r >= Role::UaServer; }
bool is_classic(Role r) { return r >= Role::DaServer; }
bool exists(Role r) { return r != Role::AeServer; }
bool fits(Role r, Area a) { return is_modbus(r) ? is_modbus(a) : is_opc(r) ? is_opc(a) && r != Role::AeClient : !is_modbus(a) && !is_opc(a); }
bool uses_network(Role r) { return r != Role::RtuSlave && r != Role::RtuMaster; }

bool parse_ip(const std::string& text, uint32_t& out) {
  in_addr a{};
  if (inet_pton(AF_INET, text.c_str(), &a) != 1) return false;
  out = ntohl(a.s_addr);
  return true;
}

std::string endpoint_url(const std::string& text) {
  std::string t = text;
  while (!t.empty() && t.back() == ' ') t.pop_back();
  while (!t.empty() && t.front() == ' ') t.erase(0, 1);
  const std::string scheme = "opc.tcp://";
  if (t.find("://") == std::string::npos) t = scheme + t;
  for (size_t i = 0; i < std::min(t.size(), scheme.size()); ++i) if (t[i] >= 'A' && t[i] <= 'Z') t[i] = static_cast<char>(t[i] + 32);
  if (t.rfind(scheme, 0) != 0 || t.find_first_of(" \t\"") != std::string::npos) return "";
  const size_t path = std::min(t.find('/', scheme.size()), t.size());
  std::string host = t.substr(scheme.size(), path - scheme.size());
  const size_t bracket = host.rfind(']'), colon = host.rfind(':');
  if (host.empty() || colon == 0) return "";
  if (colon == std::string::npos || (bracket != std::string::npos && colon < bracket)) {
    host += ":4840";
  } else {
    const std::string port = host.substr(colon + 1);
    if (port.empty() || port.size() > 5 || port.find_first_not_of("0123456789") != std::string::npos || std::stoi(port) < 1 || std::stoi(port) > 65535) return "";
  }
  return scheme + host + t.substr(path);
}

std::string ip_text(uint32_t ip) {
  char b[20];
  snprintf(b, sizeof b, "%u.%u.%u.%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
  return b;
}

std::string check_station_name(const std::string& n) {
  if (n.empty()) return "The station needs a name";
  if (n.size() > 240) return "The station name is too long";
  size_t label = 0, dots = 0;
  bool numeric = true;
  for (size_t i = 0; i < n.size(); ++i) {
    const char c = n[i];
    if (c == '.') {
      if (label == 0 || n[i - 1] == '-') return "A part of the station name is empty or ends with -";
      label = 0;
      ++dots;
      continue;
    }
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return "Station names use a-z, 0-9, - and . only";
    if (label == 0 && c == '-') return "A station name can't start with -";
    if (c < '0' || c > '9') numeric = false;
    if (++label > 63) return "A part of the station name is over 63 characters";
  }
  if (label == 0 || n.back() == '-') return "A station name can't end with - or .";
  if (dots == 3 && numeric) return "A station name can't look like an IP address";
  // port-xyz and port-xyz-abcde are reserved
  if (n.rfind("port-", 0) == 0 && n.size() >= 8 && std::all_of(n.begin() + 5, n.begin() + 8, [](char c) { return c >= '0' && c <= '9'; }) &&
      (n.size() == 8 || n[8] == '-'))
    return "Names like port-001 are reserved";
  return "";
}

namespace {

Signal make(const char* name, Area area, int addr, Type type, Wave wave, double lo, double hi, double period, const char* unit = "", double scale = 1) {
  Signal s;
  s.name = name;
  s.area = area;
  s.address = addr;
  s.type = type;
  s.wave = wave;
  s.min = lo;
  s.max = hi;
  s.period_s = period;
  s.unit = unit;
  s.scale = scale;
  return s;
}

}  // namespace

Profile sample(Role role) {
  Profile p;
  p.role = role;
  p.name = role_short(role);
  const bool master = is_master(role);
  if (is_modbus(role)) {
    // The same list on both sides, so a server and a client made from the samples fit together.
    p.signals = {
        make("Pump run", Area::Coil, 0, Type::Bool, Wave::Manual, 0, 1, 10),
        make("Valve open", Area::Coil, 1, Type::Bool, Wave::Manual, 0, 1, 10),
        make("Level high", Area::Discrete, 0, Type::Bool, Wave::Manual, 0, 1, 12),
        make("Tank level", Area::InputReg, 0, Type::U16, Wave::Manual, 10, 90, 30, "%", 0.1),
        make("Temperature", Area::InputReg, 1, Type::F32, Wave::Manual, 20, 65, 60, "\xC2\xB0" "C"),
        make("Speed setpoint", Area::Holding, 0, Type::U16, Wave::Manual, 0, 1500, 10, "rpm"),
        make("Batch counter", Area::Holding, 1, Type::U32, Wave::Manual, 0, 1000000, 5),
        make("Pressure limit", Area::Holding, 3, Type::F32, Wave::Manual, 0, 10, 10, "bar"),
    };
    p.signals[3].value = 55;
    p.signals[4].value = 21.5;
    p.signals[5].value = 750;
    p.signals[7].value = 6.5;
    if (master) {
      p.ip = "192.168.0.1";
      p.server_ip = "192.168.0.10";
    }
    return p;
  }
  if (role == Role::AeClient) {
    p.ip = "192.168.0.1";
    p.server_ip = "192.168.0.10";
    return p;
  }
  if (is_opc(role)) {
    p.signals = {
        make("Pump run", Area::OpcWrite, 0, Type::Bool, Wave::Manual, 0, 1, 10),
        make("Level high", Area::OpcRead, 0, Type::Bool, Wave::Manual, 0, 1, 12),
        make("Tank level", Area::OpcRead, 0, Type::F32, Wave::Manual, 0, 100, 30, "%"),
        make("Temperature", Area::OpcRead, 0, Type::F64, Wave::Manual, 20, 65, 60, "\xC2\xB0" "C"),
        make("Speed setpoint", Area::OpcWrite, 0, Type::U16, Wave::Manual, 0, 1500, 10, "rpm"),
        make("Batch counter", Area::OpcRead, 0, Type::U32, Wave::Manual, 0, 1000000, 5),
    };
    p.signals[2].value = 55;
    p.signals[3].value = 21.5;
    p.signals[4].value = 750;
    p.port = 4840;
    if (master) {
      p.ip = "192.168.0.1";
      p.server_ip = "192.168.0.10";
      for (auto& s : p.signals) s.node = (is_classic(role) ? "" : "ns=1;s=") + s.name;
    }
    return p;
  }
  // PROFINET: slot 1 = 8 bytes in, slot 2 = 8 bytes out (see profinet/gsdml.cpp for the modules).
  p.signals = {
      make("Level high", Area::PnInput, 0, Type::Bool, Wave::Manual, 0, 1, 12),
      make("Tank level", Area::PnInput, 2, Type::U16, Wave::Manual, 0, 100, 30, "%", 0.1),
      make("Temperature", Area::PnInput, 4, Type::F32, Wave::Manual, 20, 65, 60, "\xC2\xB0" "C"),
      make("Pump run", Area::PnOutput, 0, Type::Bool, Wave::Manual, 0, 1, 10),
      make("Speed setpoint", Area::PnOutput, 2, Type::U16, Wave::Manual, 0, 1500, 10, "rpm"),
  };
  for (auto& s : p.signals) s.slot = s.area == Area::PnInput ? 1 : 2;
  p.signals[1].value = 55;
  p.signals[2].value = 21.5;
  if (master) {
    p.ip = "192.168.0.1";
    p.station = "fieldrack-plc";
    p.peer = "fieldrack";
    p.peer_ip = "192.168.0.20";
  } else {
    p.set_ip = false;  // the controller gives the device its address
    p.ip = "0.0.0.0";
  }
  return p;
}

std::string check(const Profile& p) {
  if (p.name.empty()) return "The configuration needs a name";
  uint32_t ip = 0;
  if (uses_network(p.role) && p.set_ip) {
    if (!parse_ip(p.ip, ip) || ip == 0) return "The IP address isn't valid";
    if (p.prefix < 1 || p.prefix > 30) return "The subnet must be /1 to /30";
    const uint32_t mask = ~0u << (32 - p.prefix);
    if ((ip & ~mask) == 0 || (ip & ~mask) == ~mask) return "That IP address is the network or broadcast address";
    if (ip >> 24 == 127 || ip >> 28 >= 14) return "That IP address can't be used by a device";
  }
  if (is_modbus(p.role)) {
    if (p.port < 1 || p.port > 65535) return "The port must be 1 to 65535";
    const bool rtu = !uses_network(p.role);
    if (rtu ? p.unit < 1 || p.unit > 247 : p.unit < 0 || p.unit > 255) return rtu ? "The device ID must be 1 to 247" : "The device ID must be 0 to 255";
    if (p.role == Role::TcpClient && (!parse_ip(p.server_ip, ip) || ip == 0)) return "The device's IP address isn't valid";
    if (is_master(p.role) && p.poll_ms < 10) return "The poll time must be 10 ms or more";
    if (is_master(p.role) && p.timeout_ms < 50) return "The timeout must be 50 ms or more";
  } else if (is_classic(p.role)) {
    if (is_master(p.role)) {
      if (!parse_ip(p.server_ip, ip) || ip == 0) return "The computer's IP address isn't valid";
      if (p.opc_class.empty()) return "Choose the OPC server first";
      if (p.poll_ms < 50) return "The poll time must be 50 ms or more";
      if (p.timeout_ms < 50) return "The timeout must be 50 ms or more";
      if (p.severity < 1 || p.severity > 1000) return "The severity must be 1 to 1000";
    }
    if (p.user.empty() && !p.password.empty()) return "A password needs a user name";
    std::set<std::string> ids;
    for (const auto& s : p.signals)
      if (!is_master(p.role) && !ids.insert(s.node.empty() ? s.name : s.node).second) return s.name + ": another signal has the same name or item ID";
  } else if (is_opc(p.role)) {
    if (p.port < 1 || p.port > 65535) return "The port must be 1 to 65535";
    if (is_master(p.role) && endpoint_url(p.endpoint).empty()) return "The server's address should look like 192.168.0.10:4840";
    if (is_master(p.role) && p.poll_ms < 50) return "The poll time must be 50 ms or more";
    if (is_master(p.role) && p.timeout_ms < 50) return "The timeout must be 50 ms or more";
    if (p.user.empty() && !p.password.empty()) return "A password needs a user name";
    std::set<std::string> ids;
    for (const auto& s : p.signals) {
      if (is_master(p.role)) {
        if (s.node.empty()) return s.name + ": needs the server's node ID";
        continue;
      }
      if (!s.node.empty() && (s.node.rfind("ns=1;", 0) != 0 || s.node.size() < 8 || s.node[6] != '=')) return s.name + ": the node ID should look like ns=1;s=Name";
      if (!ids.insert(s.node.empty() ? "ns=1;s=" + s.name : s.node).second) return s.name + ": another signal has the same name or node ID";
    }
  } else {
    // A device may start without a name, like a new one from the box: the PLC or a tool names it.
    if (p.role != Role::PnDevice || !p.station.empty())
      if (const std::string e = check_station_name(p.station); !e.empty()) return e;
    if (p.role == Role::PnController) {
      if (const std::string e = check_station_name(p.peer); !e.empty()) return "Device: " + e;
      if (p.peer == p.station) return "The device and the controller need different names";
      if (!parse_ip(p.peer_ip, ip) || ip == 0) return "The device's IP address isn't valid";
      if (p.expected.modules.empty()) return "Choose the device's GSDML file and modules first";
      if (p.cycle_ms < 1 || p.cycle_ms > 512 || (p.cycle_ms & (p.cycle_ms - 1))) return "The update time must be 1, 2, 4 ... 512 ms";
    }
  }
  for (const auto& s : p.signals) {
    if (!fits(p.role, s.area)) return s.name + ": the address type doesn't fit this role";
    if (const std::string e = check(s); !e.empty()) return s.name + ": " + e;
  }
  return "";
}

// ---------- JSON ----------

namespace {

const char* const kAreaKeys[] = {"coil", "discrete", "holding", "input", "pn_input", "pn_output", "opc_write", "opc_read"};
const char* const kTypeKeys[] = {"bool", "uint8", "int8", "uint16", "int16", "uint32", "int32", "float32", "float64"};
const char* const kOrderKeys[] = {"abcd", "cdab", "badc", "dcba"};
const char* const kWaveKeys[] = {"manual", "ramp", "sine", "square", "random", "counter"};
const char* const kRoleKeys[] = {"modbus_tcp_server", "modbus_tcp_client", "modbus_rtu_slave", "modbus_rtu_master", "profinet_device", "profinet_controller",
                                  "opcua_server", "opcua_client", "opc_da_server", "opc_da_client", "opc_ae_server", "opc_ae_client"};

std::string lower(std::string s) {
  for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
  return s;
}

template <size_t N>
int key_index(const char* const (&keys)[N], const std::string& k) {
  for (size_t i = 0; i < N; ++i) if (lower(k) == keys[i]) return static_cast<int>(i);
  return -1;
}

// Values of the wrong JSON type keep the default instead of throwing.
template <typename T>
void get(const json& j, const char* k, T& out) {
  const auto it = j.find(k);
  if (it == j.end()) return;
  if constexpr (std::is_same_v<T, std::string>) { if (it->is_string()) out = it->template get<T>(); }
  else if constexpr (std::is_same_v<T, bool>) { if (it->is_boolean()) out = it->template get<T>(); }
  else if constexpr (std::is_floating_point_v<T>) { if (it->is_number()) out = it->template get<T>(); }
  else if (it->is_number_integer()) {
    const int64_t v = it->template get<int64_t>();
    if (v >= static_cast<int64_t>(std::numeric_limits<T>::min()) && v <= static_cast<int64_t>(std::numeric_limits<T>::max())) out = static_cast<T>(v);
  }
}

std::string hex(const Bytes& b) {
  static const char* d = "0123456789abcdef";
  std::string s;
  for (uint8_t c : b) (s += d[c >> 4]) += d[c & 15];
  return s;
}
Bytes unhex(const std::string& s) {
  Bytes b;
  for (size_t i = 0; i + 1 < s.size(); i += 2) b.push_back(static_cast<uint8_t>(std::strtoul(s.substr(i, 2).c_str(), nullptr, 16)));
  return b;
}

json signal_json(const Signal& s) {
  json j{{"name", s.name}, {"area", kAreaKeys[static_cast<int>(s.area)]}, {"address", s.address}, {"type", kTypeKeys[static_cast<int>(s.type)]},
         {"wave", kWaveKeys[static_cast<int>(s.wave)]}, {"value", s.value}, {"min", s.min}, {"max", s.max}, {"period", s.period_s}, {"scale", s.scale}};
  if (is_opc(s.area)) {
    j.erase("address"), j.erase("scale");
    if (!s.node.empty()) j["node"] = s.node;
  } else if (!is_modbus(s.area)) {
    j["slot"] = s.slot;
  }
  if (s.type == Type::Bool) j["bit"] = s.bit;
  if (type_bytes(s.type) >= 2) j["order"] = kOrderKeys[static_cast<int>(s.order)];
  if (!s.unit.empty()) j["unit"] = s.unit;
  return j;
}

template <typename E, size_t N>
void get_enum(const json& j, const char* k, const char* const (&keys)[N], E& out) {
  std::string v;
  get(j, k, v);
  if (const int i = key_index(keys, v); i >= 0) out = static_cast<E>(i);
}

Signal signal_from(const json& j) {
  Signal s;
  get(j, "name", s.name);
  get_enum(j, "area", kAreaKeys, s.area);
  get(j, "slot", s.slot);
  get(j, "address", s.address);
  get(j, "bit", s.bit);
  get_enum(j, "type", kTypeKeys, s.type);
  get_enum(j, "order", kOrderKeys, s.order);
  get_enum(j, "wave", kWaveKeys, s.wave);
  get(j, "value", s.value);
  get(j, "min", s.min);
  get(j, "max", s.max);
  get(j, "period", s.period_s);
  get(j, "scale", s.scale);
  get(j, "unit", s.unit);
  get(j, "node", s.node);
  return s;
}

json modules_json(const std::vector<PnModule>& mods) {
  json out = json::array();
  for (const auto& m : mods) {
    json subs = json::array();
    for (const auto& s : m.subs) {
      json params = json::array();
      for (const auto& p : s.params) params.push_back({{"index", p.index}, {"data", hex(p.data)}});
      subs.push_back({{"subslot", s.subslot}, {"ident", s.ident}, {"in", s.in}, {"out", s.out}, {"params", params}});
    }
    out.push_back({{"slot", m.slot}, {"ident", m.ident}, {"name", m.name}, {"submodules", subs}});
  }
  return out;
}

std::vector<PnModule> modules_from(const json& j, const char* key) {
  std::vector<PnModule> out;
  const auto it = j.find(key);
  if (it == j.end() || !it->is_array()) return out;
  for (const auto& jm : *it) {
    if (!jm.is_object()) continue;
    PnModule m;
    get(jm, "slot", m.slot);
    get(jm, "ident", m.ident);
    get(jm, "name", m.name);
    if (jm.contains("submodules") && jm["submodules"].is_array())
      for (const auto& js : jm["submodules"]) {
        if (!js.is_object()) continue;
        PnSubmodule s;
        get(js, "subslot", s.subslot);
        get(js, "ident", s.ident);
        get(js, "in", s.in);
        get(js, "out", s.out);
        if (js.contains("params") && js["params"].is_array())
          for (const auto& jp : js["params"]) {
            if (!jp.is_object()) continue;
            PnParam p;
            std::string d;
            get(jp, "index", p.index);
            get(jp, "data", d);
            p.data = unhex(d);
            s.params.push_back(std::move(p));
          }
        m.subs.push_back(std::move(s));
      }
    out.push_back(std::move(m));
  }
  return out;
}

}  // namespace

std::string to_json(const Profile& p) {
  json j{{"format", 1}, {"name", p.name}, {"role", kRoleKeys[static_cast<int>(p.role)]}};
  if (uses_network(p.role)) j.update({{"interface", p.iface}, {"set_ip", p.set_ip}, {"ip", p.ip}, {"prefix", p.prefix}});
  if (is_modbus(p.role)) {
    j.update({{"unit", p.unit}, {"one_based", p.one_based}});
    if (uses_network(p.role)) j["port"] = p.port;
    else j.update({{"serial", p.serial}, {"baud", p.baud}, {"parity", std::string(1, p.parity)}, {"stop_bits", p.stop_bits}});
    if (is_master(p.role)) j.update({{"poll_ms", p.poll_ms}, {"timeout_ms", p.timeout_ms}});
    else j.update({{"any_unit", p.any_unit}, {"allow_unlisted", p.allow_unlisted}, {"delay_ms", p.delay_ms}});
    if (p.role == Role::TcpClient) j["server_ip"] = p.server_ip;
  } else if (is_classic(p.role)) {
    j.update({{"user", p.user}, {"password", p.password}});
    if (is_master(p.role)) j.update({{"server_ip", p.server_ip}, {"class", p.opc_class}, {"program", p.opc_name}, {"timeout_ms", p.timeout_ms}});
    if (p.role == Role::DaClient) j["poll_ms"] = p.poll_ms;
    if (p.role == Role::AeClient) j["severity"] = p.severity;
  } else if (is_opc(p.role)) {
    j.update({{"user", p.user}, {"password", p.password}, {"encrypt", p.encrypt}});
    if (is_master(p.role)) j.update({{"endpoint", p.endpoint}, {"poll_ms", p.poll_ms}, {"timeout_ms", p.timeout_ms}});
    else j["port"] = p.port;
  } else {
    j["station"] = p.station;
    if (p.role == Role::PnController) {
      j.update({{"device_name", p.peer}, {"device_ip", p.peer_ip}, {"cycle_ms", p.cycle_ms}});
      j["device"] = {{"gsdml", p.expected.file}, {"vendor", p.expected.vendor}, {"device", p.expected.device}, {"product", p.expected.product},
                     {"min_interval", p.expected.min_interval}, {"advanced", p.expected.advanced}, {"modules", modules_json(p.expected.modules)}};
    } else {
      j["modules"] = modules_json(p.plugged);
    }
  }
  j["signals"] = json::array();
  for (const auto& s : p.signals) j["signals"].push_back(signal_json(s));
  return j.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
}

bool from_json(const std::string& text, Profile& p, std::string& error) {
  const json j = json::parse(text, nullptr, false);
  if (!j.is_object()) return error = "This isn't a FieldRack configuration file", false;
  std::string role;
  get(j, "role", role);
  const int r = key_index(kRoleKeys, role);
  if (r < 0 || !exists(static_cast<Role>(r))) return error = "The configuration has no known role", false;
  p = Profile{};
  p.role = static_cast<Role>(r);
  if (is_opc(p.role)) p.port = 4840;
  get(j, "name", p.name);
  get(j, "interface", p.iface);
  get(j, "set_ip", p.set_ip);
  get(j, "ip", p.ip);
  get(j, "prefix", p.prefix);
  get(j, "server_ip", p.server_ip);
  get(j, "port", p.port);
  get(j, "unit", p.unit);
  get(j, "endpoint", p.endpoint);
  get(j, "user", p.user);
  get(j, "password", p.password);
  get(j, "encrypt", p.encrypt);
  get(j, "class", p.opc_class);
  get(j, "program", p.opc_name);
  get(j, "severity", p.severity);
  get(j, "any_unit", p.any_unit);
  get(j, "allow_unlisted", p.allow_unlisted);
  get(j, "delay_ms", p.delay_ms);
  p.delay_ms = std::clamp(p.delay_ms, 0, 60000);
  get(j, "poll_ms", p.poll_ms);
  get(j, "timeout_ms", p.timeout_ms);
  get(j, "one_based", p.one_based);
  get(j, "serial", p.serial);
  get(j, "baud", p.baud);
  std::string parity;
  get(j, "parity", parity);
  if (parity == "N" || parity == "E" || parity == "O") p.parity = parity[0];
  get(j, "stop_bits", p.stop_bits);
  get(j, "station", p.station);
  get(j, "device_name", p.peer);
  get(j, "device_ip", p.peer_ip);
  get(j, "cycle_ms", p.cycle_ms);
  if (const auto d = j.find("device"); d != j.end() && d->is_object()) {
    get(*d, "gsdml", p.expected.file);
    get(*d, "vendor", p.expected.vendor);
    get(*d, "device", p.expected.device);
    get(*d, "product", p.expected.product);
    get(*d, "min_interval", p.expected.min_interval);
    get(*d, "advanced", p.expected.advanced);
    p.expected.modules = modules_from(*d, "modules");
  }
  p.plugged = modules_from(j, "modules");
  if (const auto s = j.find("signals"); s != j.end() && s->is_array())
    for (const auto& e : *s)
      if (e.is_object()) p.signals.push_back(signal_from(e));
  return true;
}

// ---------- CSV ----------

namespace {

std::string csv_field(const std::string& s) {
  if (s.find_first_of(",;\"\n") == std::string::npos) return s;
  std::string r = "\"";
  for (char c : s) (r += c) += c == '"' ? "\"" : "";
  return r + "\"";
}

std::string number(double v) {
  char b[32];
  snprintf(b, sizeof b, "%.10g", v);
  return b;
}

std::vector<std::string> split_csv(const std::string& line, char sep) {
  std::vector<std::string> out(1);
  bool quoted = false;
  for (size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (quoted) {
      if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') out.back() += '"', ++i;
      else if (c == '"') quoted = false;
      else out.back() += c;
    } else if (c == '"') quoted = true;
    else if (c == sep) out.emplace_back();
    else if (c != '\r') out.back() += c;
  }
  for (auto& f : out) {
    while (!f.empty() && f.front() == ' ') f.erase(0, 1);
    while (!f.empty() && f.back() == ' ') f.pop_back();
  }
  return out;
}

}  // namespace

std::string to_csv(const std::vector<Signal>& signals) {
  std::string out = "name,area,slot,address,bit,type,order,wave,value,min,max,period,scale,unit,node\n";
  for (const auto& s : signals) {
    out += csv_field(s.name) + "," + kAreaKeys[static_cast<int>(s.area)] + "," + (is_modbus(s.area) || is_opc(s.area) ? "" : std::to_string(s.slot)) + "," +
           std::to_string(s.address) + "," + std::to_string(s.bit) + "," + kTypeKeys[static_cast<int>(s.type)] + "," +
           kOrderKeys[static_cast<int>(s.order)] + "," + kWaveKeys[static_cast<int>(s.wave)] + "," + number(s.value) + "," + number(s.min) + "," +
           number(s.max) + "," + number(s.period_s) + "," + number(s.scale) + "," + csv_field(s.unit) + "," + csv_field(s.node) + "\n";
  }
  return out;
}

bool from_csv(const std::string& text, std::vector<Signal>& signals, std::string& error) {
  std::istringstream in(text.rfind("\xEF\xBB\xBF", 0) == 0 ? text.substr(3) : text);  // Excel writes a BOM
  std::string line;
  if (!std::getline(in, line)) return error = "The file is empty", false;
  const char sep = std::count(line.begin(), line.end(), ';') > std::count(line.begin(), line.end(), ',') ? ';' : ',';
  std::map<std::string, size_t> col;
  const auto head = split_csv(line, sep);
  for (size_t i = 0; i < head.size(); ++i) col[lower(head[i])] = i;
  for (const char* need : {"name", "area", "type"})
    if (!col.count(need)) return error = std::string("The first line has no column \"") + need + "\"", false;
  if (!col.count("address") && !col.count("node")) return error = "The first line has no column \"address\" or \"node\"", false;
  std::vector<Signal> out;
  for (int n = 2; std::getline(in, line); ++n) {
    const auto f = split_csv(line, sep);
    if (f.size() == 1 && f[0].empty()) continue;
    const std::string where = "Line " + std::to_string(n) + ": ";
    const auto at = [&](const char* k) { const auto c = col.find(k); return c != col.end() && c->second < f.size() ? f[c->second] : std::string(); };
    bool ok = true;
    const auto num = [&](const char* k, double dflt) {
      const std::string v = at(k);
      double d = dflt;
      if (!v.empty() && !parse_value(v, d)) {
        if (ok) error = where + "\"" + v + "\" isn't a number";
        ok = false;
      }
      return d;
    };
    const auto pick = [&](const char* k, const auto& keys, int dflt) {
      const std::string v = at(k);
      const int i = v.empty() ? dflt : key_index(keys, v);
      if (i < 0) {
        if (ok) error = where + "\"" + v + "\" isn't a known " + k;
        ok = false;
      }
      return i;
    };
    const auto whole = [&](const char* k, double dflt) { return static_cast<int>(std::clamp(num(k, dflt), -1.0, 1e6)); };
    Signal s;
    s.name = at("name");
    s.area = static_cast<Area>(pick("area", kAreaKeys, -1));
    s.slot = whole("slot", 1);
    s.address = whole("address", 0);
    s.bit = whole("bit", 0);
    s.type = static_cast<Type>(pick("type", kTypeKeys, -1));
    s.order = static_cast<Order>(pick("order", kOrderKeys, 0));
    s.wave = static_cast<Wave>(pick("wave", kWaveKeys, 0));
    s.value = num("value", 0);
    s.min = num("min", 0);
    s.max = num("max", 100);
    s.period_s = num("period", 10);
    s.scale = num("scale", 1);
    s.unit = at("unit");
    s.node = at("node");
    if (!ok) return false;
    if (const std::string e = check(s); !e.empty()) return error = where + e, false;
    out.push_back(std::move(s));
    if (out.size() > 2000) return error = "At most 2000 signals", false;
  }
  if (out.empty()) return error = "The file has no signals", false;
  signals = std::move(out);
  return true;
}

}  // namespace fieldrack::sim
