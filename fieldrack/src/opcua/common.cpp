#include "opcua/common.h"

#include <open62541/plugin/create_certificate.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/files.h"
#include "core/log.h"

namespace fieldrack::opcua {

const char* const kAppUri = "urn:fieldrack:simulator";

const UA_Logger* logger() {
  static const UA_Logger l = {[](void*, UA_LogLevel level, UA_LogCategory, const char* msg, va_list args) {
                                if (level < UA_LOGLEVEL_ERROR) return;
                                UA_String s = UA_STRING_NULL;
                                if (UA_String_vformat(&s, msg, args) == UA_STATUSCODE_GOOD) log::info("OPC UA: %s", text(s).c_str());
                                UA_String_clear(&s);
                              },
                              nullptr, nullptr};
  return &l;
}

std::string status_text(UA_StatusCode c) {
  switch (c) {
    case UA_STATUSCODE_BADIDENTITYTOKENREJECTED:
    case UA_STATUSCODE_BADUSERACCESSDENIED: return "Not allowed for this user";
    case UA_STATUSCODE_BADIDENTITYTOKENINVALID: return "The server wants a user name and password";
    case UA_STATUSCODE_BADTIMEOUT:
    case UA_STATUSCODE_BADCONNECTIONREJECTED:
    case UA_STATUSCODE_BADCONNECTIONCLOSED:
    case UA_STATUSCODE_BADNOTCONNECTED:
    case UA_STATUSCODE_BADSECURECHANNELCLOSED:
    case UA_STATUSCODE_BADDISCONNECT: return "The server doesn't answer";
    case UA_STATUSCODE_BADSECURITYCHECKSFAILED:
    case UA_STATUSCODE_BADCERTIFICATEUNTRUSTED: return "The server doesn't trust FieldRack's certificate yet";
    case UA_STATUSCODE_BADSECURITYPOLICYREJECTED:
    case UA_STATUSCODE_BADSECURITYMODEREJECTED:
    case UA_STATUSCODE_BADNOMATCH: return "The server doesn't offer this kind of connection: change \"Encryption\"";
    case UA_STATUSCODE_BADNODEIDUNKNOWN: return "The server has no such node";
    case UA_STATUSCODE_BADNOTWRITABLE: return "The server doesn't let this value be written";
    case UA_STATUSCODE_BADTYPEMISMATCH: return "The server expects another data type";
    default: return UA_StatusCode_name(c);
  }
}

std::string own_certificate(UA_ByteString& certificate, UA_ByteString& key) {
  const std::string dir = home_dir() + "/FieldRack/opcua", cert_path = dir + "/fieldrack-cert.der", key_path = dir + "/fieldrack-key.der";
  std::string c, k;
  if (!read_file(cert_path, c) || !read_file(key_path, k) || c.empty() || k.empty()) {
    char host[256] = "fieldrack";
    gethostname(host, sizeof host - 1);
    const std::string dns = std::string("DNS:") + host, uri = std::string("URI:") + kAppUri;
    const UA_String subject[] = {UA_STRING_STATIC("O=FieldRack"), UA_STRING_STATIC("CN=FieldRack simulator")};
    const UA_String names[] = {view(dns), view(uri)};
    UA_KeyValueMap* params = UA_KeyValueMap_new();
    UA_UInt16 days = 3650, bits = 2048;
    UA_KeyValueMap_setScalar(params, UA_QUALIFIEDNAME(0, const_cast<char*>("expires-in-days")), &days, &UA_TYPES[UA_TYPES_UINT16]);
    UA_KeyValueMap_setScalar(params, UA_QUALIFIEDNAME(0, const_cast<char*>("key-size-bits")), &bits, &UA_TYPES[UA_TYPES_UINT16]);
    UA_ByteString nk = UA_BYTESTRING_NULL, nc = UA_BYTESTRING_NULL;
    const UA_StatusCode s = UA_CreateCertificate(logger(), subject, 2, names, 2, UA_CERTIFICATEFORMAT_DER, params, &nk, &nc);
    UA_KeyValueMap_delete(params);
    c = text(nc), k = text(nk);
    UA_ByteString_clear(&nc);
    UA_ByteString_clear(&nk);
    if (s != UA_STATUSCODE_GOOD) return std::string("The certificate could not be made: ") + UA_StatusCode_name(s);
    if (std::string e = write_file(key_path, k, true); !e.empty()) return e;
    if (std::string e = write_file(cert_path, c); !e.empty()) return e;
  }
  const UA_String cv = view(c), kv = view(k);
  UA_ByteString_copy(&cv, &certificate);
  UA_ByteString_copy(&kv, &key);
  return "";
}

const UA_DataType* data_type(sim::Type t) {
  static const int i[] = {UA_TYPES_BOOLEAN, UA_TYPES_BYTE, UA_TYPES_SBYTE, UA_TYPES_UINT16, UA_TYPES_INT16, UA_TYPES_UINT32, UA_TYPES_INT32, UA_TYPES_FLOAT, UA_TYPES_DOUBLE};
  return &UA_TYPES[i[static_cast<int>(t)]];
}

namespace {

template <typename T>
bool put(const UA_DataType* type, double v, UA_Variant& out) {
  T x{};
  if constexpr (std::is_floating_point_v<T>) {
    x = static_cast<T>(v);
  } else {
    // The limits of the 64 bit types aren't exact as a double, so compare before converting.
    const double r = std::isnan(v) ? 0 : std::round(v);
    if (r <= static_cast<double>(std::numeric_limits<T>::min())) x = std::numeric_limits<T>::min();
    else if (r >= static_cast<double>(std::numeric_limits<T>::max())) x = std::numeric_limits<T>::max();
    else x = static_cast<T>(r);
  }
  return UA_Variant_setScalarCopy(&out, &x, type) == UA_STATUSCODE_GOOD;
}

}  // namespace

bool to_variant(const UA_DataType* type, double v, UA_Variant& out) {
  if (!type) return false;
  switch (type->typeKind) {
    case UA_DATATYPEKIND_BOOLEAN: {
      const UA_Boolean b = v != 0;
      return UA_Variant_setScalarCopy(&out, &b, type) == UA_STATUSCODE_GOOD;
    }
    case UA_DATATYPEKIND_BYTE: return put<UA_Byte>(type, v, out);
    case UA_DATATYPEKIND_SBYTE: return put<UA_SByte>(type, v, out);
    case UA_DATATYPEKIND_UINT16: return put<UA_UInt16>(type, v, out);
    case UA_DATATYPEKIND_INT16: return put<UA_Int16>(type, v, out);
    case UA_DATATYPEKIND_UINT32: return put<UA_UInt32>(type, v, out);
    case UA_DATATYPEKIND_INT32: return put<UA_Int32>(type, v, out);
    case UA_DATATYPEKIND_UINT64: return put<UA_UInt64>(type, v, out);
    case UA_DATATYPEKIND_INT64: return put<UA_Int64>(type, v, out);
    case UA_DATATYPEKIND_FLOAT: return put<UA_Float>(type, v, out);
    case UA_DATATYPEKIND_DOUBLE: return put<UA_Double>(type, v, out);
    default: return false;
  }
}

bool from_variant(const UA_Variant& v, double& out, std::string& other) {
  if (!v.type) return other = "empty", false;
  if (!UA_Variant_isScalar(&v)) return other = std::string(v.type->typeName) + "[" + std::to_string(v.arrayLength) + "]", false;
  switch (v.type->typeKind) {
    case UA_DATATYPEKIND_BOOLEAN: return out = *static_cast<UA_Boolean*>(v.data), true;
    case UA_DATATYPEKIND_BYTE: return out = *static_cast<UA_Byte*>(v.data), true;
    case UA_DATATYPEKIND_SBYTE: return out = *static_cast<UA_SByte*>(v.data), true;
    case UA_DATATYPEKIND_UINT16: return out = *static_cast<UA_UInt16*>(v.data), true;
    case UA_DATATYPEKIND_INT16: return out = *static_cast<UA_Int16*>(v.data), true;
    case UA_DATATYPEKIND_ENUM:
    case UA_DATATYPEKIND_INT32: return out = *static_cast<UA_Int32*>(v.data), true;
    case UA_DATATYPEKIND_UINT32: return out = *static_cast<UA_UInt32*>(v.data), true;
    case UA_DATATYPEKIND_INT64: return out = static_cast<double>(*static_cast<UA_Int64*>(v.data)), true;
    case UA_DATATYPEKIND_UINT64: return out = static_cast<double>(*static_cast<UA_UInt64*>(v.data)), true;
    case UA_DATATYPEKIND_FLOAT: return out = *static_cast<UA_Float*>(v.data), true;
    case UA_DATATYPEKIND_DOUBLE: return out = *static_cast<UA_Double*>(v.data), true;
    default: break;
  }
  UA_String s = UA_STRING_NULL;
  if (v.type->typeKind == UA_DATATYPEKIND_STRING) other = text(*static_cast<UA_String*>(v.data));
  else if (v.type->typeKind == UA_DATATYPEKIND_LOCALIZEDTEXT) other = text(static_cast<UA_LocalizedText*>(v.data)->text);
  else if (UA_print(v.data, v.type, &s) == UA_STATUSCODE_GOOD) other = text(s);
  else other = v.type->typeName;
  UA_String_clear(&s);
  // One short line: it has to fit in a table on a small screen.
  std::replace_if(other.begin(), other.end(), [](char c) { return static_cast<unsigned char>(c) < 32; }, ' ');
  if (other.size() > 60) {
    size_t n = 57;
    while (n > 0 && (static_cast<unsigned char>(other[n]) & 0xC0) == 0x80) --n;
    other = other.substr(0, n) + "...";
  }
  if (other.empty()) other = "\"\"";
  return false;
}

bool signal_type(const UA_DataType* type, sim::Type& out) {
  if (!type) return false;
  for (int i = 0; i < sim::kTypes; ++i)
    if (data_type(static_cast<sim::Type>(i))->typeKind == type->typeKind) return out = static_cast<sim::Type>(i), true;
  if (type->typeKind == UA_DATATYPEKIND_ENUM) return out = sim::Type::I32, true;
  if (type->typeKind == UA_DATATYPEKIND_INT64 || type->typeKind == UA_DATATYPEKIND_UINT64) return out = sim::Type::F64, true;
  return false;
}

}  // namespace fieldrack::opcua
