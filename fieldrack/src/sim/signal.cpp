#include "sim/signal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace fieldrack::sim {

bool is_modbus(Area a) { return a <= Area::InputReg; }
bool is_opc(Area a) { return a >= Area::OpcWrite; }
bool is_bit_table(Area a) { return a == Area::Coil || a == Area::Discrete; }

int type_bytes(Type t) {
  switch (t) {
    case Type::Bool: case Type::U8: case Type::I8: return 1;
    case Type::U16: case Type::I16: return 2;
    case Type::U32: case Type::I32: case Type::F32: return 4;
    case Type::F64: return 8;
  }
  return 1;
}

int wire_bytes(const Signal& s) {
  const int n = type_bytes(s.type);
  // A Modbus register is two bytes, also for a bit or a byte in it.
  return is_modbus(s.area) && !is_bit_table(s.area) ? std::max(2, n) : n;
}

int registers(const Signal& s) { return is_bit_table(s.area) ? 1 : wire_bytes(s) / 2; }

const char* area_name(Area a) {
  static const char* n[] = {"Coil", "Discrete input", "Holding register", "Input register", "Input (device > PLC)", "Output (PLC > device)", "Read and write", "Read only"};
  return n[static_cast<int>(a)];
}
const char* type_name(Type t) {
  static const char* n[] = {"BOOL", "UINT8", "INT8", "UINT16", "INT16", "UINT32", "INT32", "FLOAT32", "FLOAT64"};
  return n[static_cast<int>(t)];
}
const char* order_name(Order o) {
  static const char* n[] = {"ABCD", "CDAB", "BADC", "DCBA"};
  return n[static_cast<int>(o)];
}
const char* wave_name(Wave w) {
  static const char* n[] = {"Manual", "Ramp", "Sine", "Square", "Random", "Counter"};
  return n[static_cast<int>(w)];
}

std::string address_text(const Signal& s, bool one_based) {
  char b[48];
  const bool bit = s.type == Type::Bool;
  if (is_opc(s.area)) return s.node.empty() ? s.name : s.node;
  switch (s.area) {
    case Area::PnInput:
    case Area::PnOutput: {
      const char d = s.area == Area::PnInput ? 'I' : 'Q';
      if (bit) snprintf(b, sizeof b, "S%d %c%d.%d", s.slot, d, s.address, s.bit);
      else snprintf(b, sizeof b, "S%d %c%c%d", s.slot, d, type_bytes(s.type) == 1 ? 'B' : type_bytes(s.type) == 2 ? 'W' : 'D', s.address);
      return b;
    }
    default: {
      static const char* pre[] = {"CO", "DI", "HR", "IR"};
      static const int base[] = {0, 1, 4, 3};  // the classic 0xxxx 1xxxx 4xxxx 3xxxx numbering
      const int a = static_cast<int>(s.area);
      if (one_based) snprintf(b, sizeof b, s.address < 9999 ? "%d%04d" : "%d%05d", base[a], s.address + 1);
      else snprintf(b, sizeof b, "%s %d", pre[a], s.address);
      std::string r = b;
      if (bit && !is_bit_table(s.area)) r += "." + std::to_string(s.bit);
      return r;
    }
  }
}

std::string check(const Signal& s) {
  if (s.name.empty()) return "The signal needs a name";
  if (is_bit_table(s.area) && s.type != Type::Bool) return "Coils and discrete inputs are BOOL";
  if (is_modbus(s.area)) {
    if (s.address < 0 || s.address + registers(s) > 65536) return "The address must be 0 to 65535";
    if (s.bit < 0 || s.bit > 15) return "The bit must be 0 to 15";
  } else if (!is_opc(s.area)) {
    if (s.slot < 0 || s.slot >= kPnSlots) return "The slot must be 0 to 127";
    if (s.address < 0 || s.address + wire_bytes(s) > kPnSlotBytes) return "The value must fit in the slot's first 256 bytes";
    if (s.bit < 0 || s.bit > 7) return "The bit must be 0 to 7";
  }
  if (!(s.scale != 0) || !std::isfinite(s.scale)) return "The scale can't be 0";
  if (s.wave != Wave::Manual && !(s.period_s > 0)) return "The period must be above 0";
  return "";
}

