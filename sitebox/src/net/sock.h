// Sockets that hear and speak on one network port only.
#pragma once

#include <cstdint>
#include <string>

namespace sitebox::net {

struct Packet {
  std::string data;
  uint32_t from = 0;
  uint16_t from_port = 0;
  uint32_t local = 0;  // our address to answer from
};

// -1: failed, `error` says why. local 0: every address of the port. port 0: any free one.
int open_udp(const std::string& iface, uint32_t local, uint16_t port, std::string& error);
int open_tcp_listener(const std::string& iface, uint32_t local, uint16_t port, std::string& error);
bool receive(int fd, Packet& p);  // false: nothing more
bool send_to(int fd, const std::string& data, uint32_t to, uint16_t port, uint32_t from);  // from 0: the system chooses

}  // namespace sitebox::net
