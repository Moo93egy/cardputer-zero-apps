// A small FTP server (RFC 959, 2428, 3659) for one folder.
#pragma once

#include <map>
#include <string>

#include "box/files.h"
#include "net/env.h"
#include "net/loop.h"

namespace sitebox {

class Ftp {
 public:
  Ftp(net::Loop& loop, const net::Env& env, Files& files, Transfers& transfers) : loop_(loop), env_(env), files_(files), transfers_(transfers) {}
  ~Ftp() { stop(); }
  bool start(const std::string& iface, std::string& error);
  void stop();
  void configure(Store store, const std::string& user, const std::string& password) { store_ = store, user_ = user, password_ = password; }
  void tick();

 private:
  enum class Work { None, Send, Receive, Text };  // on the data connection
  struct Session {
    uint64_t control = 0, listener = 0, data = 0;
    uint32_t ip = 0, local = 0;
    std::string in, out, cwd, user, rename_from;
    bool signed_in = false, closing = false, text = false;
    int bad = 0;
    int64_t used = 0;
    uint32_t active_ip = 0;    // PORT
    uint16_t active_port = 0;
    uint64_t rest = 0;
    Work work = Work::None;
    bool connecting = false;
    int file = -1;
    std::string path, part, buffer;
    bool eof = false, cr = false;
    uint64_t transfer = 0, bytes = 0;
  };
  void on_accept();
  void on_control(uint64_t id, uint32_t events);
  void on_data(uint64_t id, uint32_t events);
  void command(uint64_t id, const std::string& line);
  void say(uint64_t id, const std::string& text);
  void flush(uint64_t id);
  void open_passive(uint64_t id, bool extended);
  void begin(uint64_t id, Work work);       // sends 150 and connects
  void attach(uint64_t id, int fd);         // the data connection is there
  void finish(uint64_t id, const std::string& error);
  void close_data(Session& s);
  void drop(uint64_t id);
  std::string line_of(const Files::Item& i, bool facts) const;

  net::Loop& loop_;
  const net::Env& env_;
  Files& files_;
  Transfers& transfers_;
  std::string iface_;
  uint64_t io_ = 0;
  uint64_t next_ = 1;
  Store store_ = Store::No;
  std::string user_, password_;
  std::map<uint64_t, Session> sessions_;
};

}  // namespace sitebox
