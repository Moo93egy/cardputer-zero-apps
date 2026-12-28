#include "profinet/gsdml.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <pugixml.hpp>

#include "profinet/engines.h"

namespace fieldrack::profinet {

using namespace sim;

const std::vector<PnModule>& catalog() {
  static const std::vector<PnModule> all = [] {
    std::vector<PnModule> v;
    const char* const names[] = {"Input", "Output", "Input/output"};
    for (unsigned kind = 1; kind <= 3; ++kind)
      for (unsigned n = 1; n <= 64; n *= 2) {
        PnModule m;
        m.ident = kind << 8 | n;
        m.name = std::string(names[kind - 1]) + " " + std::to_string(n) + (n == 1 ? " byte" : " bytes");
        m.subs.push_back({1, 1, static_cast<uint16_t>(kind & 1 ? n : 0), static_cast<uint16_t>(kind & 2 ? n : 0), {}});
        v.push_back(std::move(m));
      }
    return v;
  }();
  return all;
}

bool catalog_module(uint32_t ident, PnModule& m) {
  const auto i = std::find_if(catalog().begin(), catalog().end(), [&](const PnModule& c) { return c.ident == ident; });
  if (i == catalog().end()) return false;
  m = *i;
  return true;
}

// ---------- writing our own file ----------

namespace {
constexpr const char* kFileDate = "20261225";  // changes when the content of the file changes

std::string hex(uint32_t v, int digits) {
  char b[16];
  snprintf(b, sizeof b, "0x%0*X", digits, v);
  return b;
}
}  // namespace

std::string own_gsdml_name() { return std::string("GSDML-V2.4-FieldRack-Simulator-") + kFileDate + ".xml"; }

std::string own_gsdml() {
  std::string refs, modules, texts;
  const auto text = [&](const std::string& id, const std::string& value) { texts += "          <Text TextId=\"" + id + "\" Value=\"" + value + "\"/>\n"; };
  text("T_Info", "FieldRack: a simulated IO device for tests. Not for production use.");
  text("T_Head", "FieldRack simulator");
  text("T_Interface", "PROFINET interface");
  text("T_Port", "Port 1");
  text("T_Byte", "Byte");
  for (const auto& m : catalog()) {
    const std::string id = "M_" + hex(m.ident, 3).substr(2);
    const PnSubmodule& s = m.subs[0];
    text(id, m.name);
    refs += "            <ModuleItemRef ModuleItemTarget=\"" + id + "\" AllowedInSlots=\"1..16\"/>\n";
    const auto data = [](const char* tag, int n) {
      std::string x;
      if (!n) return x;
      x = std::string("                <") + tag + " Consistency=\"All items consistency\">\n";
      for (int i = 0; i < n; ++i) x += "                  <DataItem DataType=\"Unsigned8\" UseAsBits=\"true\" TextId=\"T_Byte\"/>\n";
      return x + "                </" + tag + ">\n";
    };
    modules += "        <ModuleItem ID=\"" + id + "\" ModuleIdentNumber=\"" + hex(m.ident, 8) + "\">\n"
               "          <ModuleInfo>\n"
               "            <Name TextId=\"" + id + "\"/>\n"
               "            <InfoText TextId=\"" + id + "\"/>\n"
               "            <OrderNumber Value=\"FIELDRACK-SIM\"/>\n"
               "          </ModuleInfo>\n"
               "          <VirtualSubmoduleList>\n"
               "            <VirtualSubmoduleItem ID=\"" + id + "_S\" SubmoduleIdentNumber=\"0x00000001\" MayIssueProcessAlarm=\"false\">\n"
               "              <IOData>\n" + data("Input", s.in) + data("Output", s.out) +
               "              </IOData>\n"
               "              <ModuleInfo>\n"
               "                <Name TextId=\"" + id + "\"/>\n"
               "                <InfoText TextId=\"" + id + "\"/>\n"
               "              </ModuleInfo>\n"
               "            </VirtualSubmoduleItem>\n"
               "          </VirtualSubmoduleList>\n"
               "        </ModuleItem>\n";
  }
  return std::string(R"(<?xml version="1.0" encoding="utf-8"?>
<ISO15745Profile xmlns="http://www.profibus.com/GSDML/2003/11/DeviceProfile" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xsi:schemaLocation="http://www.profibus.com/GSDML/2003/11/DeviceProfile ..\xsd\GSDML-DeviceProfile-V2.4.xsd">
  <ProfileHeader>
    <ProfileIdentification>PROFINET Device Profile</ProfileIdentification>
    <ProfileRevision>1.00</ProfileRevision>
    <ProfileName>Device Profile for PROFINET Devices</ProfileName>
    <ProfileSource>PROFIBUS Nutzerorganisation e. V. (PNO)</ProfileSource>
    <ProfileClassID>Device</ProfileClassID>
    <ISO15745Reference>
      <ISO15745Part>4</ISO15745Part>
      <ISO15745Edition>1</ISO15745Edition>
      <ProfileTechnology>GSDML</ProfileTechnology>
    </ISO15745Reference>
  </ProfileHeader>
  <ProfileBody>
    <DeviceIdentity VendorID=")") + hex(kVendorId, 4) + "\" DeviceID=\"" + hex(kDeviceId, 4) + R"(">
      <InfoText TextId="T_Info"/>
      <VendorName Value="FieldRack"/>
    </DeviceIdentity>
    <DeviceFunction>
      <Family MainFamily="I/O" ProductFamily="FieldRack"/>
    </DeviceFunction>
    <ApplicationProcess>
      <DeviceAccessPointList>
        <DeviceAccessPointItem ID="DAP1" PNIO_Version="V2.31" PhysicalSlots="0..16" ModuleIdentNumber="0x00000001" MinDeviceInterval="32" DNS_CompatibleName="fieldrack" FixedInSlots="0" ObjectUUID_LocalIndex="1" MultipleWriteSupported="true" DeviceAccessSupported="false" CheckDeviceID_Allowed="true" NameOfStationNotTransferable="false" LLDP_NoD_Supported="true" ResetToFactoryModes="2">
          <ModuleInfo>
            <Name TextId="T_Head"/>
            <InfoText TextId="T_Info"/>
            <VendorName Value="FieldRack"/>
            <OrderNumber Value="FIELDRACK-SIM"/>
            <HardwareRelease Value="1"/>
            <SoftwareRelease Value="V1.0"/>
          </ModuleInfo>
          <CertificationInfo ConformanceClass="A" ApplicationClass="" NetloadClass="I"/>
          <IOConfigData MaxInputLength="1100" MaxOutputLength="1100" MaxDataLength="2200"/>
          <UseableModules>
)" + refs + R"(          </UseableModules>
          <VirtualSubmoduleList>
            <VirtualSubmoduleItem ID="DAP1_S" SubmoduleIdentNumber="0x00000001" MayIssueProcessAlarm="false" Writeable_IM_Records="1 2 3">
              <IOData/>
              <ModuleInfo>
                <Name TextId="T_Head"/>
                <InfoText TextId="T_Info"/>
              </ModuleInfo>
            </VirtualSubmoduleItem>
          </VirtualSubmoduleList>
          <SystemDefinedSubmoduleList>
            <InterfaceSubmoduleItem ID="DAP1_IF" SubslotNumber="32768" TextId="T_Interface" SubmoduleIdentNumber="0x00008000" SupportedRT_Classes="RT_CLASS_1" SupportedProtocols="LLDP" DCP_HelloSupported="false" PTP_BoundarySupported="true" DCP_BoundarySupported="true">
              <ApplicationRelations StartupMode="Advanced">
                <TimingProperties SendClock="32" ReductionRatio="1 2 4 8 16 32 64 128 256 512"/>
              </ApplicationRelations>
            </InterfaceSubmoduleItem>
            <PortSubmoduleItem ID="DAP1_P1" SubslotNumber="32769" TextId="T_Port" SubmoduleIdentNumber="0x00008001" MaxPortTxDelay="160" MaxPortRxDelay="350">
              <MAUTypeList>
                <MAUTypeItem Value="16"/>
              </MAUTypeList>
            </PortSubmoduleItem>
          </SystemDefinedSubmoduleList>
        </DeviceAccessPointItem>
      </DeviceAccessPointList>
      <ModuleList>
)" + modules + R"(      </ModuleList>
      <ExternalTextList>
        <PrimaryLanguage>
)" + texts + R"(        </PrimaryLanguage>
      </ExternalTextList>
    </ApplicationProcess>
  </ProfileBody>
</ISO15745Profile>
)";
}

