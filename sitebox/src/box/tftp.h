// TFTP (RFC 1350) with the options blksize, timeout and tsize (RFC 2347 to 2349).
#pragma once

#include <map>
#include <memory>
#include <string>

#include "box/files.h"
#include "net/env.h"
#include "net/loop.h"
#include "net/sock.h"

namespace sitebox {

class Tftp {
 public:
  Tftp(net::Loop& loop, const net::Env& env, Files& files, Transfers& transfers) : loop_(loop), env_(env), files_(files), transfers_(transfers) {}
  ~Tftp() { stop(); }
  bool start(const std::string& iface, std::string& error);
  void stop();
  void configure(Store store) { store_ = store; }
  void tick();
  bool busy() const { return !sessions_.empty(); }

 private:
  struct Session {
    uint64_t io = 0, transfer = 0;
    int file = -1;
    bool writes = false, text = false, over = false;  // the device writes; netascii; the last block is through
    std::string path, part;
    uint32_t ip = 0;
    uint16_t port = 0;
    size_t block_size = 512;
    uint16_t block = 0;      // last one sent (reading) or received (writing)
    uint64_t bytes = 0;
    std::string packet;      // the last one sent, to send again
    std::string buffer;      // text: read ahead
    bool last_sent = false, eof = false, cr = false;
    int64_t due = 0;
    int64_t timeout = 1000;
    int tries = 0;
  };
  void on_request();
  void on_packet(uint64_t key);
  void next_block(Session& s);
  bool read_block(Session& s, std::string& out);
  bool write_block(Session& s, const std::string& data, std::string& error);
  void transmit(Session& s, std::string packet);
  void fail(uint64_t key, int code, const std::string& error, bool tell);
  void close_session(uint64_t key);

  net::Loop& loop_;
  const net::Env& env_;
  Files& files_;
  Transfers& transfers_;
  std::string iface_;
  uint64_t io_ = 0;
  Store store_ = Store::No;
  std::map<uint64_t, Session> sessions_;  // by address and port of the device
};

}  // namespace sitebox
