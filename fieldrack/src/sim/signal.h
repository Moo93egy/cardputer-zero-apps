#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace fieldrack::sim {

// Where a signal lives. The first four are the Modbus tables, the next two PROFINET process data
// (named from the controller's side, as in a PLC: inputs come from the device), the last two are OPC
// values that the client may write, or only read.
// What a signal can address in a PROFINET device.
constexpr int kPnSlots = 128, kPnSlotBytes = 256;

enum class Area { Coil, Discrete, Holding, InputReg, PnInput, PnOutput, OpcWrite, OpcRead };
enum class Type { Bool, U8, I8, U16, I16, U32, I32, F32, F64 };
// Order of the bytes of a value of 2 or more registers. A is the most significant byte.
enum class Order { ABCD, CDAB, BADC, DCBA };
// How the value changes by itself.
enum class Wave { Manual, Ramp, Sine, Square, Random, Counter };

struct Signal {
  std::string name;
  Area area = Area::Holding;
  int slot = 1;         // PROFINET only
  int address = 0;      // Modbus: 0-based protocol address. PROFINET: byte offset in the slot
  int bit = 0;          // Bool in a register or byte
  Type type = Type::U16;
  Order order = Order::ABCD;
  Wave wave = Wave::Manual;
  double value = 0;     // start value (Manual), engineering units
  double min = 0, max = 100;
  double period_s = 10; // one full cycle; Counter and Random: time per step
  double scale = 1;     // engineering value = raw value x scale
  std::string unit;
  std::string node;     // OPC only: the node ID. "" = made from the name
};

bool is_modbus(Area a);
bool is_opc(Area a);
bool is_bit_table(Area a);          // Coil, Discrete
int type_bytes(Type t);             // Bool: 1
int registers(const Signal& s);     // Modbus registers (or bits) the signal covers
const char* area_name(Area a);      // "Coil", ...
const char* type_name(Type t);      // "BOOL", "UINT16", ...
const char* order_name(Order o);
const char* wave_name(Wave w);
constexpr int kAreas = 8, kTypes = 9, kOrders = 4, kWaves = 6;

// "HR 40001", "Coil 00001.", "IW slot 1 byte 2": the address as people write it.
std::string address_text(const Signal& s, bool one_based);
// "" or why the signal can't work as it is.
std::string check(const Signal& s);

// Engineering value -> bytes (big-endian, then `order`), and back. Values outside the type's range
// are clamped. `out`/`in` hold type_bytes() bytes, for register areas always an even number.
// Bool changes or reads only its bit.
void encode(const Signal& s, double value, uint8_t* out);
double decode(const Signal& s, const uint8_t* in);
int wire_bytes(const Signal& s);    // bytes encode() writes

// The value of an automatic signal at time t (seconds since the start). `step` makes Random
// repeatable per signal.
double wave_value(const Signal& s, double t, unsigned seed);

// The smallest and largest engineering value the type can hold. False: FLOAT, no limit worth a word.
bool value_range(const Signal& s, double& lo, double& hi);
// "" or why the value doesn't fit ("UINT16 holds 0 to 65535").
std::string check_value(const Signal& s, double v);

// "23.5 °C", "ON". `digits` limits the length.
std::string value_text(const Signal& s, double v, bool with_unit = true);
// Parses what a person types ("on", "0x1F", "23.5").
bool parse_value(const std::string& text, double& out);

}  // namespace fieldrack::sim