namespace {

// Big-endian bytes <-> the chosen order, for values of 4 or 8 bytes. Every order is its own inverse.
void reorder(Order o, uint8_t* p, int n) {
  if (o == Order::ABCD) return;
  if (o == Order::BADC || o == Order::DCBA)
    for (int i = 0; i + 1 < n; i += 2) std::swap(p[i], p[i + 1]);
  if (o == Order::CDAB || o == Order::DCBA)
    for (int i = 0, j = n - 2; i < j; i += 2, j -= 2) {
      std::swap(p[i], p[j]);
      std::swap(p[i + 1], p[j + 1]);
    }
}

double clamp_to(double v, double lo, double hi) {
  if (std::isnan(v)) return 0;
  return std::clamp(std::round(v), lo, hi);
}

void put(uint64_t v, uint8_t* p, int n) {
  for (int i = n - 1; i >= 0; --i, v >>= 8) p[i] = static_cast<uint8_t>(v);
}

uint64_t get(const uint8_t* p, int n) {
  uint64_t v = 0;
  for (int i = 0; i < n; ++i) v = v << 8 | p[i];
  return v;
}

}  // namespace

void encode(const Signal& s, double value, uint8_t* out) {
  const int n = wire_bytes(s);
  if (s.type == Type::Bool) {
    // Bit 0 is the least significant bit of the register (or byte).
    const int byte = n - 1 - s.bit / 8;
    if (byte < 0) return;
    const uint8_t mask = static_cast<uint8_t>(1u << (s.bit % 8));
    if (value != 0) out[byte] = static_cast<uint8_t>(out[byte] | mask);
    else out[byte] = static_cast<uint8_t>(out[byte] & ~mask);
    return;
  }
  const double raw = value / s.scale;
  switch (s.type) {
    case Type::U8: case Type::U16:
      put(static_cast<uint64_t>(clamp_to(raw, 0, s.type == Type::U8 ? 255 : 65535)), out, n);
      break;
    case Type::U32: put(static_cast<uint64_t>(clamp_to(raw, 0, 4294967295.0)), out, n); break;
    case Type::I8: put(static_cast<uint64_t>(static_cast<int64_t>(clamp_to(raw, -128, 127))), out, n); break;
    case Type::I16: put(static_cast<uint64_t>(static_cast<int64_t>(clamp_to(raw, -32768, 32767))), out, n); break;
    case Type::I32: put(static_cast<uint64_t>(static_cast<int64_t>(clamp_to(raw, -2147483648.0, 2147483647.0))), out, n); break;
    case Type::F32: {
      const float f = static_cast<float>(raw);
      uint32_t u;
      memcpy(&u, &f, 4);
      put(u, out, 4);
      break;
    }
    case Type::F64: {
      uint64_t u;
      memcpy(&u, &raw, 8);
      put(u, out, 8);
      break;
    }
    case Type::Bool: break;
  }
  if (n >= 2) reorder(s.order, out, n);
}

double decode(const Signal& s, const uint8_t* in) {
  const int n = wire_bytes(s);
  if (s.type == Type::Bool) {
    const int byte = n - 1 - s.bit / 8;
    return byte >= 0 && in[byte] >> (s.bit % 8) & 1;
  }
  uint8_t b[8];
  memcpy(b, in, static_cast<size_t>(n));
  if (n >= 2) reorder(s.order, b, n);
  const uint64_t u = get(b, n);
  double raw = 0;
  switch (s.type) {
    case Type::U8: raw = static_cast<double>(u & 0xff); break;
    case Type::I8: raw = static_cast<int8_t>(u); break;
    case Type::U16: raw = static_cast<uint16_t>(u); break;
    case Type::I16: raw = static_cast<int16_t>(u); break;
    case Type::U32: raw = static_cast<uint32_t>(u); break;
    case Type::I32: raw = static_cast<int32_t>(u); break;
    case Type::F32: {
      const uint32_t v = static_cast<uint32_t>(u);
      float f;
      memcpy(&f, &v, 4);
      raw = f;
      break;
    }
    case Type::F64: memcpy(&raw, &u, 8); break;
    case Type::Bool: break;
  }
  return raw * s.scale;
}

