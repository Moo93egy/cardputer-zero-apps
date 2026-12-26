// The OPC UA server: every signal is a variable in the folder "Signals".
#include <open62541/plugin/accesscontrol_default.h>
#include <open62541/plugin/certificategroup_default.h>
#include <open62541/server_config_default.h>

#include <atomic>
#include <deque>
#include <mutex>
#include <thread>

#include "net/net.h"
#include "opcua/common.h"
#include "opcua/engines.h"

namespace fieldrack::opcua {

using namespace sim;

namespace {

const char* const kFolder = "FieldRack.Signals";

class Server : public Engine {
 public:
  explicit Server(const Profile& p) : p_(p) {
    for (const auto& s : p_.signals) values_.push_back(s.value);
  }
  ~Server() override { stop(); }

  std::string start() override {
    const std::string iface = net::resolve(p_.iface);
    if (iface.empty()) return "This device has no Ethernet port";
    uint32_t ip = 0;
    parse_ip(p_.ip, ip);
    if (p_.set_ip)
      if (const std::string e = address_.add(iface, ip, p_.prefix); !e.empty()) return e;
    if (const std::string e = open(); !e.empty()) {
      if (server_) UA_Server_delete(server_);
      server_ = nullptr;
      address_.remove();
      return e;
    }
    std::string shown = p_.set_ip ? p_.ip : "";
    net::Interface i;
    if (shown.empty() && net::find(iface, i) && !i.addresses.empty()) shown = ip_text(i.addresses.front().ip);
    where_ = "opc.tcp://" + (shown.empty() ? iface : shown) + ":" + std::to_string(p_.port);
    log.add("Listening on " + where_);
    t0_ = now_ms();
    running_ = true;
    thread_ = std::thread([this] { loop(); });
    return "";
  }

  void stop() override {
    if (!running_.exchange(false)) return;
    thread_.join();
    UA_Server_run_shutdown(server_);
    UA_Server_delete(server_);
    for (auto& n : nodes_) UA_NodeId_clear(&n.id);
    server_ = nullptr;
    address_.remove();
    log.add("Stopped");
  }

  Status status() const override {
    std::lock_guard<std::mutex> l(m_);
    Status s;
    s.level = sessions_ ? Status::Level::Ok : Status::Level::Waiting;
    s.text = sessions_ ? std::to_string(sessions_) + (sessions_ == 1 ? " connection" : " connections") : "Waiting for a connection";
    s.details = {where_, std::string("Encryption: ") + (p_.encrypt ? "needed" : "possible, not needed"),
                 p_.user.empty() ? "Sign-in: not needed" : "Sign-in: user " + p_.user, "Values read: " + std::to_string(reads_),
                 "Values written: " + std::to_string(writes_), "Node IDs: ns=1;s=<signal name>"};
    return s;
  }

  std::vector<Value> values() const override {
    std::lock_guard<std::mutex> l(m_);
    std::vector<Value> v;
    for (const double x : values_) v.push_back({x, true, "", ""});
    return v;
  }
  std::string set_value(size_t i, double v) override {
    std::lock_guard<std::mutex> l(m_);
    if (i >= values_.size()) return "No such signal";
    p_.signals[i].wave = Wave::Manual;
    values_[i] = v;
    return "";
  }
  bool can_set(size_t i) const override { return i < p_.signals.size(); }

  void set_signals(const std::vector<Signal>& signals, const std::vector<int>& from) override {
    std::lock_guard<std::mutex> l(m_);
    std::vector<double> v;
    for (size_t i = 0; i < signals.size(); ++i)
      v.push_back(from[i] >= 0 && static_cast<size_t>(from[i]) < values_.size() ? values_[static_cast<size_t>(from[i])] : signals[i].value);
    p_.signals = signals;
    values_ = std::move(v);
    rebuild_ = true;  // the nodes belong to the server's own thread
  }

