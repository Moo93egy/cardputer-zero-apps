// Small helpers for IPv4 addresses (host byte order) and big-endian numbers in packets.
#pragma once

#include <cstdint>
#include <string>

namespace zerorouter::net {

std::string lower(const std::string& s);
bool ip_from_text(const std::string& s, uint32_t& ip);
std::string ip_to_text(uint32_t ip);
// "192.168.50.1/24"; without a mask it is 24.
bool address_from_text(const std::string& s, uint32_t& ip, int& prefix);
// A private address (RFC 1918) of one machine, not of the network or of everybody.
bool good_fixed_address(uint32_t ip, int prefix);
inline uint32_t mask_of(int prefix) { return prefix <= 0 ? 0 : 0xFFFFFFFFu << (32 - prefix); }
// "02:00:5e:00:20:01", lower case; also reads 02-00-5E..., 0200.5e00.2001 and 02005e002001. "": not one.
std::string mac_from_text(const std::string& s);
std::string mac_to_text(const uint8_t* mac);
bool mac_to_bytes(const std::string& text, uint8_t* mac);

inline uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
inline uint32_t get32(const uint8_t* p) { return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3]; }
inline void put16(std::string& s, uint32_t v) { s += static_cast<char>(v >> 8), s += static_cast<char>(v); }
inline void put32(std::string& s, uint32_t v) { put16(s, v >> 16), put16(s, v); }

}  // namespace zerorouter::net
