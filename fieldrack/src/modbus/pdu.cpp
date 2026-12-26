#include "modbus/pdu.h"

#include <algorithm>

namespace fieldrack::modbus {

using sim::Area;
using sim::Signal;

const char* exception_text(int code) {
  switch (code) {
    case kIllegalFunction: return "Illegal function";
    case kIllegalAddress: return "Illegal data address";
    case kIllegalValue: return "Illegal data value";
    case kDeviceFailure: return "Server device failure";
    case kAcknowledge: return "Acknowledge (still working)";
    case kBusy: return "Server device busy";
    case 8: return "Memory parity error";
    case kGatewayPath: return "Gateway path unavailable";
    case kGatewayTarget: return "Gateway target didn't respond";
    default: return "Unknown exception";
  }
}

const char* function_name(int fc) {
  switch (fc) {
    case 1: return "Read coils";
    case 2: return "Read discrete inputs";
    case 3: return "Read holding registers";
    case 4: return "Read input registers";
    case 5: return "Write coil";
    case 6: return "Write register";
    case 8: return "Diagnostics";
    case 15: return "Write coils";
    case 16: return "Write registers";
    case 22: return "Mask write register";
    case 23: return "Read/write registers";
    case 43: return "Device identification";
    default: return "Function";
  }
}

// ---------- slave ----------

Memory::Memory() : coil(65536), discrete(65536), holding(65536), input(65536) {
  for (auto& l : listed) l.resize(65536);
}

void Memory::list(const Signal& s) {
  auto& l = listed[static_cast<int>(s.area)];
  for (int i = 0; i < sim::registers(s) && s.address + i < 65536; ++i) l[static_cast<size_t>(s.address + i)] = 1;
}

void Memory::unlist() {
  for (auto& l : listed) std::fill(l.begin(), l.end(), uint8_t{0});
}

void Memory::write(const Signal& s, double value) {
  const size_t a = static_cast<size_t>(s.address);
  if (sim::is_bit_table(s.area)) {
    (s.area == Area::Coil ? coil : discrete)[a] = value != 0;
    return;
  }
  auto& regs = s.area == Area::Holding ? holding : input;
  uint8_t b[8] = {};
  const size_t n = static_cast<size_t>(sim::registers(s));
  if (a + n > 65536) return;
  for (size_t i = 0; i < n; ++i) b[2 * i] = static_cast<uint8_t>(regs[a + i] >> 8), b[2 * i + 1] = static_cast<uint8_t>(regs[a + i]);
  sim::encode(s, value, b);
  for (size_t i = 0; i < n; ++i) regs[a + i] = static_cast<uint16_t>(b[2 * i] << 8 | b[2 * i + 1]);
}

double Memory::read(const Signal& s) const {
  const size_t a = static_cast<size_t>(s.address);
  if (sim::is_bit_table(s.area)) return (s.area == Area::Coil ? coil : discrete)[a];
  const auto& regs = s.area == Area::Holding ? holding : input;
  uint8_t b[8] = {};
  const size_t n = static_cast<size_t>(sim::registers(s));
  if (a + n > 65536) return 0;
  for (size_t i = 0; i < n; ++i) b[2 * i] = static_cast<uint8_t>(regs[a + i] >> 8), b[2 * i + 1] = static_cast<uint8_t>(regs[a + i]);
  return sim::decode(s, b);
}

Bytes exception(uint8_t function, uint8_t code) { return {static_cast<uint8_t>(function | 0x80), code}; }

Bytes answer(Memory& m, const Bytes& req, bool strict, std::string* wrote) {
  if (req.empty()) return {};
  Reader r(req);
  const uint8_t fc = r.u8();
  const auto fail = [&](uint8_t code) { return exception(fc, code); };
  const auto allowed = [&](Area area, size_t at, size_t n) {
    if (at + n > 65536) return false;
    const auto& l = m.listed[static_cast<int>(area)];
    return !strict || std::all_of(l.begin() + static_cast<long>(at), l.begin() + static_cast<long>(at + n), [](uint8_t x) { return x != 0; });
  };
  const auto note = [&](const std::string& t) { if (wrote) *wrote = t; };
  Writer w;
  w.u8(fc);
  switch (fc) {
    case 1:
    case 2: {
      const size_t at = r.u16(), n = r.u16();
      if (!r.ok() || r.left() || n < 1 || n > 2000) return fail(kIllegalValue);
      const Area area = fc == 1 ? Area::Coil : Area::Discrete;
      if (!allowed(area, at, n)) return fail(kIllegalAddress);
      const auto& t = fc == 1 ? m.coil : m.discrete;
      w.u8((n + 7) / 8);
      for (size_t i = 0; i < n; i += 8) {
        unsigned v = 0;
        for (size_t k = 0; k < 8 && i + k < n; ++k) v |= static_cast<unsigned>(t[at + i + k]) << k;
        w.u8(v);
      }
      return w.b;
    }
    case 3:
    case 4: {
      const size_t at = r.u16(), n = r.u16();
      if (!r.ok() || r.left() || n < 1 || n > 125) return fail(kIllegalValue);
      if (!allowed(fc == 3 ? Area::Holding : Area::InputReg, at, n)) return fail(kIllegalAddress);
      const auto& t = fc == 3 ? m.holding : m.input;
      w.u8(2 * n);
      for (size_t i = 0; i < n; ++i) w.u16(t[at + i]);
      return w.b;
    }
    case 5: {
      const size_t at = r.u16();
      const unsigned v = r.u16();
      if (!r.ok() || r.left() || (v != 0 && v != 0xFF00)) return fail(kIllegalValue);
      if (!allowed(Area::Coil, at, 1)) return fail(kIllegalAddress);
      m.coil[at] = v != 0;
      note("coil " + std::to_string(at) + " = " + (v ? "ON" : "OFF"));
      return req;
    }
    case 6: {
      const size_t at = r.u16();
      const uint16_t v = r.u16();
      if (!r.ok() || r.left()) return fail(kIllegalValue);
      if (!allowed(Area::Holding, at, 1)) return fail(kIllegalAddress);
      m.holding[at] = v;
      note("HR " + std::to_string(at) + " = " + std::to_string(v));
      return req;
    }
    case 8: {  // only "return query data": the usual line test
      if (r.u16() != 0 || !r.ok()) return fail(kIllegalFunction);
      return req;
    }
    case 15: {
      const size_t at = r.u16(), n = r.u16(), bytes = r.u8();
      if (!r.ok() || n < 1 || n > 1968 || bytes != (n + 7) / 8 || r.left() != bytes) return fail(kIllegalValue);
      if (!allowed(Area::Coil, at, n)) return fail(kIllegalAddress);
      const uint8_t* d = r.here();
      for (size_t i = 0; i < n; ++i) m.coil[at + i] = d[i / 8] >> (i % 8) & 1;
      note(std::to_string(n) + " coils from " + std::to_string(at));
      return w.u16(static_cast<unsigned>(at)).u16(static_cast<unsigned>(n)).b;
    }
    case 16: {
      const size_t at = r.u16(), n = r.u16(), bytes = r.u8();
      if (!r.ok() || n < 1 || n > 123 || bytes != 2 * n || r.left() != bytes) return fail(kIllegalValue);
      if (!allowed(Area::Holding, at, n)) return fail(kIllegalAddress);
      for (size_t i = 0; i < n; ++i) m.holding[at + i] = r.u16();
      note(std::to_string(n) + " registers from HR " + std::to_string(at));
      return w.u16(static_cast<unsigned>(at)).u16(static_cast<unsigned>(n)).b;
    }
    case 22: {
      const size_t at = r.u16();
      const unsigned a = r.u16(), o = r.u16();
      if (!r.ok() || r.left()) return fail(kIllegalValue);
      if (!allowed(Area::Holding, at, 1)) return fail(kIllegalAddress);
      m.holding[at] = static_cast<uint16_t>((m.holding[at] & a) | (o & ~a));
      note("HR " + std::to_string(at) + " masked = " + std::to_string(m.holding[at]));
      return req;
    }
    case 23: {
      const size_t rat = r.u16(), rn = r.u16(), wat = r.u16(), wn = r.u16(), bytes = r.u8();
      if (!r.ok() || rn < 1 || rn > 125 || wn < 1 || wn > 121 || bytes != 2 * wn || r.left() != bytes) return fail(kIllegalValue);
      if (!allowed(Area::Holding, rat, rn) || !allowed(Area::Holding, wat, wn)) return fail(kIllegalAddress);
      for (size_t i = 0; i < wn; ++i) m.holding[wat + i] = r.u16();  // the write comes first
      note(std::to_string(wn) + " registers from HR " + std::to_string(wat));
      w.u8(2 * rn);
      for (size_t i = 0; i < rn; ++i) w.u16(m.holding[rat + i]);
      return w.b;
    }
    case 43: {  // read device identification, basic objects
      const uint8_t mei = r.u8(), code = r.u8(), object = r.u8();
      if (!r.ok() || mei != 14) return fail(kIllegalFunction);
      static const std::string objects[] = {"FieldRack", "Simulator", "V" FIELDRACK_VERSION};
      if (code < 1 || code > 4) return fail(kIllegalValue);
      if (code == 4 && object > 2) return fail(kIllegalAddress);
      const unsigned first = object > 2 ? 0 : object, last = code == 4 ? first : 2;
      w.u8(14).u8(code).u8(0x81).u8(0).u8(0).u8(last - first + 1);
      for (unsigned i = first; i <= last; ++i) w.u8(i).u8(static_cast<unsigned>(objects[i].size())).text(objects[i]);
      return w.b;
    }
    default: return fail(kIllegalFunction);
  }
}

// ---------- master ----------

std::vector<Block> plan(const std::vector<Signal>& signals) {
  std::vector<size_t> order;
  for (size_t i = 0; i < signals.size(); ++i)
    if (sim::is_modbus(signals[i].area)) order.push_back(i);
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    const Signal &x = signals[a], &y = signals[b];
    return x.area != y.area ? x.area < y.area : x.address < y.address;
  });
  std::vector<Block> out;
  for (size_t i : order) {
    const Signal& s = signals[i];
    const int end = s.address + sim::registers(s);
    const int limit = sim::is_bit_table(s.area) ? 2000 : 125;
    if (!out.empty()) {
      Block& b = out.back();
      if (b.area == s.area && s.address <= b.address + b.count && end - b.address <= limit) {
        b.count = std::max(b.count, end - b.address);
        b.signals.push_back(i);
        continue;
      }
    }
    out.push_back({s.area, s.address, end - s.address, {i}});
  }
  return out;
}

