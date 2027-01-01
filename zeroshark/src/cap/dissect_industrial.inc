// Industrial protocols: Modbus/TCP, PROFINET (RT, DCP, PTCP, alarms, connect/read/write over
// DCE/RPC) and OPC UA binary. Included inside class Decoder in dissect.cpp (it uses its helpers).

  uint32_t le32(size_t o) const {
    return have(o, 4) ? (uint32_t(d_[o]) | uint32_t(d_[o + 1]) << 8 | uint32_t(d_[o + 2]) << 16 | uint32_t(d_[o + 3]) << 24) : 0;
  }
  uint64_t le64(size_t o) const { return have(o, 8) ? (uint64_t(le32(o)) | uint64_t(le32(o + 4)) << 32) : 0; }

  // ---------- Modbus/TCP ----------

  static const char* modbus_func_name(uint8_t f) {
    switch (f) {
      case 1: return "Read Coils";
      case 2: return "Read Discrete Inputs";
      case 3: return "Read Holding Registers";
      case 4: return "Read Input Registers";
      case 5: return "Write Single Coil";
      case 6: return "Write Single Register";
      case 7: return "Read Exception Status";
      case 8: return "Diagnostics";
      case 11: return "Get Comm Event Counter";
      case 12: return "Get Comm Event Log";
      case 15: return "Write Multiple Coils";
      case 16: return "Write Multiple Registers";
      case 17: return "Report Server ID";
      case 20: return "Read File Record";
      case 21: return "Write File Record";
      case 22: return "Mask Write Register";
      case 23: return "Read/Write Multiple Registers";
      case 24: return "Read FIFO Queue";
      case 43: return "Read Device Identification";
      default: return nullptr;
    }
  }

  static const char* modbus_exception_name(uint8_t c) {
    switch (c) {
      case 1: return "Illegal function";
      case 2: return "Illegal data address";
      case 3: return "Illegal data value";
      case 4: return "Server device failure";
      case 5: return "Acknowledge";
      case 6: return "Server device busy";
      case 8: return "Memory parity error";
      case 10: return "Gateway path unavailable";
      case 11: return "Gateway target device failed to respond";
      default: return nullptr;
    }
  }

  bool modbus_header_ok(size_t p, size_t end) const {
    return p + 8 <= end && be16(p + 2) == 0 && be16(p + 4) >= 2 && be16(p + 4) <= 254;
  }

  void modbus(size_t o, size_t n, bool query) {
    const size_t end = std::min(cap_, o + n);
    if (!modbus_header_ok(o, end)) return data(o, n);
    push(Proto::ModbusTcp);
    std::string info;
    size_t p = o;
    for (int count = 0; count < 16 && modbus_header_ok(p, end); ++count) {
      const uint16_t tid = be16(p), len = be16(p + 4);
      const uint8_t unit = u8(p + 6), fc = u8(p + 7);
      const size_t adu_end = std::min(end, p + 6 + len);
      layer(fmt("Modbus/TCP, Transaction %u, Unit %u", tid, unit), p, 6u + len);
      field(fmt("Transaction identifier: %u", tid), p, 2);
      field("Protocol identifier: 0 (Modbus)", p + 2, 2);
      field(fmt("Length: %u", len), p + 4, 2);
      field(fmt("Unit identifier: %u", unit), p + 6, 1);
      num("mbtcp.trans_id", tid, p, 2);
      num("mbtcp.unit_id", unit, p + 6, 1);
      num("mbtcp.len", len, p + 4, 2);
      const std::string one = modbus_pdu(p + 7, adu_end, fc, query);
      info += (info.empty() ? "" : "; ") + one;
      if (p + 6 + len > end) {
        field("[The rest is in the next segment]", end, 0);
        break;
      }
      p += 6u + len;
    }
    r_.info = info;
  }

  // Up to `shown` 16-bit registers from `at`, as "1, 2, 3 ...", with a field and a value for each.
  std::string modbus_registers(size_t at, size_t count, size_t end, uint32_t first, bool with_addr, size_t shown = 8) {
    std::string s;
    for (size_t i = 0; i < count && at + 2 * i + 2 <= end; ++i) {
      const uint16_t v = be16(at + 2 * i);
      if (with_addr) field(fmt("Register %u: %u (0x%04x)", first + static_cast<uint32_t>(i), v, v), at + 2 * i, 2);
      else field(fmt("Register value %zu: %u (0x%04x)", i + 1, v, v), at + 2 * i, 2);
      num("modbus.regval_uint16", v, at + 2 * i, 2);
      if (i < shown) s += (i ? ", " : "") + std::to_string(v);
      else if (i == shown) s += " ...";
    }
    return s;
  }

  std::string modbus_bits(size_t at, size_t count, size_t end) {
    std::string s;
    for (size_t i = 0; i < count && i < 2040; ++i) {
      const size_t b = at + i / 8;
      if (b >= end) break;
      const int v = (u8(b) >> (i % 8)) & 1;
      if (i < 64) field(fmt("Bit %zu: %s", i, v ? "ON" : "OFF"), b, 1, 2);
      num("modbus.bitval", v, b, 1);
      if (i < 16) s += v ? "1" : "0";
      else if (i == 16) s += " ...";
    }
    return s;
  }

  std::string modbus_pdu(size_t q, size_t e, uint8_t fc, bool query) {
    const uint8_t f = fc & 0x7f;
    const char* fn = modbus_func_name(f);
    const std::string fname = fn ? fn : fmt("Function %u", f);
    const char* dir = query ? "Query" : "Response";
    layer(fmt("Modbus, %s, %s", dir, fname.c_str()), q, e > q ? e - q : 0);
    field(fmt("Function code: %s (%u)%s", fname.c_str(), f, (fc & 0x80) ? ", exception" : ""), q, 1);
    num("modbus.func_code", f, q, 1);
    num(query ? "modbus.request" : "modbus.response", 1);
    if (fc & 0x80) {
      const uint8_t c = u8(q + 1);
      const char* cn = modbus_exception_name(c);
      field(fmt("Exception code: %s (%u)", cn ? cn : "Unknown", c), q + 1, 1);
      num("modbus.exception_code", c, q + 1, 1);
      return fmt("%s: %s, exception: %s", dir, fname.c_str(), cn ? cn : fmt("code %u", c).c_str());
    }
    std::string s = std::string(dir) + ": " + fname;
    const auto ref = [&](size_t at) {
      const uint16_t a = be16(at);
      field(fmt("Reference number: %u", a), at, 2);
      num("modbus.reference_num", a, at, 2);
      return a;
    };
    switch (f) {
      case 1:
      case 2:
      case 3:
      case 4: {
        const bool bits = f <= 2;
        if (query) {
          if (!have(q + 1, 4)) break;
          const uint16_t a = ref(q + 1), cnt = be16(q + 3);
          field(fmt("%s count: %u", bits ? "Bit" : "Word", cnt), q + 3, 2);
          num(bits ? "modbus.bit_cnt" : "modbus.word_cnt", cnt, q + 3, 2);
          s += fmt(" %u, %u %s", a, cnt, bits ? (cnt == 1 ? "bit" : "bits") : (cnt == 1 ? "register" : "registers"));
        } else {
          const uint8_t bc = u8(q + 1);
          field(fmt("Byte count: %u", bc), q + 1, 1);
          num("modbus.byte_cnt", bc, q + 1, 1);
          if (bits) s += ": " + modbus_bits(q + 2, bc * 8u, std::min(e, q + 2 + bc));
          else {
            const std::string regs = modbus_registers(q + 2, bc / 2u, std::min(e, q + 2 + bc), 0, false);
            s += fmt(", %u %s: ", bc / 2u, bc == 2 ? "register" : "registers") + regs;
          }
        }
        break;
      }
      case 5: {
        if (!have(q + 1, 4)) break;
        const uint16_t a = ref(q + 1), v = be16(q + 3);
        const char* on = v == 0xFF00 ? "ON" : v == 0 ? "OFF" : "invalid";
        field(fmt("Data: 0x%04x (%s)", v, on), q + 3, 2);
        num("modbus.data", v, q + 3, 2);
        s += fmt(" %u = %s", a, on);
        break;
      }
      case 6: {
        if (!have(q + 1, 4)) break;
        const uint16_t a = ref(q + 1), v = be16(q + 3);
        field(fmt("Register value: %u (0x%04x)", v, v), q + 3, 2);
        num("modbus.regval_uint16", v, q + 3, 2);
        s += fmt(" %u = %u", a, v);
        break;
      }
      case 15:
      case 16: {
        if (!have(q + 1, 4)) break;
        const bool bits = f == 15;
        const uint16_t a = ref(q + 1), cnt = be16(q + 3);
        field(fmt("%s count: %u", bits ? "Bit" : "Word", cnt), q + 3, 2);
        num(bits ? "modbus.bit_cnt" : "modbus.word_cnt", cnt, q + 3, 2);
        s += fmt(" %u, %u %s", a, cnt, bits ? "coils" : "registers");
        if (query) {
          const uint8_t bc = u8(q + 5);
          field(fmt("Byte count: %u", bc), q + 5, 1);
          if (bits) s += ": " + modbus_bits(q + 6, cnt, std::min(e, q + 6 + bc));
          else s += ": " + modbus_registers(q + 6, cnt, std::min(e, q + 6 + bc), a, true);
        }
        break;
      }
      case 22: {
        if (!have(q + 1, 6)) break;
        const uint16_t a = ref(q + 1);
        field(fmt("AND mask: 0x%04x", be16(q + 3)), q + 3, 2);
        field(fmt("OR mask: 0x%04x", be16(q + 5)), q + 5, 2);
        s += fmt(" %u, AND 0x%04x OR 0x%04x", a, be16(q + 3), be16(q + 5));
        break;
      }
      case 23: {
        if (query) {
          if (!have(q + 1, 9)) break;
          const uint16_t ra = be16(q + 1), rc = be16(q + 3), wa = be16(q + 5), wc = be16(q + 7);
          const uint8_t bc = u8(q + 9);
          field(fmt("Read reference number: %u, count %u", ra, rc), q + 1, 4);
          field(fmt("Write reference number: %u, count %u", wa, wc), q + 5, 4);
          num("modbus.reference_num", ra, q + 1, 2);
          num("modbus.reference_num", wa, q + 5, 2);
          s += fmt(", read %u x%u, write %u: ", ra, rc, wa) + modbus_registers(q + 10, wc, std::min(e, q + 10 + bc), wa, true);
        } else {
          const uint8_t bc = u8(q + 1);
          field(fmt("Byte count: %u", bc), q + 1, 1);
          s += fmt(", %u registers: ", bc / 2u) + modbus_registers(q + 2, bc / 2u, std::min(e, q + 2 + bc), 0, false);
        }
        break;
      }
      case 8: {
        if (!have(q + 1, 4)) break;
        field(fmt("Sub-function: %u", be16(q + 1)), q + 1, 2);
        field(fmt("Data: 0x%04x", be16(q + 3)), q + 3, 2);
        s += fmt(", sub-function %u", be16(q + 1));
        break;
      }
      case 17: {
        if (query) break;
        const uint8_t bc = u8(q + 1);
        field(fmt("Byte count: %u", bc), q + 1, 1);
        if (bc) field("Server ID: " + printable(d_ + std::min(q + 2, cap_), clamp_len(q + 2, bc), 60), q + 2, bc);
        break;
      }
      case 43: {
        const uint8_t mei = u8(q + 1);
        field(fmt("MEI type: %u%s", mei, mei == 14 ? " (Read Device Identification)" : ""), q + 1, 1);
        if (mei != 14) break;
        if (query) {
          field(fmt("Read device ID code: %u, object ID: %u", u8(q + 2), u8(q + 3)), q + 2, 2);
          break;
        }
        const uint8_t nobj = u8(q + 6);
        field(fmt("Conformity level: 0x%02x, more follows: %u, number of objects: %u", u8(q + 3), u8(q + 4), nobj), q + 3, 4);
        static const char* const kObj[] = {"Vendor name", "Product code", "Revision", "Vendor URL", "Product name", "Model name", "Application name"};
        size_t p = q + 7;
        std::string list;
        for (int i = 0; i < nobj && p + 2 <= e; ++i) {
          const uint8_t id = u8(p), l = u8(p + 1);
          const std::string v = printable(d_ + std::min(p + 2, cap_), clamp_len(p + 2, l), 80);
          field(fmt("%s: %s", id < 7 ? kObj[id] : fmt("Object %u", id).c_str(), v.c_str()), p, 2u + l);
          if (id == 0) str("modbus.vendor_name", v, p + 2, l);
          if (id == 4 || id == 1) str("modbus.product", v, p + 2, l);
          if (i < 3) list += (list.empty() ? "" : ", ") + v;
          p += 2u + l;
        }
        if (!list.empty()) s += ": " + list;
        break;
      }
      default: break;
    }
    return s;
  }

  // ---------- PROFINET ----------

  void profinet(size_t o) {
    push(Proto::PnRt);  // like Wireshark, every PROFINET frame is "pn_rt" underneath
    if (!have(o, 2)) {
      r_.info = "PROFINET (truncated)";
      return truncated(o);
    }
    const uint16_t fid = be16(o);
    num("pn_rt.frame_id", fid, o, 2);
    if (fid >= 0xFEFC && fid <= 0xFEFF) return pn_dcp(o, fid);
    if (fid == 0xFC01 || fid == 0xFE01) return pn_alarm(o, fid);
    if (fid <= 0x00FF || (fid >= 0xFF00 && fid <= 0xFF7F)) return pn_ptcp(o, fid);
    if (fid >= 0x0100 && fid <= 0xFBFF) return pn_cyclic(o, fid);
    layer(fmt("PROFINET Real-Time, FrameID 0x%04x", fid), o, cap_ - o);
    field(fmt("FrameID: 0x%04x (reserved)", fid), o, 2);
    r_.info = fmt("PROFINET, FrameID 0x%04x", fid);
  }

  void pn_cyclic(size_t o, uint16_t fid) {
    const char* cls = fid < 0x1000 ? "RT_CLASS_3" : fid < 0x8000 ? "RT_CLASS_2" : fid < 0xC000 ? "RT_CLASS_1" : "RT_CLASS_1 (legacy)";
    const char* shortc = fid < 0x1000 ? "RTC3" : fid < 0x8000 ? "RTC2" : fid < 0xC000 ? "RTC1" : "RTC1(legacy)";
    layer(fmt("PROFINET cyclic Real-Time, %s, FrameID 0x%04x", cls, fid), o, cap_ - o);
    field(fmt("FrameID: 0x%04x (%s)", fid, cls), o, 2);
    if (cap_ < len_ || !have(o + 2, 4)) {
      r_.info = fmt("%s, ID:0x%04x (truncated)", shortc, fid);
      return;
    }
    const size_t st = cap_ - 4;
    const size_t dlen = st - (o + 2);
    const uint16_t cycle = be16(st);
    const uint8_t ds = u8(st + 2), ts = u8(st + 3);
    field(fmt("IO data: %zu bytes", dlen), o + 2, dlen);
    if (f_ && dlen) field(hex_bytes(o + 2, std::min<size_t>(dlen, 24)) + (dlen > 24 ? " ..." : ""), o + 2, dlen, 2);
    field(fmt("Cycle counter: %u", cycle), st, 2);
    const bool primary = ds & 0x01, valid = ds & 0x04, run = ds & 0x10, ok = ds & 0x20;
    field(fmt("Data status: 0x%02x (%s, %s, %s, %s)", ds, valid ? "Valid" : "Invalid", primary ? "Primary" : "Backup",
              ok ? "Ok" : "Problem", run ? "Run" : "Stop"),
          st + 2, 1);
    field(fmt("State: %s", primary ? "Primary" : "Backup"), st + 2, 1, 2);
    field(fmt("Data valid: %s", valid ? "Valid" : "Invalid"), st + 2, 1, 2);
    field(fmt("Provider state: %s", run ? "Run" : "Stop"), st + 2, 1, 2);
    field(fmt("Station problem indicator: %s", ok ? "Normal operation" : "Problem detected"), st + 2, 1, 2);
    field(fmt("Transfer status: 0x%02x%s", ts, ts ? " (error)" : " (OK)"), st + 3, 1);
    num("pn_rt.cycle_counter", cycle, st, 2);
    num("pn_rt.ds", ds, st + 2, 1);
    num("pn_rt.ds_state", primary ? 1 : 0, st + 2, 1);
    num("pn_rt.ds_datavalid", valid ? 1 : 0, st + 2, 1);
    num("pn_rt.ds_operate", run ? 1 : 0, st + 2, 1);
    num("pn_rt.ds_ok", ok ? 1 : 0, st + 2, 1);
    num("pn_rt.transfer_status", ts, st + 3, 1);
    num("pn_rt.data_len", static_cast<int64_t>(dlen));
    bytes("pn_rt.data", o + 2, dlen);
    r_.info = fmt("%s, ID:0x%04x, Len:%zu, Cycle:%u (%s,%s,%s,%s)", shortc, fid, dlen, cycle, valid ? "Valid" : "Invalid",
                  primary ? "Primary" : "Backup", ok ? "Ok" : "Problem", run ? "Run" : "Stop");
    if (!valid || !run || !ok) r_.pn_problem = true;
  }

  std::string hex_bytes(size_t o, size_t n) const {
    std::string s;
    for (size_t i = 0; i < n && o + i < cap_; ++i) s += fmt(i ? " %02x" : "%02x", d_[o + i]);
    return s;
  }

  static const char* dcp_service(uint8_t s) {
    switch (s) {
      case 3: return "Get";
      case 4: return "Set";
      case 5: return "Identify";
      case 6: return "Hello";
      default: return nullptr;
    }
  }

  static std::string dcp_option_name(uint8_t opt, uint8_t sub) {
    switch (opt << 8 | sub) {
      case 0x0101: return "MAC address";
      case 0x0102: return "IP parameter";
      case 0x0103: return "Full IP suite";
      case 0x0201: return "Type of station";
      case 0x0202: return "Name of station";
      case 0x0203: return "Device ID";
      case 0x0204: return "Device role";
      case 0x0205: return "Device options";
      case 0x0206: return "Alias name";
      case 0x0207: return "Device instance";
      case 0x0208: return "OEM device ID";
      case 0x0501: return "Start transaction";
      case 0x0502: return "End transaction";
      case 0x0503: return "Signal (flash LED)";
      case 0x0504: return "Response";
      case 0x0505: return "Factory reset";
      case 0x0506: return "Reset to factory";
      case 0x0601: return "Device initiative";
      case 0xFFFF: return "All";
      default: break;
    }
    if (opt == 3) return fmt("DHCP option %u", sub);
    return fmt("Option %u/%u", opt, sub);
  }

  void pn_dcp(size_t o, uint16_t fid) {
    push(Proto::PnDcp);
    if (!have(o, 12)) {
      r_.info = "PROFINET DCP (truncated)";
      return truncated(o);
    }
    const uint8_t sid = u8(o + 2), stype = u8(o + 3);
    const uint32_t xid = be32(o + 4);
    const uint16_t delay = be16(o + 8), dlen = be16(o + 10);
    const char* sn = dcp_service(sid);
    const bool req = stype == 0;
    const char* tn = req ? "request" : stype == 1 ? "response" : stype == 5 ? "response (not supported)" : "response (error)";
    layer(fmt("PROFINET DCP, %s %s", sn ? sn : "?", tn), o, 12u + dlen);
    field(fmt("FrameID: 0x%04x (%s)", fid, fid == 0xFEFE ? "Identify multicast request" : fid == 0xFEFF ? "Identify response" : fid == 0xFEFC ? "Hello" : "Get/Set"), o, 2);
    field(fmt("Service ID: %s (%u)", sn ? sn : "Unknown", sid), o + 2, 1);
    field(fmt("Service type: %s (%u)", tn, stype), o + 3, 1);
    field(fmt("Xid: 0x%08x", xid), o + 4, 4);
    field(fmt(sid == 5 && req ? "Response delay factor: %u" : "Reserved: %u", delay), o + 8, 2);
    field(fmt("DCP data length: %u", dlen), o + 10, 2);
    num("pn_dcp.service_id", sid, o + 2, 1);
    num("pn_dcp.service_type", stype, o + 3, 1);
    num("pn_dcp.xid", xid, o + 4, 4);
    std::string what = fmt("%s %s", sn ? sn : "DCP", tn);
    what[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(what[0])));
    std::vector<std::string> parts;
    size_t p = o + 12;
    const size_t end = std::min(cap_, o + 12 + dlen);
    if (sid == 3 && req) {  // Get request: a list of option/suboption pairs
      for (; p + 2 <= end; p += 2) {
        const std::string on = dcp_option_name(u8(p), u8(p + 1));
        field("Get: " + on, p, 2);
        parts.push_back(on);
      }
      r_.info = what + ": " + join(parts, ", ") + fmt(", Xid 0x%x", xid);
      return;
    }
    for (int guard = 0; guard < 32 && p + 4 <= end; ++guard) {
      const uint8_t opt = u8(p), sub = u8(p + 1);
      const uint16_t blen = be16(p + 2);
      size_t b = p + 4;
      const size_t bend = std::min(end, b + blen);
      const std::string on = dcp_option_name(opt, sub);
      field(fmt("Block: %s, %u bytes", on.c_str(), blen), p, 4u + blen);
      num("pn_dcp.option", opt, p, 1);
      num("pn_dcp.suboption", sub, p + 1, 1);
      std::string extra;
      if (sid == 4 && req) {
        const uint16_t q = be16(b);
        if (opt != 5) extra = (q & 1) ? " (permanent)" : " (temporary)";
        field(fmt("Block qualifier: %u%s", q, extra.c_str()), b, 2, 2);
        b += 2;
      } else if ((!req || sid == 6) && !(opt == 5 && sub == 4)) {
        field(fmt("Block info: 0x%04x", be16(b)), b, 2, 2);
        b += 2;
      }
      const size_t vl = bend > b ? bend - b : 0;
      switch (opt << 8 | sub) {
        case 0x0101:
          if (vl >= 6) field("MAC address: " + mac_str(d_ + b), b, 6, 2);
          break;
        case 0x0102:
        case 0x0103:
          if (vl >= 12) {
            const std::string ip = ipv4_str(d_ + b), mask = ipv4_str(d_ + b + 4), gw = ipv4_str(d_ + b + 8);
            field("IP address: " + ip, b, 4, 2);
            field("Subnet mask: " + mask, b + 4, 4, 2);
            field("Gateway: " + gw, b + 8, 4, 2);
            str("pn_dcp.suboption_ip_ip", ip, b, 4);
            str("pn_dcp.ip", ip, b, 4);
            parts.push_back("IP " + ip + (req ? "" : "/" + std::to_string(prefix_len(be32(b + 4)))) + extra);
          }
          break;
        case 0x0201:
        case 0x0202:
        case 0x0206: {
          const std::string v = printable(d_ + std::min(b, cap_), vl, 240);
          field(on + ": " + v, b, vl, 2);
          if (sub == 2) {
            str("pn_dcp.name", v, b, vl);
            str("pn_dcp.suboption_device_nameofstation", v, b, vl);
            parts.push_back("name \"" + v + "\"" + extra);
          } else if (sub == 1) {
            str("pn_dcp.type_of_station", v, b, vl);
            if (!req) parts.push_back(v);
          } else {
            str("pn_dcp.alias_name", v, b, vl);
          }
          break;
        }
        case 0x0203:
          if (vl >= 4) {
            field(fmt("Vendor ID: 0x%04x, Device ID: 0x%04x", be16(b), be16(b + 2)), b, 4, 2);
            num("pn_dcp.suboption_vendor_id", be16(b), b, 2);
            num("pn_dcp.suboption_device_id", be16(b + 2), b + 2, 2);
            parts.push_back(fmt("vendor 0x%04x device 0x%04x", be16(b), be16(b + 2)));
          }
          break;
        case 0x0204:
          if (vl >= 1) {
            const uint8_t r = u8(b);
            std::string roles;
            const char* names[] = {"IO device", "IO controller", "IO multidevice", "supervisor"};
            for (int i = 0; i < 4; ++i)
              if (r & (1 << i)) roles += (roles.empty() ? "" : ", ") + std::string(names[i]);
            field(fmt("Device role: 0x%02x (%s)", r, roles.empty() ? "none" : roles.c_str()), b, 1, 2);
          }
          break;
        case 0x0207:
          if (vl >= 2) field(fmt("Device instance: %u.%u", u8(b), u8(b + 1)), b, 2, 2);
          break;
        case 0x0503:
          parts.push_back("flash LED");
          break;
        case 0x0505:
        case 0x0506:
          parts.push_back("factory reset");
          break;
        case 0x0504:
          if (vl >= 3) {
            static const char* const kErr[] = {"OK", "option not supported", "suboption not supported", "suboption not set",
                                               "resource error", "not possible now", "in operation, not possible"};
            const uint8_t e = u8(b + 2);
            const std::string en = e < 7 ? kErr[e] : fmt("error %u", e);
            field(fmt("Response to %s: %s", dcp_option_name(u8(b), u8(b + 1)).c_str(), en.c_str()), b, 3, 2);
            num("pn_dcp.block_error", e, b + 2, 1);
            parts.push_back(dcp_option_name(u8(b), u8(b + 1)) + ": " + en);
            if (e) r_.pn_problem = true;
          }
          break;
        case 0xFFFF:
          parts.push_back("all stations");
          break;
        default:
          if (opt == 5 || opt == 0x80) parts.push_back(on);
          break;
      }
      p = b + vl;
      if ((p - o) & 1) ++p;  // blocks are padded to an even length
    }
    r_.info = what + (parts.empty() ? "" : ": " + join(parts, ", ")) + fmt(", Xid 0x%x", xid);
  }

  static int prefix_len(uint32_t mask) {
    int n = 0;
    while (mask & 0x80000000u) ++n, mask <<= 1;
    return n;
  }

  static std::string join(const std::vector<std::string>& v, const char* sep) {
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i ? sep : "") + v[i];
    return s;
  }

  void pn_ptcp(size_t o, uint16_t fid) {
    push(Proto::PnPtcp);
    const char* n = "PTCP";
    if (fid <= 0x001F || (fid >= 0x0080 && fid <= 0x009F) || (fid >= 0x0020 && fid <= 0x003F)) n = "RTSync";
    else if (fid == 0xFF00 || fid == 0xFF01) n = "Announce";
    else if (fid == 0xFF20 || fid == 0xFF21) n = "FollowUp";
    else if (fid == 0xFF40) n = "Delay request";
    else if (fid == 0xFF41) n = "Delay response (with follow-up)";
    else if (fid == 0xFF42) n = "Delay follow-up";
    else if (fid == 0xFF43) n = "Delay response";
    layer(fmt("PROFINET PTCP, %s", n), o, cap_ - o);
    field(fmt("FrameID: 0x%04x (%s)", fid, n), o, 2);
    r_.info = fmt("PTCP %s, FrameID 0x%04x", n, fid);
  }

  static const char* pn_alarm_name(uint16_t t) {
    switch (t) {
      case 0x01: return "Diagnosis";
      case 0x02: return "Process";
      case 0x03: return "Pull";
      case 0x04: return "Plug";
      case 0x05: return "Status";
      case 0x06: return "Update";
      case 0x07: return "Redundancy";
      case 0x08: return "Controlled by supervisor";
      case 0x09: return "Released";
      case 0x0A: return "Plug wrong submodule";
      case 0x0B: return "Return of submodule";
      case 0x0C: return "Diagnosis disappears";
      case 0x0D: return "Multicast communication mismatch";
      case 0x0E: return "Port data change";
      case 0x0F: return "Sync data changed";
      case 0x10: return "Isochronous mode problem";
      case 0x11: return "Network component problem";
      case 0x12: return "Time data changed";
      case 0x13: return "Dynamic frame packing problem";
      case 0x14: return "MRPD problem";
      case 0x1E: return "Upload and retrieval";
      case 0x1F: return "Pull module";
      default: return nullptr;
    }
  }

  void pn_alarm(size_t o, uint16_t fid) {
    push(Proto::PnAlarm);
    const char* prio = fid == 0xFC01 ? "High" : "Low";
    if (!have(o, 14)) {
      r_.info = fmt("Alarm %s (truncated)", prio);
      return truncated(o);
    }
    const uint16_t dst = be16(o + 2), src = be16(o + 4), send = be16(o + 8), ack = be16(o + 10), vlen = be16(o + 12);
    const uint8_t pt = u8(o + 6) & 0x0f;
    static const char* const kPt[] = {"?", "DATA", "NACK", "ACK", "ERR"};
    const char* ptn = pt <= 4 ? kPt[pt] : "?";
    layer(fmt("PROFINET Alarm %s, %s", prio, ptn), o, 14u + vlen);
    field(fmt("FrameID: 0x%04x (Alarm %s)", fid, prio), o, 2);
    field(fmt("Alarm endpoints: destination 0x%04x, source 0x%04x", dst, src), o + 2, 4);
    field(fmt("PDU type: %s (%u)", ptn, pt), o + 6, 1);
    field(fmt("Send sequence: %u, acknowledge sequence: %u", send, ack), o + 8, 4);
    num("pn_rta.pdu_type", pt, o + 6, 1);
    r_.info = fmt("Alarm %s %s, Seq %u, Ack %u", prio, ptn, send, ack);
    const size_t b = o + 14;
    if (pt == 1 && have(b, 26)) {
      const uint16_t at = be16(b + 6), slot = be16(b + 12), sub = be16(b + 14);
      const char* an = pn_alarm_name(at);
      field(fmt("Block type: 0x%04x (Alarm notification %s)", be16(b), be16(b) == 1 ? "high" : "low"), b, 2);
      field(fmt("Alarm type: %s (0x%04x)", an ? an : "Unknown", at), b + 6, 2);
      field(fmt("API: 0x%08x, slot %u, subslot 0x%04x", be32(b + 8), slot, sub), b + 8, 8);
      field(fmt("Module ident: 0x%08x, submodule ident: 0x%08x", be32(b + 16), be32(b + 20)), b + 16, 8);
      field(fmt("Alarm specifier: 0x%04x (sequence %u)", be16(b + 24), be16(b + 24) & 0x7ff), b + 24, 2);
      num("pn_io.alarm_type", at, b + 6, 2);
      num("pn_io.slot_nr", slot, b + 12, 2);
      num("pn_io.subslot_nr", sub, b + 14, 2);
      r_.info = fmt("Alarm %s: %s, slot %u subslot 0x%04x", prio, an ? an : fmt("type 0x%04x", at).c_str(), slot, sub);
      if (at == 1 || at == 3 || at == 0x0A || at == 0x11) r_.pn_problem = true;
    } else if (pt == 4 && have(b, 4)) {
      const uint32_t st = be32(b);
      field(fmt("PNIO status: 0x%08x", st), b, 4);
      r_.info += fmt(", status 0x%08x", st);
      r_.pn_problem = true;
    }
  }

  // PROFINET connect, read, write and control: DCE/RPC (connectionless) over UDP 34964.
  static const char* pn_block_name(uint16_t t) {
    switch (t) {
      case 0x0008: return "IODWriteReqHeader";
      case 0x8008: return "IODWriteResHeader";
      case 0x0009: return "IODReadReqHeader";
      case 0x8009: return "IODReadResHeader";
      case 0x0010: return "DiagnosisData";
      case 0x0020: return "I&M0";
      case 0x0021: return "I&M1";
      case 0x0022: return "I&M2";
      case 0x0023: return "I&M3";
      case 0x0024: return "I&M4";
      case 0x0101: return "ARBlockReq";
      case 0x8101: return "ARBlockRes";
      case 0x0102: return "IOCRBlockReq";
      case 0x8102: return "IOCRBlockRes";
      case 0x0103: return "AlarmCRBlockReq";
      case 0x8103: return "AlarmCRBlockRes";
      case 0x0104: return "ExpectedSubmoduleBlockReq";
      case 0x8104: return "ModuleDiffBlock";
      case 0x0105: return "PrmServerBlockReq";
      case 0x0106: return "MCRBlockReq";
      case 0x8106: return "ARServerBlockRes";
      case 0x0110: return "IODControlReq (PrmEnd)";
      case 0x8110: return "IODControlRes (PrmEnd)";
      case 0x0111: return "IODControlReq (Plug PrmEnd)";
      case 0x8111: return "IODControlRes (Plug PrmEnd)";
      case 0x0112: return "IOXBlockReq (ApplicationReady)";
      case 0x8112: return "IOXBlockRes (ApplicationReady)";
      case 0x0113: return "IOXBlockReq (Plug ApplicationReady)";
      case 0x8113: return "IOXBlockRes (Plug ApplicationReady)";
      case 0x0114: return "IODReleaseReq";
      case 0x8114: return "IODReleaseRes";
      case 0x0116: return "IOXControlReq (ReadyForCompanion)";
      case 0x0117: return "IOXControlReq (ReadyForRT_CLASS_3)";
      case 0x0118: return "PrmBeginReq";
      case 0x8118: return "PrmBeginRes";
      case 0x0119: return "SubmoduleListBlock";
      default: return nullptr;
    }
  }

  static std::string pn_index_name(uint16_t i) {
    if (i >= 0xAFF0 && i <= 0xAFFF) return fmt("I&M%u", i - 0xAFF0u);
    switch (i) {
      case 0x800A: return "Diagnosis (subslot)";
      case 0xC00A: return "Diagnosis (slot)";
      case 0xE00A: return "Diagnosis (AR)";
      case 0xF00A: return "Diagnosis (API)";
      case 0xF80C: return "Diagnosis (device)";
      case 0xF820: return "ARData";
      case 0xF830: return "LogBookData";
      case 0xF831: return "PDevData";
      case 0xF840: return "I&M0FilterData";
      case 0xF841: return "PDRealData";
      case 0xF842: return "PDExpectedData";
      case 0xE040: return "WriteMultiple";
      case 0x8080: return "PDInterfaceDataReal";
      case 0x802A: return "PDPortDataReal";
      default: return {};
    }
  }

  static std::string trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    return s;
  }

  static const char* pn_op_name(uint16_t op) {
    static const char* const kOps[] = {"Connect", "Release", "Read", "Write", "Control", "Read implicit"};
    return op < 6 ? kOps[op] : "Operation";
  }

  void pn_cm(size_t o, size_t n) {
    if (!have(o, 80) || u8(o) != 4) return data(o, n);
    push(Proto::PnCm);
    const uint8_t ptype = u8(o + 1), flags = u8(o + 2);
    const bool le = u8(o + 4) & 0x10;
    const auto r16 = [&](size_t at) { return le ? le16(at) : be16(at); };
    const auto r32 = [&](size_t at) { return le ? le32(at) : be32(at); };
    const uint32_t iface = r32(o + 24);
    const uint32_t seq = r32(o + 64);
    const uint16_t op = r16(o + 68), flen = r16(o + 74), fnum = r16(o + 76);
    static const char* const kPt[] = {"request", "ping", "response", "fault", "working", "nocall", "reject", "ack",
                                      "cancel", "fack", "cancel ack"};
    const char* ptn = ptype <= 10 ? kPt[ptype] : "?";
    const char* in = iface == 0xDEA00001u ? "PNIO device"
                     : iface == 0xDEA00002u ? "PNIO controller"
                     : iface == 0xDEA00003u ? "PNIO supervisor"
                     : iface == 0xDEA00004u ? "PNIO parameter server"
                     : iface == 0xE1AF8308u ? "Endpoint mapper"
                                            : nullptr;
    const bool pnio = (iface & 0xFFFFFFF0u) == 0xDEA00000u;
    const bool epm = iface == 0xE1AF8308u;
    const char* opn = pnio ? pn_op_name(op) : epm && op == 2 ? "Lookup" : "Call";
    layer(fmt("DCE/RPC %s, %s, %s", ptn, in ? in : "unknown interface", opn), o, 80);
    field(fmt("Packet type: %s (%u)", ptn, ptype), o + 1, 1);
    field(fmt("Flags: 0x%02x%s%s", flags, flags & 0x04 ? " fragment" : "", flags & 0x02 ? " last fragment" : ""), o + 2, 1);
    field(fmt("Data representation: %s", le ? "little-endian" : "big-endian"), o + 4, 3);
    field(fmt("Interface: %s (%08x-...)", in ? in : "Unknown", iface), o + 24, 16);
    field(fmt("Sequence number: %u, operation: %s (%u)", seq, opn, op), o + 64, 6);
    field(fmt("Fragment length: %u, fragment number: %u", flen, fnum), o + 74, 4);
    num("dcerpc.pkt_type", ptype, o + 1, 1);
    num("dcerpc.cn_seqnum", seq, o + 64, 4);
    num("pn_io.opnum", op, o + 68, 2);
    std::string dir = ptype == 0 ? "request" : ptype == 2 ? "response" : ptn;
    r_.info = fmt("%s %s", opn, dir.c_str());
    if (!pnio) {
      if (epm) r_.info = fmt("Endpoint mapper %s %s", opn, dir.c_str());
      return;
    }
    if ((flags & 0x04) && fnum > 0) {
      r_.info += fmt(" (fragment %u)", fnum);
      return;
    }
    if (ptype == 3) {  // fault
      r_.info += fmt(", fault 0x%08x", r32(o + 80));
      r_.pn_problem = true;
      return;
    }
    if (ptype != 0 && ptype != 2) return;
    size_t b = o + 80;
    uint32_t status = 0;
    if (ptype == 2) {
      if (!have(b, 4)) return;
      status = be32(b);
      field(fmt("PNIO status: 0x%08x%s", status, status ? " (error)" : " (OK)"), b, 4);
      num("pn_io.status", status, b, 4);
      b += 4;
    }
    // NDR array header: requests ArgsMaximum, ArgsLength, MaxCount, Offset, ActualCount; responses
    // (after the status) the same without ArgsMaximum.
    const size_t ndr = ptype == 2 ? 16 : 20;
    if (!have(b, ndr)) {
      if (status) r_.info += fmt(", error 0x%08x", status), r_.pn_problem = true;
      return;
    }
    field(fmt("Arguments length: %u", ptype == 2 ? r32(b) : r32(b + 4)), b, ndr);
    b += ndr;
    const size_t end = std::min(cap_, o + 80 + flen);
    std::string detail;
    for (int guard = 0; guard < 24 && b + 6 <= end; ++guard) {
      const uint16_t bt = be16(b), bl = be16(b + 2);
      const char* bn = pn_block_name(bt);
      const size_t bend = std::min(end, b + 4 + bl);
      layer(fmt("PNIO block: %s (0x%04x), %u bytes", bn ? bn : "Unknown", bt, bl), b, 4u + bl);
      num("pn_io.block_type", bt, b, 2);
      if ((bt & 0x7FFF) == 0x0008 || (bt & 0x7FFF) == 0x0009) {
        if (have(b, 40)) {
          const uint16_t slot = be16(b + 28), sub = be16(b + 30), idx = be16(b + 34);
          const uint32_t rlen = be32(b + 36);
          const std::string ixn = pn_index_name(idx);
          field(fmt("API 0x%08x, slot %u, subslot 0x%04x", be32(b + 24), slot, sub), b + 24, 8);
          field(fmt("Index: 0x%04x%s", idx, ixn.empty() ? "" : (" (" + ixn + ")").c_str()), b + 34, 2);
          field(fmt("Record data length: %u", rlen), b + 36, 4);
          num("pn_io.slot_nr", slot, b + 28, 2);
          num("pn_io.subslot_nr", sub, b + 30, 2);
          num("pn_io.index", idx, b + 34, 2);
          num("pn_io.record_data_length", rlen, b + 36, 4);
          detail = fmt(", slot %u subslot 0x%04x, index 0x%04x", slot, sub, idx) + (ixn.empty() ? "" : " " + ixn) +
                   fmt(", %u bytes", rlen);
        }
      } else if (bt == 0x0101 && have(b, 58)) {
        const uint16_t nl = be16(b + 56);
        const std::string name = printable(d_ + std::min(b + 58, cap_), clamp_len(b + 58, nl), 240);
        field(fmt("AR type: %u, session key: %u", be16(b + 6), be16(b + 24)), b + 6, 2);
        field("Controller MAC: " + mac_str(d_ + b + 26), b + 26, 6);
        field("Controller station name: " + name, b + 58, nl);
        str("pn_io.cminitiator_station_name", name, b + 58, nl);
        detail = ", from \"" + name + "\"";
      } else if ((bt & 0x7FF0) == 0x0110 && have(b, 30)) {
        const uint16_t cmd = be16(b + 28);
        std::string c;
        if (cmd & 1) c += " PrmEnd";
        if (cmd & 2) c += " ApplicationReady";
        if (cmd & 4) c += " Release";
        if (cmd & 8) c += " Done";
        field(fmt("Control command: 0x%04x%s", cmd, c.c_str()), b + 28, 2);
        num("pn_io.control_command", cmd, b + 28, 2);
        if (!c.empty()) detail = "," + c;
      } else if (bt == 0x0102 && have(b, 12)) {
        field(fmt("IOCR type: %s, reference %u", be16(b + 6) == 1 ? "input" : be16(b + 6) == 2 ? "output" : "other", be16(b + 8)), b + 6, 4);
      } else if (bt == 0x0020 && have(b, 60)) {
        const std::string order = trim(printable(d_ + b + 8, 20, 40)), serial = trim(printable(d_ + b + 28, 16, 40));
        field(fmt("Vendor ID: 0x%04x", be16(b + 6)), b + 6, 2);
        field("Order ID: " + order, b + 8, 20);
        field("Serial number: " + serial, b + 28, 16);
        str("pn_io.im_orderid", order, b + 8, 20);
        detail += ", order " + order + ", serial " + serial;
      }
      b = bend;
    }
    r_.info += detail;
    if (status) {
      r_.info += fmt(", error 0x%08x", status);
      r_.pn_problem = true;
    }
  }

  // ---------- OPC UA binary ----------

  static const char* opcua_service_name(uint32_t id) {
    struct S {
      uint32_t id;
      const char* name;
    };
    static const S kS[] = {
    {321, "AnonymousIdentityToken"},
    {324, "UserNameIdentityToken"},
    {327, "X509IdentityToken"},
    {397, "ServiceFault"},
    {422, "FindServersRequest"},
    {425, "FindServersResponse"},
    {428, "GetEndpointsRequest"},
    {431, "GetEndpointsResponse"},
    {437, "RegisterServerRequest"},
    {440, "RegisterServerResponse"},
    {446, "OpenSecureChannelRequest"},
    {449, "OpenSecureChannelResponse"},
    {452, "CloseSecureChannelRequest"},
    {455, "CloseSecureChannelResponse"},
    {461, "CreateSessionRequest"},
    {464, "CreateSessionResponse"},
    {467, "ActivateSessionRequest"},
    {470, "ActivateSessionResponse"},
    {473, "CloseSessionRequest"},
    {476, "CloseSessionResponse"},
    {479, "CancelRequest"},
    {482, "CancelResponse"},
    {488, "AddNodesRequest"},
    {491, "AddNodesResponse"},
    {500, "DeleteNodesRequest"},
    {503, "DeleteNodesResponse"},
    {527, "BrowseRequest"},
    {530, "BrowseResponse"},
    {533, "BrowseNextRequest"},
    {536, "BrowseNextResponse"},
    {554, "TranslateBrowsePathsToNodeIdsRequest"},
    {557, "TranslateBrowsePathsToNodeIdsResponse"},
    {560, "RegisterNodesRequest"},
    {563, "RegisterNodesResponse"},
    {566, "UnregisterNodesRequest"},
    {569, "UnregisterNodesResponse"},
    {631, "ReadRequest"},
    {634, "ReadResponse"},
    {664, "HistoryReadRequest"},
    {667, "HistoryReadResponse"},
    {673, "WriteRequest"},
    {676, "WriteResponse"},
    {700, "HistoryUpdateRequest"},
    {703, "HistoryUpdateResponse"},
    {712, "CallRequest"},
    {715, "CallResponse"},
    {751, "CreateMonitoredItemsRequest"},
    {754, "CreateMonitoredItemsResponse"},
    {763, "ModifyMonitoredItemsRequest"},
    {766, "ModifyMonitoredItemsResponse"},
    {769, "SetMonitoringModeRequest"},
    {772, "SetMonitoringModeResponse"},
    {781, "DeleteMonitoredItemsRequest"},
    {784, "DeleteMonitoredItemsResponse"},
    {787, "CreateSubscriptionRequest"},
    {790, "CreateSubscriptionResponse"},
    {793, "ModifySubscriptionRequest"},
    {796, "ModifySubscriptionResponse"},
    {799, "SetPublishingModeRequest"},
    {802, "SetPublishingModeResponse"},
    {811, "DataChangeNotification"},
    {820, "StatusChangeNotification"},
    {826, "PublishRequest"},
    {829, "PublishResponse"},
    {832, "RepublishRequest"},
    {835, "RepublishResponse"},
    {841, "TransferSubscriptionsRequest"},
    {844, "TransferSubscriptionsResponse"},
    {847, "DeleteSubscriptionsRequest"},
    {850, "DeleteSubscriptionsResponse"},
    {916, "EventNotificationList"},
    {940, "IssuedIdentityToken"}
    };
    for (const auto& s : kS)
      if (s.id == id) return s.name;
    return nullptr;
  }

  static std::string opcua_status_name(uint32_t c) {
    struct S {
      uint32_t code;
      const char* name;
    };
    static const S kS[] = {
    {0x00000000u, "Good"}, {0x00A50000u, "GoodNoData"}, {0x40000000u, "Uncertain"}, {0x40900000u, "UncertainLastUsableValue"},
    {0x80000000u, "Bad"}, {0x80010000u, "BadUnexpectedError"}, {0x80020000u, "BadInternalError"},
    {0x80030000u, "BadOutOfMemory"}, {0x80040000u, "BadResourceUnavailable"}, {0x80050000u, "BadCommunicationError"},
    {0x80060000u, "BadEncodingError"}, {0x80070000u, "BadDecodingError"}, {0x80080000u, "BadEncodingLimitsExceeded"},
    {0x800A0000u, "BadTimeout"}, {0x800B0000u, "BadServiceUnsupported"}, {0x800C0000u, "BadShutdown"},
    {0x800D0000u, "BadServerNotConnected"}, {0x800E0000u, "BadServerHalted"}, {0x800F0000u, "BadNothingToDo"},
    {0x80100000u, "BadTooManyOperations"}, {0x80120000u, "BadCertificateInvalid"}, {0x80130000u, "BadSecurityChecksFailed"},
    {0x801A0000u, "BadCertificateUntrusted"}, {0x801F0000u, "BadUserAccessDenied"}, {0x80200000u, "BadIdentityTokenInvalid"},
    {0x80210000u, "BadIdentityTokenRejected"}, {0x80220000u, "BadSecureChannelIdInvalid"}, {0x80250000u, "BadSessionIdInvalid"},
    {0x80260000u, "BadSessionClosed"}, {0x80270000u, "BadSessionNotActivated"}, {0x80280000u, "BadSubscriptionIdInvalid"},
    {0x802A0000u, "BadRequestHeaderInvalid"}, {0x802B0000u, "BadTimestampsToReturnInvalid"}, {0x80310000u, "BadNoCommunication"},
    {0x80320000u, "BadWaitingForInitialData"}, {0x80330000u, "BadNodeIdInvalid"}, {0x80340000u, "BadNodeIdUnknown"},
    {0x80350000u, "BadAttributeIdInvalid"}, {0x80360000u, "BadIndexRangeInvalid"}, {0x80370000u, "BadIndexRangeNoData"},
    {0x803A0000u, "BadNotReadable"}, {0x803B0000u, "BadNotWritable"}, {0x803C0000u, "BadOutOfRange"},
    {0x803D0000u, "BadNotSupported"}, {0x803E0000u, "BadNotFound"}, {0x803F0000u, "BadObjectDeleted"},
    {0x80400000u, "BadNotImplemented"}, {0x80540000u, "BadSecurityModeRejected"}, {0x80550000u, "BadSecurityPolicyRejected"},
    {0x80560000u, "BadTooManySessions"}, {0x80570000u, "BadUserSignatureInvalid"}, {0x80580000u, "BadApplicationSignatureInvalid"},
    {0x80730000u, "BadWriteNotSupported"}, {0x80740000u, "BadTypeMismatch"}, {0x80750000u, "BadMethodInvalid"},
    {0x80760000u, "BadArgumentsMissing"}, {0x80780000u, "BadTooManyPublishRequests"}, {0x80790000u, "BadNoSubscription"},
    {0x807A0000u, "BadSequenceNumberUnknown"}, {0x807B0000u, "BadMessageNotAvailable"}, {0x807E0000u, "BadTcpMessageTypeInvalid"},
    {0x807F0000u, "BadTcpSecureChannelUnknown"}, {0x80800000u, "BadTcpMessageTooLarge"}, {0x80810000u, "BadTcpNotEnoughResources"},
    {0x80820000u, "BadTcpInternalError"}, {0x80830000u, "BadTcpEndpointUrlInvalid"}, {0x80860000u, "BadSecureChannelClosed"},
    {0x80870000u, "BadSecureChannelTokenUnknown"}, {0x80880000u, "BadSequenceNumberInvalid"}, {0x808B0000u, "BadDeviceFailure"},
    {0x808C0000u, "BadSensorFailure"}, {0x808D0000u, "BadOutOfService"}, {0x80AC0000u, "BadConnectionRejected"},
    {0x80AD0000u, "BadDisconnect"}, {0x80AE0000u, "BadConnectionClosed"}, {0x80AF0000u, "BadInvalidState"},
    {0x80B80000u, "BadRequestTooLarge"}, {0x80B90000u, "BadResponseTooLarge"}, {0x80BE0000u, "BadProtocolVersionUnsupported"},
    };
    for (const auto& s : kS)
      if (s.code == (c & 0xFFFF0000u)) return s.name;
    return fmt("%s (0x%08x)", (c & 0xC0000000u) == 0x80000000u ? "Bad" : (c & 0xC0000000u) == 0x40000000u ? "Uncertain" : "Good", c);
  }

  // Reads the OPC UA binary encoding (little-endian) without going past `e`. Any read past the end
  // clears `ok`; later reads then return zero values.
  struct Ua {
    const Decoder& d;
    size_t p, e;
    bool ok = true;
    bool need(size_t n) {
      if (!ok || p > e || n > e - p) {
        ok = false;
        return false;
      }
      return true;
    }
    uint8_t u8() { return need(1) ? d.d_[p++] : 0; }
    uint16_t u16() {
      if (!need(2)) return 0;
      const uint16_t v = d.le16(p);
      p += 2;
      return v;
    }
    uint32_t u32() {
      if (!need(4)) return 0;
      const uint32_t v = d.le32(p);
      p += 4;
      return v;
    }
    int32_t i32() { return static_cast<int32_t>(u32()); }
    uint64_t u64() {
      if (!need(8)) return 0;
      const uint64_t v = d.le64(p);
      p += 8;
      return v;
    }
    // An array length, limited to what could still be there (each element takes at least a byte).
    int32_t count() {
      const int32_t n = i32();
      if (!ok || n <= 0) return 0;
      return static_cast<int32_t>(std::min<size_t>(static_cast<size_t>(n), e - p));
    }
    std::string str(size_t max = 120) {
      const int32_t n = i32();
      if (!ok || n <= 0) return {};
      if (!need(static_cast<size_t>(n))) return {};
      std::string s = printable(d.d_ + p, static_cast<size_t>(n), max);
      p += static_cast<size_t>(n);
      return s;
    }
    void skip_bytes() {
      const int32_t n = i32();
      if (ok && n > 0 && need(static_cast<size_t>(n))) p += static_cast<size_t>(n);
    }
    std::string guid() {
      if (!need(16)) return {};
      const std::string s = fmt("%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", d.le32(p), d.le16(p + 4), d.le16(p + 6),
                                d.d_[p + 8], d.d_[p + 9], d.d_[p + 10], d.d_[p + 11], d.d_[p + 12], d.d_[p + 13],
                                d.d_[p + 14], d.d_[p + 15]);
      p += 16;
      return s;
    }
    // A NodeId (or ExpandedNodeId) as "ns=2;s=Name". `numeric` gets the id of a namespace-0 numeric NodeId.
    std::string nodeid(uint32_t* numeric = nullptr) {
      const uint8_t enc = u8();
      std::string s;
      uint32_t ns = 0, id = 0;
      bool is_num = false;
      switch (enc & 0x3f) {
        case 0: id = u8(), is_num = true; break;
        case 1: ns = u8(), id = u16(), is_num = true; break;
        case 2: ns = u16(), id = u32(), is_num = true; break;
        case 3: ns = u16(), s = "s=" + str(); break;
        case 4: ns = u16(), s = "g=" + guid(); break;
        case 5: {
          ns = u16();
          const int32_t n = i32();
          if (n > 0 && need(static_cast<size_t>(n))) p += static_cast<size_t>(n);
          s = fmt("b=(%d bytes)", n > 0 ? n : 0);
          break;
        }
        default: ok = false; return {};
      }
      if (is_num) s = fmt("i=%u", id);
      if (ns) s = fmt("ns=%u;", ns) + s;
      if (enc & 0x80) s = "nsu=" + str() + ";" + s;
      if (enc & 0x40) u32();
      if (numeric) *numeric = is_num && ns == 0 && !(enc & 0x80) ? id : 0;
      return s;
    }
    std::string qname() {
      const uint16_t ns = u16();
      const std::string n = str();
      return ns ? fmt("%u:", ns) + n : n;
    }
    std::string ltext() {
      const uint8_t m = u8();
      std::string t;
      if (m & 1) str();
      if (m & 2) t = str();
      return t;
    }
    // Skips an ExtensionObject; returns the numeric id of its type (0 if none) and where its body is.
    uint32_t ext(size_t* body = nullptr, size_t* body_end = nullptr) {
      uint32_t id = 0;
      nodeid(&id);
      const uint8_t enc = u8();
      if (enc == 1 || enc == 2) {
        const int32_t n = i32();
        if (body) *body = p;
        if (n > 0 && need(static_cast<size_t>(n))) p += static_cast<size_t>(n);
        if (body_end) *body_end = p;
      }
      return id;
    }
    void diag(int depth = 0) {
      const uint8_t m = u8();
      if (m & 0x01) i32();
      if (m & 0x02) i32();
      if (m & 0x04) i32();
      if (m & 0x08) i32();
      if (m & 0x10) str();
      if (m & 0x20) u32();
      if ((m & 0x40) && depth < 4) diag(depth + 1);
    }
    std::string datetime() {
      const int64_t t = static_cast<int64_t>(u64());
      if (t <= 0) return "(none)";
      const time_t secs = static_cast<time_t>(t / 10000000 - 11644473600LL);
      tm g{};
      gmtime_r(&secs, &g);
      char b[40];
      strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S UTC", &g);
      return b;
    }
    std::string scalar(uint8_t t, int depth) {
      switch (t) {
        case 1: return u8() ? "true" : "false";
        case 2: return std::to_string(static_cast<int8_t>(u8()));
        case 3: return std::to_string(u8());
        case 4: return std::to_string(static_cast<int16_t>(u16()));
        case 5: return std::to_string(u16());
        case 6: return std::to_string(i32());
        case 7: return std::to_string(u32());
        case 8: return std::to_string(static_cast<int64_t>(u64()));
        case 9: return std::to_string(u64());
        case 10: {
          const uint32_t b = u32();
          float f;
          std::memcpy(&f, &b, 4);
          return fmt("%g", f);
        }
        case 11: {
          const uint64_t b = u64();
          double f;
          std::memcpy(&f, &b, 8);
          return fmt("%g", f);
        }
        case 12: return "\"" + str(60) + "\"";
        case 13: return datetime();
        case 14: return "{" + guid() + "}";
        case 15: {
          const int32_t n = i32();
          if (n > 0 && need(static_cast<size_t>(n))) p += static_cast<size_t>(n);
          return fmt("(%d bytes)", n > 0 ? n : 0);
        }
        case 16: str(); return "(XML)";
        case 17:
        case 18: return nodeid();
        case 19: return opcua_status_name(u32());
        case 20: return qname();
        case 21: return "\"" + ltext() + "\"";
        case 22: ext(); return "(structure)";
        case 23: return datavalue(nullptr, depth + 1);
        case 24: return variant(depth + 1);
        case 25: diag(); return "(diagnostics)";
        default: ok = false; return "?";
      }
    }
    std::string variant(int depth = 0) {
      if (depth > 3) {
        ok = false;
        return {};
      }
      const uint8_t m = u8();
      const uint8_t t = m & 0x3f;
      if (!ok) return {};
      if (t == 0) return "null";
      if (!(m & 0x80)) return scalar(t, depth);
      const int32_t n = count();
      std::string s = "[";
      for (int32_t i = 0; i < n && ok; ++i) {
        const std::string v = scalar(t, depth);
        if (i < 6) s += (i ? ", " : "") + v;
      }
      if (n > 6) s += ", ...";
      s += "]";
      if (m & 0x40) {
        const int32_t dn = count();
        for (int32_t j = 0; j < dn && ok; ++j) i32();
      }
      return s;
    }
    std::string datavalue(uint32_t* status = nullptr, int depth = 0) {
      const uint8_t m = u8();
      std::string v;
      if (m & 0x01) v = variant(depth);
      if (m & 0x02) {
        const uint32_t st = u32();
        if (status) *status = st;
        if (st) v += (v.empty() ? "" : " ") + std::string("[") + opcua_status_name(st) + "]";
      }
      if (m & 0x04) u64();
      if (m & 0x10) u16();
      if (m & 0x08) u64();
      if (m & 0x20) u16();
      return v.empty() ? "(empty)" : v;
    }
  };

  bool looks_opcua(size_t o, size_t n) const {
    if (n < 8 || !have(o, 8)) return false;
    static const char* const kTypes[] = {"HEL", "ACK", "ERR", "RHE", "MSG", "OPN", "CLO"};
    bool known = false;
    for (const char* t : kTypes) known = known || std::memcmp(d_ + o, t, 3) == 0;
    const char c = static_cast<char>(d_[o + 3]);
    const uint32_t size = le32(o + 4);
    return known && (c == 'F' || c == 'C' || c == 'A') && size >= 8 && size <= (1u << 24);
  }

  void opcua(size_t o, size_t n) {
    if (!looks_opcua(o, n)) return data(o, n);
    push(Proto::OpcUa);
    const size_t end = std::min(cap_, o + n);
    std::string info;
    size_t p = o;
    for (int count = 0; count < 4 && p + 8 <= end && looks_opcua(p, end - p); ++count) {
      const uint32_t size = le32(p + 4);
      const std::string one = opcua_message(p, std::min(end, p + size), size);
      info += (info.empty() ? "" : "; ") + one;
      if (p + size > end) {
        if (p + size > o + n) field("[The rest is in the next segment]", end, 0);
        break;
      }
      p += size;
    }
    r_.info = info;
  }

  std::string opcua_message(size_t p, size_t e, uint32_t size) {
    const std::string type(reinterpret_cast<const char*>(d_ + p), 3);
    const char ct = static_cast<char>(d_[p + 3]);
    const char* tn = type == "HEL" ? "Hello" : type == "ACK" ? "Acknowledge" : type == "ERR" ? "Error" : type == "RHE" ? "Reverse Hello"
                     : type == "OPN" ? "Open secure channel" : type == "CLO" ? "Close secure channel" : "Message";
    layer(fmt("OPC UA Binary Protocol, %s", tn), p, size);
    field(fmt("Message type: %s (%s)", type.c_str(), tn), p, 3);
    field(fmt("Chunk type: %c (%s)", ct, ct == 'F' ? "final" : ct == 'C' ? "intermediate" : "abort"), p + 3, 1);
    field(fmt("Message size: %u", size), p + 4, 4);
    str("opcua.transport.type", type, p, 3);
    Ua r{*this, p + 8, e};
    if (type == "HEL") {
      const uint32_t ver = r.u32(), rb = r.u32(), sb = r.u32(), mm = r.u32(), mc = r.u32();
      const size_t at = r.p;
      const std::string url = r.str(200);
      field(fmt("Version %u, receive buffer %u, send buffer %u, max message %u, max chunks %u", ver, rb, sb, mm, mc), p + 8, 20);
      field("Endpoint URL: " + url, at, r.p - at);
      str("opcua.transport.endpoint", url, at, r.p - at);
      return "Hello " + url;
    }
    if (type == "ACK") {
      field(fmt("Version %u, receive buffer %u, send buffer %u, max message %u, max chunks %u", r.u32(), r.u32(), r.u32(),
                r.u32(), r.u32()),
            p + 8, 20);
      return "Acknowledge";
    }
    if (type == "ERR") {
      const uint32_t code = r.u32();
      const std::string reason = r.str(160);
      const std::string cn = opcua_status_name(code);
      field("Error: " + cn, p + 8, 4);
      if (!reason.empty()) field("Reason: " + reason, p + 12, e - (p + 12));
      num("opcua.error", code, p + 8, 4);
      r_.opcua_bad = true;
      return "Error: " + cn + (reason.empty() ? "" : " (" + reason + ")");
    }
    if (type == "RHE") {
      const std::string server = r.str(120), url = r.str(120);
      field("Server URI: " + server, p + 8, 0);
      field("Endpoint URL: " + url, p + 8, 0);
      return "Reverse Hello " + url;
    }
    const uint32_t chan = r.u32();
    field(fmt("Secure channel ID: %u", chan), p + 8, 4);
    num("opcua.transport.scid", chan, p + 8, 4);
    std::string head;
    if (type == "OPN") {
      const size_t at = r.p;
      std::string policy = r.str(200);
      field("Security policy: " + policy, at, r.p - at);
      const size_t hash = policy.find('#');
      if (hash != std::string::npos) policy = policy.substr(hash + 1);
      str("opcua.security.policy", policy, at, r.p - at);
      r.skip_bytes();
      r.skip_bytes();
      head = "OpenSecureChannel (" + policy + ")";
      if (policy != "None") {
        field("[Encrypted with the security policy]", r.p, e - std::min(e, r.p));
        return head;
      }
    } else {
      const uint32_t token = r.u32();
      field(fmt("Security token ID: %u", token), p + 12, 4);
    }
    const size_t sq = r.p;
    const uint32_t seq = r.u32(), req = r.u32();
    field(fmt("Sequence number: %u, request ID: %u", seq, req), sq, 8);
    num("opcua.transport.seq", seq, sq, 4);
    num("opcua.transport.rqid", req, sq + 4, 4);
    if (!r.ok) return head.empty() ? std::string(tn) : head;
    const std::string svc = opcua_service(r, e, ct);
    return head.empty() ? svc : head + ": " + svc;
  }

  std::string opcua_service(Ua& r, size_t e, char ct) {
    const size_t at = r.p;
    uint32_t id = 0;
    r.nodeid(&id);
    const char* sn = r.ok ? opcua_service_name(id) : nullptr;
    if (!sn) {
      field("[Encrypted, or a part of a longer message]", at, e - std::min(e, at));
      return ct == 'C' ? "Message part" : "Encrypted message";
    }
    const std::string name = sn;
    field(fmt("Service: %s (i=%u)", sn, id), at, r.p - at);
    str("opcua.service", name, at, r.p - at);
    num("opcua.servicenodeid.numeric", id, at, r.p - at);
    const bool is_req = name.size() > 7 && name.compare(name.size() - 7, 7, "Request") == 0;
    uint32_t status = 0;
    const size_t h = r.p;
    if (is_req) {
      r.nodeid();
      r.u64();
      const uint32_t handle = r.u32();
      r.u32();
      r.str();
      r.u32();
      r.ext();
      num("opcua.RequestHandle", handle, h, r.p - h);
      field(fmt("Request handle: %u", handle), h, r.p - h);
    } else {
      r.u64();
      const uint32_t handle = r.u32();
      status = r.u32();
      r.diag();
      for (int32_t i = 0, n = r.count(); i < n && r.ok; ++i) r.str();
      r.ext();
      num("opcua.RequestHandle", handle, h, r.p - h);
      num("opcua.ServiceResult", status, h, r.p - h);
      field(fmt("Request handle: %u, service result: %s", handle, opcua_status_name(status).c_str()), h, r.p - h);
      if (status & 0x80000000u) r_.opcua_bad = true;
    }
    std::string s = name;
    if (status) s += " [" + opcua_status_name(status) + "]";
    if (!r.ok) return s;
    std::vector<std::string> list;
    size_t total = 0;
    const auto add = [&](const std::string& v, size_t from) {
      field(v, from, r.p - from, 2);
      if (list.size() < 4) list.push_back(v);
      ++total;
    };
    switch (id) {
      case 631: {  // ReadRequest
        r.u64();
        r.u32();
        for (int32_t i = 0, n = r.count(); i < n && r.ok && i < 256; ++i) {
          const size_t f = r.p;
          std::string nid = r.nodeid();
          const uint32_t attr = r.u32();
          r.str();
          r.qname();
          str("opcua.nodeid", nid, f, r.p - f);
          if (attr != 13) nid += fmt(" (attribute %u)", attr);
          add(nid, f);
        }
        break;
      }
      case 634: {  // ReadResponse
        for (int32_t i = 0, n = r.count(); i < n && r.ok && i < 256; ++i) {
          const size_t f = r.p;
          const std::string v = r.datavalue();
          str("opcua.value", v, f, r.p - f);
          add(v, f);
        }
        break;
      }
      case 673: {  // WriteRequest
        for (int32_t i = 0, n = r.count(); i < n && r.ok && i < 256; ++i) {
          const size_t f = r.p;
          const std::string nid = r.nodeid();
          r.u32();
          r.str();
          const std::string v = r.datavalue();
          str("opcua.nodeid", nid, f, r.p - f);
          str("opcua.value", v, f, r.p - f);
          add(nid + " = " + v, f);
        }
        break;
      }
      case 676: {  // WriteResponse
        for (int32_t i = 0, n = r.count(); i < n && r.ok && i < 256; ++i) {
          const size_t f = r.p;
          const uint32_t st = r.u32();
          if (st & 0x80000000u) r_.opcua_bad = true;
          add(opcua_status_name(st), f);
        }
        break;
      }
      case 527: {  // BrowseRequest
        r.nodeid();
        r.u64();
        r.u32();
        r.u32();
        for (int32_t i = 0, n = r.count(); i < n && r.ok && i < 256; ++i) {
          const size_t f = r.p;
          const std::string nid = r.nodeid();
          r.u32();
          r.nodeid();
          r.u8();
          r.u32();
          r.u32();
          str("opcua.nodeid", nid, f, r.p - f);
          add(nid, f);
        }
        break;
      }
      case 530: {  // BrowseResponse
        for (int32_t i = 0, n = r.count(); i < n && r.ok && i < 64; ++i) {
          r.u32();
          r.skip_bytes();
          for (int32_t j = 0, m = r.count(); j < m && r.ok && j < 1024; ++j) {
            const size_t f = r.p;
            r.nodeid();
            r.u8();
            const std::string nid = r.nodeid();
            r.qname();
            const std::string dn = r.ltext();
            r.u32();
            r.nodeid();
            str("opcua.nodeid", nid, f, r.p - f);
            add(dn + " (" + nid + ")", f);
          }
        }
        if (total) s += fmt(", %zu references", total);
        break;
      }
      case 461: {  // CreateSessionRequest
        r.str();
        r.str();
        const std::string app = r.ltext();
        r.u32();
        r.str();
        r.str();
        for (int32_t i = 0, n = r.count(); i < n && r.ok; ++i) r.str();
        r.str();
        const std::string url = r.str(160);
        const std::string session = r.str(80);
        if (!app.empty()) list.push_back("client \"" + app + "\"");
        if (!session.empty()) list.push_back("session \"" + session + "\"");
        if (!url.empty()) list.push_back(url);
        break;
      }
      case 467: {  // ActivateSessionRequest
        r.str();
        r.skip_bytes();
        for (int32_t i = 0, n = r.count(); i < n && r.ok; ++i) r.skip_bytes(), r.skip_bytes();
        for (int32_t i = 0, n = r.count(); i < n && r.ok; ++i) r.str();
        size_t body = 0, body_end = 0;
        const uint32_t tok = r.ext(&body, &body_end);
        if (tok == 324 && body) {
          Ua t{*this, body, body_end};
          t.str();
          const std::string user = t.str(60);
          str("opcua.UserName", user);
          list.push_back("user \"" + user + "\"");
        } else if (tok == 321) {
          list.push_back("anonymous");
        } else if (tok == 327) {
          list.push_back("certificate");
        } else if (tok == 940) {
          list.push_back("issued token");
        }
        break;
      }
      case 428:  // GetEndpointsRequest
      case 422: {  // FindServersRequest
        const std::string url = r.str(160);
        if (!url.empty()) list.push_back(url);
        break;
      }
      case 446: {  // OpenSecureChannelRequest
        r.u32();
        const uint32_t rt = r.u32(), mode = r.u32();
        static const char* const kMode[] = {"Invalid", "None", "Sign", "SignAndEncrypt"};
        list.push_back(std::string(rt ? "Renew" : "Issue") + ", mode " + (mode < 4 ? kMode[mode] : "?"));
        break;
      }
      case 829: {  // PublishResponse
        const uint32_t sub = r.u32();
        for (int32_t i = 0, n = r.count(); i < n && r.ok; ++i) r.u32();
        r.u8();
        const uint32_t nseq = r.u32();
        r.u64();
        s += fmt(" (subscription %u, #%u)", sub, nseq);
        for (int32_t i = 0, n = r.count(); i < n && r.ok && i < 16; ++i) {
          size_t body = 0, body_end = 0;
          const uint32_t tid = r.ext(&body, &body_end);
          if (tid != 811 || !body) continue;  // DataChangeNotification
          Ua t{*this, body, body_end};
          for (int32_t j = 0, m = t.count(); j < m && t.ok && j < 256; ++j) {
            const size_t f = t.p;
            const uint32_t ch = t.u32();
            const std::string v = t.datavalue();
            str("opcua.value", v, f, t.p - f);
            field(fmt("Item %u = %s", ch, v.c_str()), f, t.p - f, 2);
            if (list.size() < 4) list.push_back(fmt("%u=", ch) + v);
            ++total;
          }
        }
        break;
      }
      case 712: {  // CallRequest
        for (int32_t i = 0, n = r.count(); i < n && r.ok && i < 64; ++i) {
          const size_t f = r.p;
          const std::string obj = r.nodeid();
          const std::string method = r.nodeid();
          for (int32_t j = 0, m = r.count(); j < m && r.ok; ++j) r.variant();
          add("method " + method + " on " + obj, f);
        }
        break;
      }
      case 751: {  // CreateMonitoredItemsRequest
        r.u32();
        r.u32();
        for (int32_t i = 0, n = r.count(); i < n && r.ok && i < 256; ++i) {
          const size_t f = r.p;
          const std::string nid = r.nodeid();
          r.u32();
          r.str();
          r.qname();
          r.u32();
          r.u32();
          r.u64();
          r.ext();
          r.u32();
          r.u8();
          str("opcua.nodeid", nid, f, r.p - f);
          add(nid, f);
        }
        break;
      }
      default: break;
    }
    if (!list.empty()) {
      s += ": ";
      for (size_t i = 0; i < list.size(); ++i) s += (i ? ", " : "") + list[i];
      if (total > list.size()) s += fmt(" (+%zu more)", total - list.size());
    }
    return s;
  }
