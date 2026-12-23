// Datagram transport. The game only sees this interface, so tests can link two games in memory.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace zk {

constexpr uint16_t kPort = 41010;

struct Peer {
  uint32_t ip = 0;  // network byte order; 0 = nobody
  uint16_t port = 0;
};

class Transport {
 public:
  virtual ~Transport() = default;
  virtual bool open(std::string& error) = 0;
  virtual void close() = 0;
  virtual void send(const Peer& to, const void* data, size_t len) = 0;
  virtual void broadcast(const void* data, size_t len) = 0;
  // Returns the datagram size, or -1 when nothing is waiting.
  virtual int receive(Peer& from, void* data, size_t cap) = 0;
};

class UdpTransport : public Transport {
 public:
  ~UdpTransport() override { close(); }
  bool open(std::string& error) override;
  void close() override;
  void send(const Peer& to, const void* data, size_t len) override;
  void broadcast(const void* data, size_t len) override;
  int receive(Peer& from, void* data, size_t cap) override;

 private:
  int fd_ = -1;
};

struct NetStatus {
  bool connected = false;
  std::string link;  // the Wi-Fi name, or the interface name for a wired link
  std::string ip;
};

NetStatus net_status();

}  // namespace zk
