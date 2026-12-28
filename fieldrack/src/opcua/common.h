#pragma once

#include <open62541/client.h>
#include <open62541/server.h>

#include <string>

#include "sim/profile.h"

// What the OPC UA server and client share around open62541.
namespace fieldrack::opcua {

inline UA_String view(const std::string& s) {
  UA_String u;
  u.length = s.size();
  u.data = reinterpret_cast<UA_Byte*>(const_cast<char*>(s.data()));
  return u;
}
inline std::string text(const UA_String& s) { return s.length ? std::string(reinterpret_cast<const char*>(s.data), s.length) : std::string(); }

const UA_Logger* logger();              // warnings and errors into FieldRack's log
std::string status_text(UA_StatusCode c);  // "Wrong user name or password", or the standard's name

extern const char* const kAppUri;
// FieldRack's own certificate and key, made once and kept in ~/FieldRack/opcua. "" or the error.
std::string own_certificate(UA_ByteString& certificate, UA_ByteString& key);

const UA_DataType* data_type(sim::Type t);
// Rounds and clamps the value into `type` (any number type or Boolean). False: another kind of type.
bool to_variant(const UA_DataType* type, double v, UA_Variant& out);
// A number or a truth value. Anything else gives false and a short text of it.
bool from_variant(const UA_Variant& v, double& out, std::string& other);
// The signal type that fits a UA type best. False: not a number.
bool signal_type(const UA_DataType* type, sim::Type& out);

}  // namespace fieldrack::opcua