  std::vector<std::string> faults() const override { return {"None", "Values: bad (device failure)", "Values: uncertain", "Refuse writes", "Don't answer"}; }
  int fault() const override { return fault_; }
  void set_fault(int f) override {
    fault_ = f;
    log.add("Fault: " + faults()[static_cast<size_t>(f)]);
  }

 private:
  // What a node knows about itself. The list only grows while old nodes may still be in use.
  struct Node {
    Server* self;
    size_t index;
    UA_NodeId id;
  };

  std::string open() {
    UA_ServerConfig c{};
    c.logging = const_cast<UA_Logger*>(logger());
    UA_ByteString cert = UA_BYTESTRING_NULL, key = UA_BYTESTRING_NULL;
    if (const std::string e = own_certificate(cert, key); !e.empty()) return e;
    const auto port = static_cast<UA_UInt16>(p_.port);
    UA_StatusCode s = UA_ServerConfig_setDefaultWithSecurityPolicies(&c, port, &cert, &key, nullptr, 0, nullptr, 0, nullptr, 0);
    UA_ByteString_clear(&cert);
    UA_ByteString_clear(&key);
    if (s != UA_STATUSCODE_GOOD) return UA_ServerConfig_clear(&c), "The server could not be set up: " + status_text(s);
    // A simulator on a bench takes any client certificate.
    if (c.secureChannelPKI.clear) c.secureChannelPKI.clear(&c.secureChannelPKI);
    UA_CertificateGroup_AcceptAll(&c.secureChannelPKI);
    // But no signing in with one: that would be a way around the user name and password.
    if (c.sessionPKI.clear) c.sessionPKI.clear(&c.sessionPKI);
    c.sessionPKI = UA_CertificateGroup{};
    if (p_.encrypt) {  // clients may still ask in the clear which connections there are, nothing else
      c.securityPolicyNoneDiscoveryOnly = true;
      size_t kept = 0;
      for (size_t i = 0; i < c.endpointsSize; ++i) {
        if (c.endpoints[i].securityMode == UA_MESSAGESECURITYMODE_NONE) UA_EndpointDescription_clear(&c.endpoints[i]);
        else if (kept++ != i) c.endpoints[kept - 1] = c.endpoints[i];
      }
      c.endpointsSize = kept;
    }
    c.allowNonePolicyPassword = !p_.encrypt;
    UA_UsernamePasswordLogin login{view(p_.user), view(p_.password)};
    UA_AccessControl_default(&c, p_.user.empty(), nullptr, p_.user.empty() ? 0 : 1, &login);
    UA_String_clear(&c.applicationDescription.applicationUri);
    c.applicationDescription.applicationUri = UA_String_fromChars(kAppUri);
    UA_LocalizedText_clear(&c.applicationDescription.applicationName);
    c.applicationDescription.applicationName = UA_LOCALIZEDTEXT_ALLOC("en", "FieldRack simulator");
    for (size_t i = 0; i < c.endpointsSize; ++i) {
      UA_ApplicationDescription_clear(&c.endpoints[i].server);
      UA_ApplicationDescription_copy(&c.applicationDescription, &c.endpoints[i].server);
    }
    UA_BuildInfo_clear(&c.buildInfo);
    c.buildInfo.productUri = UA_String_fromChars(kAppUri);
    c.buildInfo.manufacturerName = UA_String_fromChars("FieldRack");
    c.buildInfo.productName = UA_String_fromChars("FieldRack simulator");
    c.buildInfo.softwareVersion = UA_String_fromChars(FIELDRACK_VERSION);
    c.buildInfo.buildNumber = UA_String_fromChars(FIELDRACK_VERSION);
    if (p_.set_ip && c.serverUrlsSize == 1) {
      UA_String_clear(c.serverUrls);
      c.serverUrls[0] = UA_String_fromChars(("opc.tcp://" + p_.ip + ":" + std::to_string(p_.port)).c_str());
    }
    c.tcpReuseAddr = true;
    server_ = UA_Server_newWithConfig(&c);
    if (!server_) return UA_ServerConfig_clear(&c), "The server could not be made";
    UA_ObjectAttributes folder = UA_ObjectAttributes_default;
    folder.displayName = UA_LOCALIZEDTEXT(const_cast<char*>("en"), const_cast<char*>("Signals"));
    UA_Server_addObjectNode(server_, UA_NODEID_STRING(1, const_cast<char*>(kFolder)), UA_NODEID_NUMERIC(0, UA_NS0ID_OBJECTSFOLDER), UA_NODEID_NUMERIC(0, UA_NS0ID_ORGANIZES),
                            UA_QUALIFIEDNAME(1, const_cast<char*>("Signals")), UA_NODEID_NUMERIC(0, UA_NS0ID_FOLDERTYPE), folder, nullptr, nullptr);
    if (const std::string e = add_nodes(); !e.empty()) return e;
    s = UA_Server_run_startup(server_);
    if (s != UA_STATUSCODE_GOOD) return "Port " + std::to_string(p_.port) + " can't be opened. Another program may use it.";
    return "";
  }

