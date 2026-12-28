#pragma once

#include <string>
#include <vector>

#include "dcom/orpc.h"
#include "sim/profile.h"

// What the OPC DA and AE sides share: the interfaces' numbers, values, and COM's lists.
namespace fieldrack::opcda {

namespace iid {
extern const dcom::Guid kServer, kBrowse, kGroupState, kSyncIo, kItemMgt, kItemAttributes, kDataCallback, kAsyncIo2, kProperties, kCommon, kShutdown, kServerList,
    kServerList2, kPointContainer, kPoint, kEnumString, kEnumGuid, kOpcEnumGuid, kEventServer, kSubscription, kAreaBrowser, kEventSink;
}
extern const dcom::Guid kOpcEnum, kCategoryDa1, kCategoryDa2, kCategoryDa3, kCategoryAe;

constexpr uint32_t kInvalidHandle = 0xC0040001, kBadType = 0xC0040004, kBadRights = 0xC0040006, kUnknownItem = 0xC0040007, kInvalidItem = 0xC0040008,
                   kInvalidFilter = 0xC0040009, kRange = 0xC004000B, kDuplicateName = 0xC004000C, kUnsupportedRate = 0x0004000D, kInvalidProperty = 0xC0040203,
                   kNoConnection = 0x80040200, kAdviseLimit = 0x80040201, kCannotConnect = 0x80040202;
std::string error_text(uint32_t hr);
std::string quality_text(uint16_t q);

// Types of a VARIANT.
enum : uint16_t { kEmpty = 0, kNull = 1, kI2 = 2, kI4 = 3, kR4 = 4, kR8 = 5, kCurrency = 6, kDate = 7, kBstr = 8, kError = 10, kBool = 11, kI1 = 16, kUi1 = 17, kUi2 = 18, kUi4 = 19, kI8 = 20, kUi8 = 21, kInt = 22, kUint = 23, kArray = 0x2000 };

struct Variant {
  uint16_t type = kEmpty;
  double v = 0;          // numbers and truth values
  std::string text;      // everything else, readable
  bool number() const;
};
uint16_t variant_type(sim::Type t);
bool signal_type(uint16_t type, sim::Type& out);
std::string text_of(const Variant& v);  // also of numbers
Variant from_text(const std::string& s);
// Rounds and clamps a number into a type. False: it can't become that.
bool convert(double v, uint16_t type, Variant& out);

// A VARIANT stands as a pointer in its structure; its body follows later.
void write_body(dcom::NdrWriter& w, const Variant& v);
Variant read_body(dcom::NdrReader& r);
void write_variants(dcom::NdrWriter& w, const std::vector<Variant>& v);  // a whole array

uint64_t file_time_now();
void write_time(dcom::NdrWriter& w, uint64_t t);
uint64_t read_time(dcom::NdrReader& r);
std::string time_text(uint64_t file_time);  // "2026-12-26 18:20:05.120", local time

// An [out] array: the pointer, the size and 32-bit numbers.
void write_list(dcom::NdrWriter& w, const std::vector<uint32_t>& v);
std::vector<uint32_t> read_list(dcom::NdrReader& r);  // [in] or after its pointer: size and numbers

// The lists that browsing hands out.
std::shared_ptr<dcom::Object> make_enum(std::vector<std::string> strings);
std::shared_ptr<dcom::Object> make_enum(std::vector<dcom::Guid> guids);
bool read_strings(dcom::Remote& c, const dcom::Ref& list, std::vector<std::string>& out, size_t most);
bool read_guids(dcom::Remote& c, const dcom::Ref& list, std::vector<dcom::Guid>& out);

dcom::Account account(const sim::Profile& p);  // "DOMAIN\user" is taken apart
// The computer's address in the settings. False: it isn't one.
bool host(const sim::Profile& p, uint32_t& ip);

// Interface pointers in the results of a call.
void write_pointer(dcom::NdrWriter& w, const Bytes& objref);  // empty: no pointer
bool read_pointer(dcom::NdrReader& r, dcom::Ref& out);

}  // namespace fieldrack::opcda