double wave_value(const Signal& s, double t, unsigned seed) {
  if (s.wave == Wave::Manual) return s.value;
  const double period = s.period_s > 0 ? s.period_s : 1;
  const double phase = t / period - std::floor(t / period);
  const double lo = std::min(s.min, s.max), hi = std::max(s.min, s.max), span = hi - lo;
  const bool boolean = s.type == Type::Bool;
  double v = lo;
  switch (s.wave) {
    case Wave::Ramp: v = lo + span * phase; break;
    case Wave::Sine: v = lo + span * (0.5 - 0.5 * std::cos(2 * M_PI * phase)); break;
    case Wave::Square: v = phase < 0.5 ? hi : lo; break;
    case Wave::Random: {
      // A hash of the step number: the same signal gives the same series on every run.
      uint64_t h = static_cast<uint64_t>(t / period) * 0x9E3779B97F4A7C15ull + seed * 0xBF58476D1CE4E5B9ull;
      h ^= h >> 31;
      h *= 0x94D049BB133111EBull;
      h ^= h >> 29;
      v = lo + span * (static_cast<double>(h >> 11) / 9007199254740992.0);
      break;
    }
    case Wave::Counter: {
      const double steps = std::floor(t / period);
      v = lo + (span >= 1 ? std::fmod(steps, std::floor(span) + 1) : 0);
      break;
    }
    case Wave::Manual: break;
  }
  if (boolean) {
    if (s.wave == Wave::Square) return phase < 0.5;
    if (s.wave == Wave::Counter) return static_cast<int64_t>(t / period) & 1;
    return span > 0 ? v > lo + span / 2 : phase >= 0.5;
  }
  return v;
}

std::string value_text(const Signal& s, double v, bool with_unit) {
  if (s.type == Type::Bool) return v != 0 ? "ON" : "OFF";
  char b[40];
  const bool whole = s.type != Type::F32 && s.type != Type::F64 && s.scale == std::floor(s.scale);
  if (std::isnan(v)) snprintf(b, sizeof b, "NaN");
  else if (std::isinf(v)) snprintf(b, sizeof b, v > 0 ? "inf" : "-inf");
  else if (whole) snprintf(b, sizeof b, "%.0f", v);
  else snprintf(b, sizeof b, std::fabs(v) >= 1e7 || (v != 0 && std::fabs(v) < 1e-3) ? "%.4g" : std::fabs(v) >= 1000 ? "%.1f" : "%.3f", v);
  std::string r = b;
  if (!whole && r.find('.') != std::string::npos && r.find('e') == std::string::npos) {
    while (r.back() == '0') r.pop_back();
    if (r.back() == '.') r += '0';
  }
  if (with_unit && !s.unit.empty()) r += " " + s.unit;
  return r;
}

bool value_range(const Signal& s, double& lo, double& hi) {
  switch (s.type) {
    case Type::Bool: lo = 0, hi = 1; return true;
    case Type::U8: lo = 0, hi = 255; break;
    case Type::I8: lo = -128, hi = 127; break;
    case Type::U16: lo = 0, hi = 65535; break;
    case Type::I16: lo = -32768, hi = 32767; break;
    case Type::U32: lo = 0, hi = 4294967295.0; break;
    case Type::I32: lo = -2147483648.0, hi = 2147483647.0; break;
    case Type::F32: case Type::F64: return false;
  }
  lo *= s.scale, hi *= s.scale;
  if (lo > hi) std::swap(lo, hi);
  return true;
}

std::string check_value(const Signal& s, double v) {
  if (!std::isfinite(v)) return "That isn't a number";
  double lo = 0, hi = 0;
  if (!value_range(s, lo, hi)) {
    const bool fits = s.type == Type::F64 || std::fabs(v / s.scale) <= static_cast<double>(std::numeric_limits<float>::max());
    return fits ? "" : "Too large for FLOAT32";
  }
  if (s.type == Type::Bool) return v == 0 || v == 1 ? "" : "BOOL is 0 or 1";
  // Half a step of room, for limits that aren't exact in binary (6553.5).
  if (v >= lo - std::fabs(s.scale) / 2 && v <= hi + std::fabs(s.scale) / 2) return "";
  Signal plain = s;
  plain.unit.clear();
  return std::string(type_name(s.type)) + " holds " + value_text(plain, lo) + " to " + value_text(plain, hi);
}

bool parse_value(const std::string& text, double& out) {
  std::string t;
  for (char c : text)
    if (c != ' ' && c != '_') t += static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c == ',' ? '.' : c);
  if (t == "on" || t == "true") return out = 1, true;
  if (t == "off" || t == "false") return out = 0, true;
  if (t.empty()) return false;
  char* end = nullptr;
  const double v = t.rfind("0x", 0) == 0 ? static_cast<double>(std::strtoull(t.c_str() + 2, &end, 16)) : std::strtod(t.c_str(), &end);
  if (!end || *end || end == t.c_str() + 2 * (t.rfind("0x", 0) == 0) || !std::isfinite(v)) return false;
  out = v;
  return true;
}

}  // namespace fieldrack::sim