  // On the server's thread, or before it runs.
  std::string add_nodes() {
    for (const auto& n : nodes_) {
      if (UA_NodeId_isNull(&n.id)) continue;
      UA_Server_deleteNode(server_, n.id, true);
    }
    for (auto& n : nodes_) UA_NodeId_clear(&n.id);
    nodes_.clear();
    std::vector<Signal> list;
    {
      std::lock_guard<std::mutex> l(m_);
      list = p_.signals;
      rebuild_ = false;
    }
    std::string first;
    for (size_t i = 0; i < list.size(); ++i) {
      const Signal& s = list[i];
      nodes_.push_back({this, i, UA_NODEID_NULL});
      Node& n = nodes_.back();
      UA_NodeId id = UA_NODEID_NULL;
      if (s.node.empty()) id = UA_NODEID_STRING_ALLOC(1, s.name.c_str());
      else if (UA_NodeId_parse(&id, view(s.node)) != UA_STATUSCODE_GOOD || id.namespaceIndex != 1) {
        UA_NodeId_clear(&id);
        if (first.empty()) first = s.name + ": the node ID should look like ns=1;s=Name";
        continue;
      }
      UA_VariableAttributes a = UA_VariableAttributes_default;
      a.displayName = UA_LOCALIZEDTEXT(const_cast<char*>("en"), const_cast<char*>(s.name.c_str()));
      a.description = UA_LOCALIZEDTEXT(const_cast<char*>("en"), const_cast<char*>(s.unit.c_str()));
      a.dataType = data_type(s.type)->typeId;
      a.valueRank = UA_VALUERANK_SCALAR;
      // Many clients send a time with each write, which needs a right of its own.
      a.accessLevel = static_cast<UA_Byte>(UA_ACCESSLEVELMASK_READ | (s.area == Area::OpcWrite ? UA_ACCESSLEVELMASK_WRITE | UA_ACCESSLEVELMASK_TIMESTAMPWRITE : 0));
      UA_CallbackValueSource src{&Server::read, &Server::write};
      const UA_StatusCode r = UA_Server_addCallbackValueSourceVariableNode(server_, id, UA_NODEID_STRING(1, const_cast<char*>(kFolder)), UA_NODEID_NUMERIC(0, UA_NS0ID_HASCOMPONENT),
                                                                           UA_QUALIFIEDNAME(1, const_cast<char*>(s.name.c_str())), UA_NODEID_NUMERIC(0, UA_NS0ID_BASEDATAVARIABLETYPE),
                                                                           a, src, &n, nullptr);
      if (r == UA_STATUSCODE_GOOD) {
        n.id = id;
        continue;
      }
      UA_NodeId_clear(&id);
      if (first.empty()) first = s.name + ": " + (r == UA_STATUSCODE_BADNODEIDEXISTS ? "another signal has the same node ID" : status_text(r));
    }
    return first;
  }

