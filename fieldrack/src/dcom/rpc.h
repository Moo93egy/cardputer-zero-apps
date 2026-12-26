#pragma once

#include <atomic>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "dcom/ndr.h"
#include "dcom/ntlm.h"

// DCE/RPC over TCP: the calls that carry DCOM. Every message is signed, and encrypted when asked.
namespace fieldrack::dcom {

enum class Level : uint8_t { None = 1, Integrity = 5, Privacy = 6 };

constexpr uint32_t kAccessDenied = 5, kUnknownInterface = 0x1c010003, kBadOpnum = 0x1c010002, kBadStub = 1783 /* RPC_X_BAD_STUB_DATA */;

struct Reply {
  std::string error;    // "" or why there is no answer
  uint32_t fault = 0;   // the other side's reason, when it gave one
  Bytes stub;
  size_t from = 0;      // where the results start
  NdrReader read() && = delete;  // it reads from this answer, so keep the answer
  NdrReader read() const& {
    NdrReader r(stub);
    r.skip(from);
    return r;
  }
};

// The calling side. One call at a time; may be used from any thread.
class RpcClient {
 public:
  ~RpcClient();
  // Connects and signs in, for the interface `iid`.
  std::string connect(uint32_t ip, int port, const Account& a, Level level, const Guid& iid, int timeout_ms);
  Reply call(const Guid& iid, const Guid* object, uint16_t opnum, const Bytes& stub);
  bool connected() const { return fd_ >= 0; }
  void close();
  // Makes a call that hangs end at once, from another thread.
  void cancel();
  uint32_t local() const;  // our own address on this connection

 private:
  std::string bind(const Guid& iid, bool first);
  bool send(const Bytes& b);
  bool receive(Bytes& pdu);

  std::mutex m_;
  std::atomic<int> fd_{-1};
  int timeout_ms_ = 5000;
  uint32_t call_ = 0;
  Level level_ = Level::Integrity;
  Account account_;
  std::unique_ptr<NtlmClient> ntlm_;
  size_t max_send_ = 4280;
  std::map<Guid, uint16_t> contexts_;
};

struct Call {
  Guid iid, object;
  uint16_t opnum = 0;
  uint32_t peer = 0;   // who asks, host byte order
  uint32_t local = 0;  // the address it asked
  Level level = Level::None;  // how this message was protected
  bool signed_in = false;     // the connection's password was right
};

// The answering side: one thread per connection.
class RpcServer {
 public:
  struct Handler {
    std::function<bool(const Guid& iid)> knows;
    // Fills `out`, or gives the fault code.
    std::function<uint32_t(const Call& c, NdrReader& in, NdrWriter& out)> call;
    std::function<void(const std::string&)> log;
  };
  ~RpcServer() { stop(); }

  // From this address also people we don't know, as long as they don't need signed messages.
  uint32_t trusted = 0;
  std::string start(uint32_t ip, int port, const Account& a, Handler h);
  void stop();
  size_t connections() const;

 private:
  struct Link {
    std::thread thread;
    std::atomic<int> fd{-1};
    std::atomic<bool> done{false};
  };
  void accept_loop();
  void serve(Link& l, uint32_t peer, uint32_t local);

  Account account_;
  Handler handler_;
  int port_ = 0;
  std::atomic<int> fd_{-1};
  std::thread thread_;
  mutable std::mutex m_;
  std::list<Link> links_;
};

}  // namespace fieldrack::dcom
