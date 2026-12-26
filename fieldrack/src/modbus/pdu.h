#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "sim/bytes.h"
#include "sim/signal.h"

// Modbus protocol data units, after "MODBUS Application Protocol Specification V1.1b3".
namespace fieldrack::modbus {

constexpr size_t kMaxPdu = 253;

enum Exception : uint8_t {
  kIllegalFunction = 1, kIllegalAddress = 2, kIllegalValue = 3, kDeviceFailure = 4, kAcknowledge = 5, kBusy = 6,
  kGatewayPath = 10, kGatewayTarget = 11
};
const char* exception_text(int code);
const char* function_name(int fc);

// The four tables of a slave.
class Memory {
 public:
  Memory();
  std::vector<uint8_t> coil, discrete;       // 0 or 1
  std::vector<uint16_t> holding, input;
  std::vector<uint8_t> listed[4];            // by sim::Area: the address belongs to a signal

  void list(const sim::Signal& s);
  void unlist();                           // forgets all signals, keeps the values
  void write(const sim::Signal& s, double value);
  double read(const sim::Signal& s) const;
};

// Answers one request. `strict`: addresses that no signal uses give "illegal data address".
// `wrote` is set to a short description when the request changed something.
Bytes answer(Memory& m, const Bytes& request, bool strict, std::string* wrote = nullptr);
Bytes exception(uint8_t function, uint8_t code);

// ---------- master side ----------

struct Block {               // one read request
  sim::Area area;
  int address = 0, count = 0;
  std::vector<size_t> signals;
};
// Groups the signals into as few read requests as possible, without touching addresses in between.
std::vector<Block> plan(const std::vector<sim::Signal>& signals);
Bytes read_request(const Block& b);
// Checks the answer to read_request() and gives each value's bytes. "" or what is wrong.
std::string read_answer(const Block& b, const Bytes& pdu, Bytes& data);
double block_value(const Block& b, const Bytes& data, const sim::Signal& s);

// The request that writes one signal. Empty when it can't be written (inputs).
// A bit in a register uses Mask Write (22).
Bytes write_request(const sim::Signal& s, double value);
// "" when `pdu` is a good answer to `request`.
std::string check_answer(const Bytes& request, const Bytes& pdu);

// ---------- framing ----------

uint16_t crc16(const uint8_t* p, size_t n);
Bytes rtu_frame(uint8_t unit, const Bytes& pdu);
// Length of the RTU frame that starts at p, from its function code: >0 the length, 0 need more
// bytes, -1 unknown function.
int rtu_length(const uint8_t* p, size_t n, bool request);
Bytes tcp_frame(uint16_t tid, uint8_t unit, const Bytes& pdu);

}  // namespace fieldrack::modbus