// ---------- reading ----------

namespace {

using pugi::xml_node;

uint32_t number(const char* s) { return static_cast<uint32_t>(strtoul(s, nullptr, 0)); }

// "0..4 6 9..10"
std::vector<int> number_list(const char* s) {
  std::vector<int> v;
  while (*s) {
    char* end = nullptr;
    const long a = strtol(s, &end, 0);
    if (end == s) {
      ++s;
      continue;
    }
    long b = a;
    s = end;
    if (s[0] == '.' && s[1] == '.') {
      b = strtol(s + 2, &end, 0);
      s = end > s + 2 ? end : s + 2;
    }
    for (long i = a; i <= b && i <= 0xffff && v.size() < 0x8000; ++i) v.push_back(static_cast<int>(i));
  }
  return v;
}

struct Context {
  std::map<std::string, std::string> texts;
  std::map<std::string, xml_node> modules, submodules;
  std::string text(const xml_node& n) const {
    const auto t = texts.find(n.attribute("TextId").value());
    return t == texts.end() ? n.attribute("TextId").value() : t->second;
  }
};

// Bytes of one DataItem; -1: a type this program doesn't know.
int data_size(const xml_node& item) {
  static const std::map<std::string, int> sizes = {
      {"Boolean", 1}, {"Integer8", 1}, {"Unsigned8", 1}, {"Integer16", 2}, {"Unsigned16", 2}, {"Integer32", 4}, {"Unsigned32", 4}, {"Integer64", 8},
      {"Unsigned64", 8}, {"Float32", 4}, {"Float64", 8}, {"Date", 7}, {"TimeOfDay with date indication", 6}, {"TimeOfDay without date indication", 4},
      {"TimeDifference with date indication", 6}, {"TimeDifference without date indication", 4}, {"NetworkTime", 8}, {"NetworkTimeDifference", 8},
      {"Unsigned8+Unsigned8", 2}, {"Float32+Unsigned8", 5}, {"Float32+Status8", 5}, {"N2", 2}, {"N4", 4}, {"V2", 2}, {"L2", 2}, {"R2", 2}, {"T2", 2},
      {"T4", 4}, {"D2", 2}, {"E2", 2}, {"C4", 4}, {"X2", 2}, {"X4", 4}, {"F_MessageTrailer4Byte", 4}, {"F_MessageTrailer5Byte", 5}};
  const auto i = sizes.find(item.attribute("DataType").value());
  if (i != sizes.end()) return i->second;
  return item.attribute("Length") ? item.attribute("Length").as_int() : -1;
}

int io_size(const xml_node& io, std::string& problem) {
  int n = 0;
  for (const auto& item : io.children("DataItem")) {
    const int k = data_size(item);
    if (k < 0) problem = std::string("data type ") + item.attribute("DataType").value();
    else n += k;
  }
  if (n > 1440) problem = "too much data";
  return std::min(n, 1440);
}

// Signals for the data items of one direction, starting at byte `at` of the slot.
void add_points(const Context& c, const xml_node& io, Area area, int at, std::vector<Signal>& points) {
  static const std::map<std::string, Type> types = {{"Boolean", Type::U8}, {"Unsigned8", Type::U8}, {"Integer8", Type::I8}, {"Unsigned16", Type::U16},
      {"Integer16", Type::I16}, {"Unsigned32", Type::U32}, {"Integer32", Type::I32}, {"Float32", Type::F32}, {"Float64", Type::F64}, {"Float32+Unsigned8", Type::F32}, {"Float32+Status8", Type::F32}};
  for (const auto& item : io.children("DataItem")) {
    const int n = std::max(data_size(item), 0);
    const auto t = types.find(item.attribute("DataType").value());
    Signal s;
    s.area = area;
    s.address = at;
    s.max = 1;
    bool bits = false;
    for (const auto& b : item.children("BitDataItem")) {
      const int bit = b.attribute("BitOffset").as_int();
      if (bit < 0 || bit >= n * 8) continue;
      bits = true;
      s.type = Type::Bool;
      s.bit = bit % 8;
      s.address = at + n - 1 - bit / 8;  // bit 0 is in the last byte of a big-endian word
      s.name = c.text(b);
      points.push_back(s);
    }
    if (!bits && t != types.end()) {
      s.type = t->second;
      s.name = c.text(item);
      s.max = 100;
      points.push_back(s);
    }
    at += n;
  }
}

// Start-up parameters with their default values.
std::vector<PnParam> parameters(const xml_node& sub) {
  struct P { int order; PnParam p; };
  std::vector<P> v;
  for (const auto& r : sub.child("RecordDataList").children("ParameterRecordDataItem")) {
    PnParam p;
    p.index = static_cast<uint16_t>(number(r.attribute("Index").value()));
    p.data.resize(std::min(number(r.attribute("Length").value()), 4096u));
    const auto put = [&](size_t at, const Bytes& b) {
      for (size_t i = 0; i < b.size() && at + i < p.data.size(); ++i) p.data[at + i] = b[i];
    };
    const auto byte_list = [](const char* s) {
      Bytes b;
      for (const int x : number_list(s)) b.push_back(static_cast<uint8_t>(x));
      return b;
    };
    for (const auto& c : r.children("Const")) put(c.attribute("ByteOffset").as_uint(), byte_list(c.attribute("Data").value()));
    for (const auto& f : r.children("Ref")) {
      const std::string type = f.attribute("DataType").value();
      const char* value = f.attribute("DefaultValue").value();
      const size_t at = f.attribute("ByteOffset").as_uint();
      if (type == "Bit" || type == "BitArea") {
        const unsigned bit = f.attribute("BitOffset").as_uint() & 7, len = std::clamp(f.attribute("BitLength").as_uint(1), 1u, 8u);
        if (at < p.data.size()) {
          const unsigned mask = ((1u << len) - 1) << bit;
          p.data[at] = static_cast<uint8_t>((p.data[at] & ~mask) | (number(value) << bit & mask));
        }
      } else if (type == "VisibleString" || type == "UnicodeString8") {
        const std::string s = value;
        put(at, Bytes(s.begin(), s.end()));
      } else if (type == "OctetString") {
        put(at, byte_list(value));
      } else if (type == "Float32" || type == "Float64") {
        Writer w;
        const double d = strtod(value, nullptr);
        const auto f32 = static_cast<float>(d);
        uint32_t u = 0;
        uint64_t l = 0;
        memcpy(&u, &f32, 4);
        memcpy(&l, &d, 8);
        type == "Float32" ? w.u32(u) : w.u32(static_cast<uint32_t>(l >> 32)).u32(static_cast<uint32_t>(l));
        put(at, w.b);
      } else {
        const int n = data_size(f);
        const long long x = strtoll(value, nullptr, 0);
        Bytes b;
        for (int i = n - 1; i >= 0; --i) b.push_back(static_cast<uint8_t>(i < 8 ? x >> (8 * i) : 0));
        put(at, b);
      }
    }
    v.push_back({r.attribute("TransferSequence").as_int(), std::move(p)});
  }
  std::stable_sort(v.begin(), v.end(), [](const P& a, const P& b) { return a.order < b.order; });
  std::vector<PnParam> out;
  for (auto& p : v) out.push_back(std::move(p.p));
  return out;
}

void add_submodule(const xml_node& s, int subslot, PnModule& m, std::string& problem, const Context& c, std::vector<Signal>* points) {
  if (strcmp(s.attribute("PROFIsafeSupported").value(), "true") == 0) problem = "PROFIsafe (safety) isn't supported";
  const xml_node io = s.child("IOData");
  if (io.attribute("IOPS_Length").as_int(1) != 1 || io.attribute("IOCS_Length").as_int(1) != 1) problem = "status bytes of an unusual size";
  if (s.attribute("API").as_int(0) != 0) problem = "needs a device profile (API)";
  PnSubmodule p;
  p.subslot = static_cast<uint16_t>(subslot);
  p.ident = number(s.attribute("SubmoduleIdentNumber").value());
  p.in = static_cast<uint16_t>(io_size(io.child("Input"), problem));
  p.out = static_cast<uint16_t>(io_size(io.child("Output"), problem));
  p.params = parameters(s);
  if (points) {
    int in = 0, out = 0;
    for (const auto& o : m.subs) in += o.in, out += o.out;
    add_points(c, io.child("Input"), Area::PnInput, in, *points);
    add_points(c, io.child("Output"), Area::PnOutput, out, *points);
  }
  m.subs.push_back(std::move(p));
}

// The submodules a module always has. Optional ones, which the user would plug by hand, are left out.
void add_submodules(const Context& c, const xml_node& module, PnModule& m, std::string& problem, std::vector<Signal>* points = nullptr) {
  for (const auto& s : module.child("VirtualSubmoduleList").children("VirtualSubmoduleItem")) {
    auto fixed = number_list(s.attribute("FixedInSubslots").as_string("1"));
    if (fixed.empty()) fixed = {1};
    for (const int sub : fixed) add_submodule(s, sub, m, problem, c, points);
  }
  for (const auto& r : module.child("UseableSubmodules").children("SubmoduleItemRef")) {
    const auto s = c.submodules.find(r.attribute("SubmoduleItemTarget").value());
    if (s == c.submodules.end()) continue;
    for (const int sub : number_list(r.attribute("FixedInSubslots").value())) add_submodule(s->second, sub, m, problem, c, points);
  }
  for (const auto& s : module.child("SystemDefinedSubmoduleList").children()) {
    const bool interface = strcmp(s.name(), "InterfaceSubmoduleItem") == 0;
    if (!interface && strcmp(s.name(), "PortSubmoduleItem") != 0) continue;
    PnSubmodule p;
    p.subslot = static_cast<uint16_t>(number(s.attribute("SubslotNumber").as_string(interface ? "32768" : "32769")));
    p.ident = number(s.attribute("SubmoduleIdentNumber").value());
    m.subs.push_back(std::move(p));
  }
  if (m.subs.empty()) problem = "needs submodules chosen by hand";
  std::sort(m.subs.begin(), m.subs.end(), [](const PnSubmodule& a, const PnSubmodule& b) { return a.subslot < b.subslot; });
}

}  // namespace

