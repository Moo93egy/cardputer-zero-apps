// DNS messages (RFC 1035, 2181, 6891): names, records, reading and writing packets.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zonekeeper::dns {

// A name in wire form without compression: length byte, label, ..., 0. It can hold any byte, so nothing a
// packet contains can be mistaken for a separator. The root is "\0".
using Name = std::string;

enum Type : uint16_t {
  kA = 1, kNS = 2, kCNAME = 5, kSOA = 6, kPTR = 12, kMX = 15, kTXT = 16, kAAAA = 28, kSRV = 33, kDNAME = 39, kOPT = 41,
  kSVCB = 64, kHTTPS = 65, kIXFR = 251, kAXFR = 252, kANY = 255, kCAA = 257
};
enum Rcode : uint8_t { kNoError = 0, kFormErr = 1, kServFail = 2, kNxDomain = 3, kNotImp = 4, kRefused = 5 };
constexpr uint16_t kIN = 1;

std::string lower(const std::string& s);  // ASCII only; safe on wire names (lengths are at most 63)
// "nas.home.arpa" or "nas.home.arpa." -> wire form. False for empty labels, labels over 63 or names over 255 bytes.
bool name_from_text(const std::string& text, Name& out);
std::string name_to_text(const Name& n);  // without the last dot; the root is "."
int label_count(const Name& n);
Name parent(const Name& n);               // the root's parent is the root
bool is_under(const Name& n, const Name& zone);  // equal or below; both lower case
Name reverse_name(uint32_t ip);           // "4.3.2.1.in-addr.arpa"
bool ip_from_reverse(const Name& n, uint32_t& ip);  // only for full addresses

std::string type_name(uint16_t t);
uint16_t type_from_name(const std::string& s);  // 0: unknown

bool ip_from_text(const std::string& s, uint32_t& ip);  // host byte order
std::string ip_to_text(uint32_t ip);
bool is_private(uint32_t ip);

struct Record {
  Name name;
  uint16_t type = 0;
  uint16_t cls = kIN;
  uint32_t ttl = 0;
  std::string data;  // names inside are not compressed
};
std::string record_text(const Record& r);  // the value as people write it

struct Message {
  uint16_t id = 0;
  bool qr = false, aa = false, tc = false, rd = false, ra = false, ad = false, cd = false;
  uint8_t opcode = 0;
  uint16_t rcode = 0;  // with the EDNS part
  bool has_question = false;
  Name qname;
  uint16_t qtype = 0, qclass = kIN;
  std::vector<Record> answers, authority, additional;  // OPT is not in the list
  bool edns = false, dnssec_ok = false;
  uint8_t edns_version = 0;
  uint16_t udp_size = 512;
};

// Reads a packet. `questions`: number of questions it announced. False when the packet is damaged.
bool parse(const uint8_t* p, size_t n, Message& m, int* questions = nullptr);
// Writes a packet. When it would be longer than `limit`, the records are left out and TC is set.
std::string build(const Message& m, size_t limit);

void put16(std::string& s, uint16_t v);
void put32(std::string& s, uint32_t v);

}  // namespace zonekeeper::dns
