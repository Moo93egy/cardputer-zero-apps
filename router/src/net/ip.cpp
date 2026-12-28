#include "net/ip.h"

#include <arpa/inet.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace zerorouter::net {

std::string lower(const std::string& s) {
  std::string r = s;
  for (char& c : r) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
  return r;
}

bool ip_from_text(const std::string& s, uint32_t& ip) {
  in_addr a{};
  if (inet_pton(AF_INET, s.c_str(), &a) != 1) return false;
  ip = ntohl(a.s_addr);
  return true;
}

std::string ip_to_text(uint32_t ip) {
  char b[20];
  std::snprintf(b, sizeof(b), "%u.%u.%u.%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
  return b;
}

bool address_from_text(const std::string& s, uint32_t& ip, int& prefix) {
  const size_t slash = s.find('/');
  prefix = 24;
  if (slash != std::string::npos) {
    const std::string p = s.substr(slash + 1);
    if (p.empty() || p.size() > 2 || p.find_first_not_of("0123456789") != std::string::npos) return false;
    prefix = std::atoi(p.c_str());
  }
  return prefix <= 32 && ip_from_text(s.substr(0, slash), ip);
}

bool good_fixed_address(uint32_t ip, int prefix) {
  const int own = ip >> 24 == 10 ? 8 : ip >> 20 == 0xAC1 ? 12 : ip >> 16 == 0xC0A8 ? 16 : 99;  // RFC 1918
  if (prefix < own || prefix > 30) return false;
  const uint32_t machine = ip & ~mask_of(prefix);
  return machine != 0 && machine != ~mask_of(prefix);
}

std::string mac_to_text(const uint8_t* m) {
  char b[20];
  std::snprintf(b, sizeof(b), "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
  return b;
}

std::string mac_from_text(const std::string& s) {
  std::string hex;
  for (const char c : s) {
    if (std::isxdigit(static_cast<unsigned char>(c))) hex += c;
    else if (c != ':' && c != '-' && c != '.' && c != ' ') return "";
  }
  if (hex.size() != 12) return "";
  std::string out;
  for (size_t i = 0; i < 12; i += 2) out += (i ? ":" : "") + hex.substr(i, 2);
  out = lower(out);
  // A device's own address has the lowest bit of the first byte clear; all zeros is nobody.
  if (std::strtoul(hex.substr(0, 2).c_str(), nullptr, 16) & 1 || out == "00:00:00:00:00:00") return "";
  return out;
}

bool mac_to_bytes(const std::string& text, uint8_t* mac) {
  unsigned v[6];
  if (std::sscanf(text.c_str(), "%x:%x:%x:%x:%x:%x", v, v + 1, v + 2, v + 3, v + 4, v + 5) != 6) return false;
  for (int i = 0; i < 6; ++i) mac[i] = static_cast<uint8_t>(v[i]);
  return true;
}

}  // namespace zerorouter::net