  static UA_StatusCode read(UA_Server*, const UA_NodeId*, void*, const UA_NodeId*, void* ctx, UA_Boolean stamp, const UA_NumericRange* range, UA_DataValue* out) {
    const Node& n = *static_cast<Node*>(ctx);
    Server& me = *n.self;
    std::lock_guard<std::mutex> l(me.m_);
    ++me.reads_;
    if (range) return out->hasStatus = true, out->status = UA_STATUSCODE_BADINDEXRANGEINVALID, UA_STATUSCODE_GOOD;
    if (me.fault_ == 1 || n.index >= me.values_.size()) return out->hasStatus = true, out->status = UA_STATUSCODE_BADDEVICEFAILURE, UA_STATUSCODE_GOOD;
    if (me.fault_ == 2) out->hasStatus = true, out->status = UA_STATUSCODE_UNCERTAINLASTUSABLEVALUE;
    out->hasValue = to_variant(data_type(me.p_.signals[n.index].type), me.values_[n.index], out->value);
    if (stamp) out->hasSourceTimestamp = true, out->sourceTimestamp = UA_DateTime_now();
    return UA_STATUSCODE_GOOD;
  }

  static UA_StatusCode write(UA_Server*, const UA_NodeId*, void*, const UA_NodeId*, void* ctx, const UA_NumericRange* range, const UA_DataValue* in) {
    const Node& n = *static_cast<Node*>(ctx);
    Server& me = *n.self;
    if (range) return UA_STATUSCODE_BADINDEXRANGEINVALID;
    if (me.fault_ == 3) return UA_STATUSCODE_BADUSERACCESSDENIED;
    double v = 0;
    std::string other;
    if (!in->hasValue || !from_variant(in->value, v, other)) return UA_STATUSCODE_BADTYPEMISMATCH;
    std::string line;
    {
      std::lock_guard<std::mutex> l(me.m_);
      if (n.index >= me.values_.size()) return UA_STATUSCODE_BADNODEIDUNKNOWN;
      ++me.writes_;
      me.values_[n.index] = v;
      const Signal& s = me.p_.signals[n.index];
      line = "Client wrote " + s.name + " = " + value_text(s, v);
    }
    me.log.add(line);
    return UA_STATUSCODE_GOOD;
  }

  void loop() {
    int64_t next = 0;
    while (running_) {
      const int64_t now = now_ms();
      if (rebuild_)
        if (const std::string e = add_nodes(); !e.empty()) log.add(e);
      {
        const double t = static_cast<double>(now - t0_) / 1000.0;
        std::lock_guard<std::mutex> l(m_);
        for (size_t i = 0; i < p_.signals.size(); ++i)
          if (p_.signals[i].wave != Wave::Manual) values_[i] = wave_value(p_.signals[i], t, static_cast<unsigned>(i) + 1);
      }
      if (now >= next) {
        next = now + 500;
        address_.keep();
        const size_t n = UA_Server_getStatistics(server_).ss.currentSessionCount;
        if (n != sessions_) log.add(n > sessions_ ? "A client connected, " + std::to_string(n) + " now" : "A client left, " + std::to_string(n) + " now");
        std::lock_guard<std::mutex> l(m_);
        sessions_ = n;
      }
      if (fault_ == 4) std::this_thread::sleep_for(std::chrono::milliseconds(50));
      else UA_Server_run_iterate(server_, false), std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  }

  Profile p_;
  mutable std::mutex m_;
  std::vector<double> values_;
  std::deque<Node> nodes_;
  UA_Server* server_ = nullptr;
  net::TemporaryAddress address_;
  std::thread thread_;
  std::atomic<bool> running_{false}, rebuild_{false};
  std::atomic<int> fault_{0};
  size_t sessions_ = 0;
  uint64_t reads_ = 0, writes_ = 0;
  int64_t t0_ = 0;
  std::string where_;
};

}  // namespace

std::unique_ptr<Engine> make_server(const Profile& p) { return std::make_unique<Server>(p); }

}  // namespace fieldrack::opcua