std::vector<Signal> signals_for(const GsdHead& h, const std::vector<PnModule>& plugged) {
  std::vector<Signal> out;
  for (const auto& p : plugged) {
    const auto m = std::find_if(h.modules.begin(), h.modules.end(), [&](const GsdModule& g) { return g.module.ident == p.ident; });
    if (m == h.modules.end()) continue;
    for (Signal s : m->points) {
      if (p.slot >= kPnSlots || s.address + wire_bytes(s) > kPnSlotBytes) continue;  // beyond what a signal can address
      s.slot = p.slot;
      if (s.name.empty() || s.name.size() > 40) s.name = address_text(s, false);
      if (std::any_of(out.begin(), out.end(), [&](const Signal& o) { return o.name == s.name; })) s.name += " " + address_text(s, false);
      out.push_back(std::move(s));
    }
  }
  return out;
}

bool parse_gsdml(const std::string& xml, Gsdml& g, std::string& error) {
  g = Gsdml{};
  pugi::xml_document doc;
  const auto res = doc.load_buffer(xml.data(), xml.size());
  if (!res) return error = std::string("This isn't a readable XML file: ") + res.description(), false;
  const xml_node body = doc.child("ISO15745Profile").child("ProfileBody");
  const xml_node app = body.child("ApplicationProcess"), identity = body.child("DeviceIdentity");
  const xml_node heads = app.child("DeviceAccessPointList");
  if (!identity || !heads) return error = "This isn't a GSDML device description", false;
  Context c;
  for (const auto& t : app.child("ExternalTextList").child("PrimaryLanguage").children("Text")) c.texts[t.attribute("TextId").value()] = t.attribute("Value").value();
  for (const auto& m : app.child("ModuleList").children("ModuleItem")) c.modules[m.attribute("ID").value()] = m;
  for (const auto& s : app.child("SubmoduleList").children("SubmoduleItem")) c.submodules[s.attribute("ID").value()] = s;
  g.vendor_name = identity.child("VendorName").attribute("Value").value();
  g.info = c.text(identity.child("InfoText"));
  for (const auto& d : heads.children("DeviceAccessPointItem")) {
    GsdHead h;
    const xml_node info = d.child("ModuleInfo");
    h.name = c.text(info.child("Name"));
    h.order = info.child("OrderNumber").attribute("Value").value();
    h.station.vendor = static_cast<uint16_t>(number(identity.attribute("VendorID").value()));
    h.station.device = static_cast<uint16_t>(number(identity.attribute("DeviceID").value()));
    h.station.product = h.name;
    h.station.order = h.order;
    h.station.min_interval = std::clamp(d.attribute("MinDeviceInterval").as_uint(32), 1u, 0xffffu);
    const std::string modes = d.child("SystemDefinedSubmoduleList").child("InterfaceSubmoduleItem").child("ApplicationRelations").attribute("StartupMode").value();
    h.station.advanced = modes.find("Advanced") != std::string::npos;
    PnModule head;
    head.slot = static_cast<uint16_t>(number(d.attribute("FixedInSlots").as_string("0")));
    head.ident = number(d.attribute("ModuleIdentNumber").value());
    head.name = h.name;
    std::string problem;
    add_submodules(c, d, head, problem);
    if (!problem.empty()) h.name += " (" + problem + ")";
    for (const int s : number_list(d.attribute("PhysicalSlots").value())) if (s != head.slot) h.slots.push_back(s);
    h.station.modules.push_back(std::move(head));
    for (const auto& r : d.child("UseableModules").children("ModuleItemRef")) {
      const auto m = c.modules.find(r.attribute("ModuleItemTarget").value());
      if (m == c.modules.end()) continue;
      GsdModule x;
      const xml_node mi = m->second.child("ModuleInfo");
      x.module.ident = number(m->second.attribute("ModuleIdentNumber").value());
      x.module.name = c.text(mi.child("Name"));
      x.order = mi.child("OrderNumber").attribute("Value").value();
      x.allowed = number_list(r.attribute("AllowedInSlots").value());
      x.fixed = number_list(r.attribute("FixedInSlots").value());
      const auto used = number_list(r.attribute("UsedInSlots").value());
      if (x.allowed.empty()) x.allowed = !x.fixed.empty() ? x.fixed : !used.empty() ? used : h.slots;
      add_submodules(c, m->second, x.module, x.unsupported, &x.points);
      h.modules.push_back(std::move(x));
    }
    for (const auto& m : h.modules)
      for (const int s : m.fixed) {
        PnModule f = m.module;
        f.slot = static_cast<uint16_t>(s);
        h.station.modules.push_back(std::move(f));
      }
    std::sort(h.station.modules.begin(), h.station.modules.end(), [](const PnModule& a, const PnModule& b) { return a.slot < b.slot; });
    g.heads.push_back(std::move(h));
  }
  if (g.heads.empty()) return error = "The file describes no device", false;
  return true;
}

}  // namespace fieldrack::profinet