Bytes read_request(const Block& b) {
  static const unsigned fc[] = {1, 2, 3, 4};
  return Writer().u8(fc[static_cast<int>(b.area)]).u16(static_cast<unsigned>(b.address)).u16(static_cast<unsigned>(b.count)).b;
}

std::string read_answer(const Block& b, const Bytes& pdu, Bytes& data) {
  const Bytes req = read_request(b);
  if (const std::string e = check_answer(req, pdu); !e.empty()) return e;
  const size_t want = sim::is_bit_table(b.area) ? static_cast<size_t>(b.count + 7) / 8 : 2 * static_cast<size_t>(b.count);
  if (pdu.size() != want + 2 || pdu[1] != want) return "The answer has the wrong length";
  data.assign(pdu.begin() + 2, pdu.end());
  return "";
}

double block_value(const Block& b, const Bytes& data, const Signal& s) {
  const size_t at = static_cast<size_t>(s.address - b.address);
  if (sim::is_bit_table(b.area)) return data[at / 8] >> (at % 8) & 1;
  return sim::decode(s, data.data() + 2 * at);
}

Bytes write_request(const Signal& s, double value) {
  const unsigned at = static_cast<unsigned>(s.address);
  if (s.area == Area::Coil) return Writer().u8(5).u16(at).u16(value != 0 ? 0xFF00 : 0).b;
  if (s.area != Area::Holding) return {};
  if (s.type == sim::Type::Bool) {
    const unsigned mask = 1u << s.bit;
    return Writer().u8(22).u16(at).u16(0xFFFF & ~mask).u16(value != 0 ? mask : 0).b;
  }
  uint8_t b[8] = {};
  sim::encode(s, value, b);
  const unsigned n = static_cast<unsigned>(sim::registers(s));
  if (n == 1) return Writer().u8(6).u16(at).bytes(b, 2).b;
  return Writer().u8(16).u16(at).u16(n).u8(2 * n).bytes(b, 2 * n).b;
}

