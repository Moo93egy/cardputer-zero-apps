#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "net/net.h"
#include "sim/bytes.h"

// PROFINET IO frames and blocks shared by the device and the controller: DCP, DCE/RPC, the
// connection blocks, cyclic frames and alarms. Written from IEC 61158-6-10 as documented by public
// captures. The layout knowledge and the captured S7-1500 frames used in the tests come from pnio-rs
// (https://github.com/core-engineering/pnio-rs, MIT OR Apache-2.0).
namespace fieldrack::profinet {

using net::Mac;
constexpr uint16_t kEtherType = 0x8892;
constexpr uint16_t kRpcPort = 0x8894;  // 34964
constexpr Mac kDcpMulticast{0x01, 0x0e, 0xcf, 0, 0, 0};
constexpr double kTickUs = 31.25;  // the base unit of every PROFINET time

// ---------- frames ----------

struct Frame {
  Mac dst{}, src{};
  uint16_t id = 0;
  Bytes body;  // after the frame ID
};
bool parse_frame(const uint8_t* p, size_t n, Frame& f);  // accepts an 802.1Q tag
// `tag`: VLAN priority tag (0xC000 cyclic, 0xA000 low alarms), 0 for none. Pads to 60 bytes.
Bytes make_frame(const Mac& dst, const Mac& src, uint16_t id, const Bytes& body, uint16_t tag = 0);

// ---------- DCP: discovery and basic configuration ----------

struct DcpBlock {
  uint8_t option = 0, sub = 0;
  uint16_t info = 0;  // block info (answers) or qualifier (Set requests)
  Bytes value;
};
struct Dcp {
  uint8_t service = 0;   // 3 Get, 4 Set, 5 Identify
  uint8_t type = 0;      // 0 request, 1 answer, 5 not supported
  uint32_t xid = 0;
  uint16_t delay = 0;
  std::vector<DcpBlock> blocks;
};
constexpr uint16_t kDcpGetSet = 0xfefd, kDcpIdentify = 0xfefe, kDcpIdentifyAnswer = 0xfeff;
bool parse_dcp(const Frame& f, Dcp& d);
Bytes make_dcp(const Dcp& d);

struct Station {        // what DCP tells about a station
  Mac mac{};
  std::string name, type;
  uint16_t vendor = 0, device = 0;
  uint8_t role = 0;     // bit 0 IO device, bit 1 IO controller, bit 3 supervisor
  uint32_t ip = 0, mask = 0, gateway = 0;
};
Station station_from(const Frame& f, const Dcp& d);
// The answer to an Identify or Get request, or an empty buffer when it isn't for this station.
Bytes answer_dcp(const Frame& f, const Dcp& d, const Station& me);

Dcp identify_all(uint32_t xid);
Dcp identify_name(uint32_t xid, const std::string& name);
Dcp set_name(uint32_t xid, const std::string& name, bool permanent);
Dcp set_ip(uint32_t xid, uint32_t ip, uint32_t mask, uint32_t gateway, bool permanent);
Dcp flash_led(uint32_t xid);
// "" when a Set answer reports success.
std::string set_result(const Dcp& answer);

// ---------- DCE/RPC ----------

using Uuid = std::array<uint8_t, 16>;
extern const Uuid kDeviceInterface, kControllerInterface;
Uuid object_uuid(uint16_t instance, uint16_t device, uint16_t vendor);
Uuid random_uuid();

enum Op : uint16_t { kConnect = 0, kRelease = 1, kRead = 2, kWrite = 3, kControl = 4, kReadImplicit = 5 };
enum Ptype : uint8_t { kRequest = 0, kPing = 1, kResponse = 2, kFault = 3, kWorking = 4, kNoCall = 5, kRpcReject = 6, kAck = 7, kFack = 9 };
constexpr uint8_t kLastFrag = 2, kFrag = 4, kNoFack = 8, kIdempotent = 0x20;

struct Rpc {
  uint8_t ptype = kRequest, flags = 0, flags2 = 0;
  bool little = false;
  uint16_t serial = 0;
  Uuid object{}, interface{}, activity{};
  uint32_t boot = 0, version = 1, seq = 0;
  uint16_t op = 0, ihint = 0xffff, ahint = 0xffff, frag = 0;
  Bytes body;
};
bool parse_rpc(const uint8_t* p, size_t n, Rpc& r);
Bytes make_rpc(const Rpc& r);
// Splits a long call into datagrams that fit an Ethernet frame.
std::vector<Bytes> make_rpc_fragments(const Rpc& r);

// Joins the fragments of one call at a time. feed() returns true when `whole` is complete; `fack`
// gets an acknowledgement to send when the sender asked for one.
class Reassembly {
 public:
  bool feed(const Rpc& part, Rpc& whole, Bytes& fack);

