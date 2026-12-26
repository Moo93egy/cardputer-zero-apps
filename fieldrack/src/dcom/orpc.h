#pragma once

#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "dcom/rpc.h"

// COM objects over the network (DCOM), on top of the RPC calls: starting an object on another
// computer, calling it, and offering objects of our own.
namespace fieldrack::dcom {

constexpr uint32_t kOk = 0, kFalse = 1, kNoInterface = 0x80004002, kFail = 0x80004005, kInvalidArg = 0x80070057, kNotImplemented = 0x80004001,
                   kUnexpected = 0x8000ffff, kClassNotRegistered = 0x80040154, kPointer = 0x80004003;
inline bool failed(uint32_t hr) { return hr & 0x80000000; }
std::string hresult_text(uint32_t hr);  // the DCOM ones in words, others as a number

extern const Guid kIUnknown;

// Where an interface lives: what COM passes around in place of a pointer.
struct Binding {
  std::string host;
  int port = 0;  // 0: not told
};
struct Ref {
  Guid iid, ipid;
  uint64_t oxid = 0, oid = 0;
  std::vector<Binding> at;
  explicit operator bool() const { return !ipid.empty(); }
};

// An interface pointer in a call: the pointer, and what it points to.
void write_interface(NdrWriter& w, const Bytes& objref);
Bytes read_interface(NdrReader& r);  // after the pointer
bool read_objref(const Bytes& b, Ref& out);

// An object of ours that others can call.
class Object {
 public:
  virtual ~Object() = default;
  virtual bool has(const Guid& iid) const = 0;
  // Reads the arguments and writes the results, the HRESULT last. Gives a fault code, or 0.
  virtual uint32_t call(const Guid& iid, uint16_t opnum, const Call& c, NdrReader& in, NdrWriter& out) = 0;
};

// The place our objects live in: the DCOM services on port 135, and the objects on a port of their own.
class Exporter {
 public:
  using Factory = std::function<std::shared_ptr<Object>(const Call& c)>;
  explicit Exporter(const Account& a) : account_(a) {}
  ~Exporter() { stop(); }
  std::map<Guid, Factory> classes;
  std::function<void(const std::string&)> log;
  // Only calls from this address, but also unsigned ones: for events from a server we signed in to.
  uint32_t only_from = 0;

  std::string start(uint32_t ip);  // 0: every address. "" or the error
  void stop();
  // Gives an interface of `o` to the other side, which reached us at `local`.
  Bytes give(const std::shared_ptr<Object>& o, const Guid& iid, uint32_t local);
  void forget(const Object* o);
  // Drops what nobody asked about for ten minutes: the other computer is gone. Call now and then.
  void clean();
  size_t objects() const;

 private:
  struct Entry {
    std::shared_ptr<Object> object;
    uint64_t oid = 0;
    int64_t used = 0;
    std::map<Guid, std::pair<Guid, uint32_t>> interfaces;  // IPID: which one, how often given away
  };
  bool allowed(const Call& c) const;
  uint32_t resolver(const Call& c, NdrReader& in, NdrWriter& out);
  uint32_t activate(const Call& c, NdrReader& in, NdrWriter& out);
  uint32_t activate_old(const Call& c, NdrReader& in, NdrWriter& out);
  uint32_t object_call(const Call& c, NdrReader& in, NdrWriter& out);
  uint32_t rem_unknown(const Call& c, NdrReader& in, NdrWriter& out);
  std::vector<Bytes> create(const Call& c, const Guid& clsid, const std::vector<Guid>& iids, std::vector<uint32_t>& results);
  Guid lend(uint64_t oid, const Guid& iid, uint32_t refs);  // with the lock held
  void write_bindings(NdrWriter& w, uint32_t local, bool with_port) const;

  Account account_;
  uint64_t oxid_ = 0, next_ = 0;
  Guid rem_unknown_;
  int port_ = 0;
  RpcServer services_, server_;
  mutable std::mutex m_;
  std::map<uint64_t, Entry> entries_;
  std::map<Guid, uint64_t> owner_;               // IPID to object
  std::map<uint64_t, std::set<uint64_t>> pings_;
};

// An object on another computer, with all that belongs to it.
class Remote {
 public:
  ~Remote();
  // Starts the class there. "" or why not. `refs` gets one entry for each interface; empty when it lacks that one.
  std::string activate(uint32_t ip, const Account& a, const Guid& clsid, const std::vector<Guid>& iids, std::vector<Ref>& refs, int timeout_ms);
  // Reaches an object that the other side gave us.
  std::string attach(uint32_t ip, const Account& a, const Ref& r, int timeout_ms);
  // One method. Take the results from the answer's read().
  Reply call(const Ref& r, uint16_t opnum, const NdrWriter& args);
  // Another interface of the same object. False: it has none.
  bool query(const Ref& r, const Guid& iid, Ref& out);
  void release(const Ref& r);
  // Tells the other side that we are still there. Call it every second: it does it every two minutes.
  void keep_alive();
  bool connected() const { return rpc_.connected(); }
  void cancel();
  uint32_t local() const { return local_; }  // our address, as seen from there

 private:
  std::string reach(const std::vector<Binding>& at, uint32_t hint);
  void drop();
  RpcClient rpc_, pinger_;
  Account account_;
  uint32_t ip_ = 0, local_ = 0;
  int timeout_ms_ = 5000;
  uint64_t oxid_ = 0, set_ = 0;
  Guid rem_unknown_;
  std::set<uint64_t> oids_;
  uint16_t round_ = 0;
  int64_t next_ping_ = 0;
  std::mutex m_;
};

// The header in front of each call's arguments, and the one in front of the results.
void write_this(NdrWriter& w);
bool read_that(NdrReader& r);

}  // namespace fieldrack::dcom