std::string check_answer(const Bytes& req, const Bytes& pdu) {
  if (pdu.empty() || req.empty()) return "Empty answer";
  if (pdu[0] == (req[0] | 0x80)) return pdu.size() > 1 ? exception_text(pdu[1]) : "Exception without a code";
  if (pdu[0] != req[0]) return "The answer is for another function";
  if ((req[0] == 5 || req[0] == 6 || req[0] == 22) && pdu != req) return "The device answered a different value";
  if ((req[0] == 15 || req[0] == 16) && (pdu.size() != 5 || !std::equal(pdu.begin(), pdu.end(), req.begin()))) return "The device confirmed other addresses";
  return "";
}

// ---------- framing ----------

uint16_t crc16(const uint8_t* p, size_t n) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < n; ++i) {
    crc ^= p[i];
    for (int k = 0; k < 8; ++k) crc = static_cast<uint16_t>(crc & 1 ? crc >> 1 ^ 0xA001 : crc >> 1);
  }
  return crc;
}

Bytes rtu_frame(uint8_t unit, const Bytes& pdu) {
  Writer w;
  w.u8(unit).bytes(pdu);
  const uint16_t c = crc16(w.b.data(), w.size());
  return w.u8(c & 0xff).u8(c >> 8).b;  // the CRC goes low byte first
}

int rtu_length(const uint8_t* p, size_t n, bool request) {
  if (n < 2) return 0;
  const int fc = p[1];
  if (!request && fc & 0x80) return 5;
  const auto counted = [&](size_t at) { return n > at ? static_cast<int>(at) + 1 + p[at] + 2 : 0; };
  switch (fc) {
    case 1: case 2: case 3: case 4: return request ? 8 : counted(2);
    case 5: case 6: case 8: return 8;
    case 15: case 16: return request ? counted(6) : 8;
    case 22: return 10;
    case 23: return request ? counted(10) : counted(2);
    case 43: {
      if (request) return 7;
      size_t at = 8;  // unit fc mei code conformity more next count
      if (n < at) return 0;
      for (int i = p[7]; i > 0; --i) {
        if (n < at + 2) return 0;
        at += 2u + p[at + 1];
      }
      return static_cast<int>(at) + 2;
    }
    default: return -1;
  }
}

Bytes tcp_frame(uint16_t tid, uint8_t unit, const Bytes& pdu) {
  return Writer().u16(tid).u16(0).u16(static_cast<unsigned>(pdu.size() + 1)).u8(unit).bytes(pdu).b;
}

}  // namespace fieldrack::modbus