 private:
  Rpc head_;
  uint16_t next_ = 0;
};

// The array wrapper around the blocks of a call.
Bytes request_body(const Bytes& blocks, bool little, uint32_t max = 0);
bool parse_request_body(const Rpc& r, Bytes& blocks, uint32_t& max);
Bytes response_body(uint32_t status, const Bytes& blocks, uint32_t max, bool little);
bool parse_response_body(const Rpc& r, uint32_t& status, Bytes& blocks);

std::string status_text(uint32_t pnio_status);

// ---------- blocks ----------

void begin_block(Writer& w, uint16_t type, uint8_t minor = 0);
void end_block(Writer& w, size_t start);  // fills in the length
struct Block {
  uint16_t type = 0;
  uint8_t minor = 0;
  Reader body;
};
bool next_block(Reader& r, Block& b);

struct IoObject {
  uint16_t slot, subslot, offset;
};
struct Iocr {
  uint16_t type = 1;           // 1 input (device to controller), 2 output
  uint16_t reference = 1;
  uint32_t properties = 2;
  uint16_t data_length = 40, frame_id = 0x8000, send_clock = 32, reduction = 8, phase = 1, sequence = 0;
  uint32_t send_offset = 0xffffffff;
  uint16_t watchdog = 3, hold = 3, tag = 0xc000;
  std::vector<IoObject> data, iocs;
  double cycle_us() const { return kTickUs * send_clock * reduction; }
};
struct ExpectedSub {
  uint16_t slot, subslot;
  uint32_t module, submodule;
  uint16_t in = 0, out = 0;
};
struct Connect {
  uint16_t ar_type = 1;
  Uuid ar{};
  uint16_t session = 1;
  Mac initiator{};
  Uuid initiator_object{};
  uint32_t properties = 0x40000011;  // bit 30: advanced start-up
  uint16_t activity_timeout = 200;
  std::string name;
  std::vector<Iocr> iocrs;
  std::vector<ExpectedSub> expected;
  uint16_t rta_timeout = 1, rta_retries = 3, alarm_ref = 0, max_alarm = 256;
};
// A supervisor that only reads and writes records.
inline bool access_only(const Connect& c) { return c.ar_type == 6 && c.properties & 0x100; }
Bytes make_connect(const Connect& c);
// 0, or the PNIO status to refuse with.
uint32_t parse_connect(const Bytes& blocks, Connect& c);

constexpr uint32_t reject(unsigned block, unsigned field) { return 0xDB810000u | block << 8 | field; }

struct Control {  // PrmEnd, ApplicationReady, Release
  uint16_t type = 0;
  Uuid ar{};
  uint16_t session = 0, command = 0;
};
Bytes make_control(const Control& c);
bool parse_control(const Bytes& blocks, Control& c);

struct Record {  // header of a record read or write
  uint16_t sequence = 0;
  Uuid ar{};
  uint32_t api = 0;
  uint16_t slot = 0, subslot = 0, index = 0;
  uint32_t length = 0;
};
void put_record(Writer& w, uint16_t type, const Record& r, uint32_t status = 0);
bool get_record(Block& b, Record& r);

// ---------- alarms ----------

struct Alarm {
  uint16_t dst_ref = 0, src_ref = 0;
  uint8_t type = 0;  // 1 data, 2 nack, 3 ack, 4 error
  uint16_t send_seq = 0, ack_seq = 0;
  Bytes data;
};
bool parse_alarm(const Bytes& body, Alarm& a);
Bytes make_alarm(const Alarm& a);
const char* alarm_name(uint16_t type);

}  // namespace fieldrack::profinet
