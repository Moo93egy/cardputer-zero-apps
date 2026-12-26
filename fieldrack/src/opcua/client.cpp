// The OPC UA client: reads the signals' nodes in turn, writes on request, and looks through a server.
#include <open62541/client_config_default.h>
#include <open62541/client_highlevel.h>
#include <open62541/plugin/certificategroup_default.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include "net/net.h"
#include "opcua/common.h"
#include "opcua/engines.h"

namespace fieldrack::opcua {

using namespace sim;

namespace {

// A connected client, or nullptr and the reason.
UA_Client* connect(const Profile& p, std::string& error) {
  UA_ClientConfig c{};
  c.logging = const_cast<UA_Logger*>(logger());
  UA_StatusCode s;
  if (p.encrypt) {
    UA_ByteString cert = UA_BYTESTRING_NULL, key = UA_BYTESTRING_NULL;
    if (error = own_certificate(cert, key); !error.empty()) return nullptr;
    s = UA_ClientConfig_setDefaultEncryption(&c, cert, key, nullptr, 0, nullptr, 0);
    UA_ByteString_clear(&cert);
    UA_ByteString_clear(&key);
    c.securityMode = UA_MESSAGESECURITYMODE_SIGNANDENCRYPT;
  } else {
    s = UA_ClientConfig_setDefault(&c);
    c.securityMode = UA_MESSAGESECURITYMODE_NONE;
    c.allowNonePolicyPassword = true;
  }
  if (s != UA_STATUSCODE_GOOD) return error = status_text(s), UA_ClientConfig_clear(&c), nullptr;
  if (c.certificateVerification.clear) c.certificateVerification.clear(&c.certificateVerification);
  UA_CertificateGroup_AcceptAll(&c.certificateVerification);
  UA_String_clear(&c.clientDescription.applicationUri);
  c.clientDescription.applicationUri = UA_String_fromChars(kAppUri);
  UA_LocalizedText_clear(&c.clientDescription.applicationName);
  c.clientDescription.applicationName = UA_LOCALIZEDTEXT_ALLOC("en", "FieldRack");
  if (!p.user.empty()) UA_ClientConfig_setAuthenticationUsername(&c, p.user.c_str(), p.password.c_str());
  c.timeout = static_cast<UA_UInt32>(std::clamp(p.timeout_ms, 50, 10000));
  UA_Client* client = UA_Client_newWithConfig(&c);
  if (!client) return error = "The client could not be made", UA_ClientConfig_clear(&c), nullptr;
  s = UA_Client_connect(client, endpoint_url(p.endpoint).c_str());
  if (s == UA_STATUSCODE_GOOD) return client;
  error = s == UA_STATUSCODE_BADUSERACCESSDENIED && !p.user.empty() ? "Wrong user name or password" : status_text(s);
  UA_Client_delete(client);
  return nullptr;
}

class Client : public Engine {
 public:
  explicit Client(const Profile& p) : p_(p) { reset(); }
  ~Client() override { stop(); }

  std::string start() override {
    if (p_.set_ip) {
      const std::string iface = net::resolve(p_.iface);
      if (iface.empty()) return "This device has no Ethernet port";
      uint32_t ip = 0;
      parse_ip(p_.ip, ip);
      if (const std::string e = address_.add(iface, ip, p_.prefix); !e.empty()) return e;
    }
    log.add("Reading " + endpoint_url(p_.endpoint) + " every " + std::to_string(p_.poll_ms) + " ms. Writing is off");
    running_ = true;
    thread_ = std::thread([this] { loop(); });
    return "";
  }
  void stop() override {
    if (!running_.exchange(false)) return;
    wake_.notify_all();
    thread_.join();
    address_.remove();
    log.add("Stopped");
  }

  Status status() const override {
    std::lock_guard<std::mutex> l(m_);
    Status s;
    const std::string where = endpoint_url(p_.endpoint).substr(10);
    s.level = !connected_ ? (problem_.empty() ? Status::Level::Waiting : Status::Level::Error) : bad_ ? Status::Level::Warning : Status::Level::Ok;
    s.text = connected_ ? "Reading " + where + (bad_ ? ", " + std::to_string(bad_) + " without a value" : "") : problem_.empty() ? "Connecting to " + where : problem_;
    s.details = {"Server " + where, std::string("Encryption: ") + (p_.encrypt ? "yes" : "no"), p_.user.empty() ? "Signed in: nobody" : "Signed in: " + p_.user,
                 "Rounds: " + std::to_string(rounds_), "Answer time: " + std::to_string(last_ms_) + " ms", "Writes sent: " + std::to_string(sent_),
                 "Connections: " + std::to_string(connects_)};
    return s;
  }
  std::vector<Value> values() const override {
    std::lock_guard<std::mutex> l(m_);
    return values_;
  }
  std::string set_value(size_t i, double v) override {
    std::lock_guard<std::mutex> l(m_);
    if (i >= p_.signals.size()) return "No such signal";
    if (p_.signals[i].area != Area::OpcWrite) return "This value can only be read";
    if (!writes_on_) return "Writing is off";
    if (!connected_) return "Not connected";
    queue_.push_back({i, v});
    wake_.notify_all();
    return "";
  }
  bool can_set(size_t i) const override {
    std::lock_guard<std::mutex> l(m_);
    return i < p_.signals.size() && p_.signals[i].area == Area::OpcWrite;
  }
  void set_signals(const std::vector<Signal>& signals, const std::vector<int>& from) override {
    set_writes(false);
    std::lock_guard<std::mutex> l(m_);
    const auto old = values_;
    const auto types = types_;
    p_.signals = signals;
    ++version_;
    reset();
    for (size_t i = 0; i < signals.size(); ++i)
      if (from[i] >= 0 && static_cast<size_t>(from[i]) < old.size()) values_[i] = old[static_cast<size_t>(from[i])], types_[i] = types[static_cast<size_t>(from[i])];
    wake_.notify_all();
  }
  bool writes_on() const override { return writes_on_; }
  void set_writes(bool on) override {
    {
      std::lock_guard<std::mutex> l(m_);
      if (on && !connected_) return;
      if (writes_on_ == on) return;
      writes_on_ = on;
      queue_.clear();
    }
    log.add(on ? "Writing switched on" : "Writing switched off");
  }

 private:
  struct Write {
    size_t index;
    double v;
  };

  void reset() {
    values_.assign(p_.signals.size(), Value{0, false, "Not read yet", ""});
    types_.assign(p_.signals.size(), nullptr);
    queue_.clear();
  }

  void loop() {
    UA_Client* client = nullptr;
    int64_t next_read = 0, next_address = 0;
    while (running_) {
      if (now_ms() >= next_address) address_.keep(), next_address = now_ms() + 1000;
      if (!client) {
        std::string why;
        client = connect(p_, why);
        if (!running_) break;
        if (!client) {
          bool tell;
          {
            std::lock_guard<std::mutex> l(m_);
            tell = problem_ != why;
            problem_ = why;
          }
          if (tell) log.add(why);
          std::unique_lock<std::mutex> l(m_);
          wake_.wait_for(l, std::chrono::seconds(2), [this] { return !running_; });
          continue;
        }
        {
          std::lock_guard<std::mutex> l(m_);
          connected_ = true;
          ++connects_;
          problem_.clear();
        }
        log.add("Connected to " + endpoint_url(p_.endpoint));
        next_read = 0;
      }
      UA_StatusCode s = UA_Client_run_iterate(client, 0);
      Write w{};
      bool have = false;
      {
        std::unique_lock<std::mutex> l(m_);
        const auto wait = std::clamp<int64_t>(next_read - now_ms(), 0, 100);
        if (queue_.empty() && wait) wake_.wait_for(l, std::chrono::milliseconds(wait), [this] { return !running_ || !queue_.empty(); });
        if (!queue_.empty()) w = queue_.front(), queue_.pop_front(), have = true;
      }
      if (!running_) break;
      if (s == UA_STATUSCODE_GOOD && have) write(client, w), next_read = 0;
      if (s == UA_STATUSCODE_GOOD && now_ms() >= next_read) {
        next_read = now_ms() + p_.poll_ms;
        s = read(client);
      }
      UA_SessionState session = UA_SESSIONSTATE_ACTIVATED;
      UA_Client_getState(client, nullptr, &session, nullptr);
      if (s != UA_STATUSCODE_GOOD || session != UA_SESSIONSTATE_ACTIVATED) {
        UA_Client_delete(client);
        client = nullptr;
        lost(s == UA_STATUSCODE_GOOD ? "The server closed the connection" : status_text(s));
      }
    }
    if (client) {
      UA_Client_disconnect(client);
      UA_Client_delete(client);
    }
  }

  // Writing goes off with the connection: whoever switched it on meant the server as it was then.
  void lost(const std::string& why) {
    bool was;
    {
      std::lock_guard<std::mutex> l(m_);
      connected_ = false;
      problem_ = why;
      was = writes_on_.exchange(false);
      queue_.clear();
      for (auto& v : values_) v.good = false, v.error = "Not connected";
    }
    log.add(why);
    if (was) log.add("Writing switched off");
  }

  UA_StatusCode read(UA_Client* client) {
    std::vector<Signal> list;
    unsigned version;
    {
      std::lock_guard<std::mutex> l(m_);
      list = p_.signals;
      version = version_;
    }
    std::vector<Value> got(list.size());
    std::vector<const UA_DataType*> types(list.size(), nullptr);
    const int64_t t = now_ms();
    if (list.empty()) return UA_STATUSCODE_GOOD;  // run_iterate keeps the session alive
    for (size_t at = 0; at < list.size(); at += kBatch) {
      const size_t n = std::min(kBatch, list.size() - at);
      std::vector<UA_ReadValueId> ids(n);
      for (size_t i = 0; i < n; ++i) {
        UA_ReadValueId_init(&ids[i]);
        ids[i].attributeId = UA_ATTRIBUTEID_VALUE;
        UA_NodeId_parse(&ids[i].nodeId, view(list[at + i].node));  // a wrong one stays empty: the server says so
      }
      UA_ReadRequest q;
      UA_ReadRequest_init(&q);
      q.nodesToRead = ids.data();
      q.nodesToReadSize = n;
      UA_ReadResponse a = UA_Client_Service_read(client, q);
      const UA_StatusCode s = a.responseHeader.serviceResult;
      for (size_t i = 0; s == UA_STATUSCODE_GOOD && i < std::min(n, a.resultsSize); ++i) {
        const UA_DataValue& d = a.results[i];
        Value& v = got[at + i];
        if (d.hasStatus && UA_StatusCode_isBad(d.status)) {
          v.error = status_text(d.status);
          continue;
        }
        v.good = true;
        if (!d.hasValue) v.text = "empty";
        else if (!from_variant(d.value, v.v, v.text)) v.good = true;
        if (d.hasValue && UA_Variant_isScalar(&d.value)) types[at + i] = d.value.type && d.value.type->typeId.namespaceIndex == 0 ? d.value.type : nullptr;
      }
      UA_ReadResponse_clear(&a);
      for (auto& i : ids) UA_ReadValueId_clear(&i);
      if (s != UA_STATUSCODE_GOOD) return s;
    }
    std::vector<std::string> news;
    {
      std::lock_guard<std::mutex> l(m_);
      if (version != version_) return UA_STATUSCODE_GOOD;
      ++rounds_;
      last_ms_ = now_ms() - t;
      bad_ = static_cast<size_t>(std::count_if(got.begin(), got.end(), [](const Value& v) { return !v.good; }));
      for (size_t i = 0; i < got.size(); ++i)
        if (!got[i].good && got[i].error != values_[i].error) news.push_back(list[i].name + ": " + got[i].error);
      values_ = std::move(got);
      types_ = std::move(types);
    }
    for (size_t i = 0; i < news.size() && i < 10; ++i) log.add(news[i]);
    return UA_STATUSCODE_GOOD;
  }

  void write(UA_Client* client, const Write& w) {
    Signal s;
    const UA_DataType* type;
    {
      std::lock_guard<std::mutex> l(m_);
      if (!writes_on_ || w.index >= p_.signals.size()) return;
      s = p_.signals[w.index];
      type = types_[w.index];
    }
    UA_WriteValue v;
    UA_WriteValue_init(&v);
    v.attributeId = UA_ATTRIBUTEID_VALUE;
    UA_StatusCode r = UA_NodeId_parse(&v.nodeId, view(s.node));
    // The server's own type, as read; the signal's type only until the first answer.
    if (r == UA_STATUSCODE_GOOD) v.value.hasValue = to_variant(type ? type : data_type(s.type), w.v, v.value.value);
    if (r == UA_STATUSCODE_GOOD && !v.value.hasValue) r = UA_STATUSCODE_BADTYPEMISMATCH;
    if (r == UA_STATUSCODE_GOOD) {
      UA_WriteRequest q;
      UA_WriteRequest_init(&q);
      q.nodesToWrite = &v;
      q.nodesToWriteSize = 1;
      UA_WriteResponse a = UA_Client_Service_write(client, q);
      r = a.responseHeader.serviceResult;
      if (r == UA_STATUSCODE_GOOD) r = a.resultsSize == 1 ? a.results[0] : UA_STATUSCODE_BADUNEXPECTEDERROR;
      UA_WriteResponse_clear(&a);
    }
    double sent = w.v;  // limited to what the type can hold
    std::string other;
    if (v.value.hasValue) from_variant(v.value.value, sent, other);
    UA_WriteValue_clear(&v);
    log.add(r == UA_STATUSCODE_GOOD ? "Wrote " + s.name + " = " + value_text(s, sent) : "Writing " + s.name + " failed: " + status_text(r));
    std::lock_guard<std::mutex> l(m_);
    if (r == UA_STATUSCODE_GOOD) ++sent_;
  }

  static constexpr size_t kBatch = 50;
  Profile p_;
  mutable std::mutex m_;
  std::condition_variable wake_;
  std::vector<Value> values_;
  std::vector<const UA_DataType*> types_;
  std::deque<Write> queue_;
  std::thread thread_;
  net::TemporaryAddress address_;
  std::atomic<bool> running_{false}, writes_on_{false};
  bool connected_ = false;
  std::string problem_;
  unsigned version_ = 0;
  size_t bad_ = 0;
  uint64_t rounds_ = 0, sent_ = 0, connects_ = 0;
  int64_t last_ms_ = 0;
};

// ---------- looking through a server ----------

class UaBrowser : public Browser {
 public:
  explicit UaBrowser(const Profile& p) : p_(p) {}
  ~UaBrowser() override { drop(); }

  std::string open(const std::string& id, std::vector<BrowseItem>& out) override {
    if (p_.set_ip && !address_.active()) {
      uint32_t ip = 0;
      parse_ip(p_.ip, ip);
      if (const std::string e = address_.add(net::resolve(p_.iface), ip, p_.prefix); !e.empty()) return e;
    }
    std::string error;
    if (!client_ && !(client_ = connect(p_, error))) return error;
    UA_StatusCode s = list(id, out);
    if (s != UA_STATUSCODE_GOOD) {  // perhaps the session ran out while somebody was reading
      drop();
      if (!(client_ = connect(p_, error))) return error;
      s = list(id, out);
    }
    return s == UA_STATUSCODE_GOOD ? "" : status_text(s);
  }

 private:
  void drop() {
    if (!client_) return;
    UA_Client_disconnect(client_);
    UA_Client_delete(client_);
    client_ = nullptr;
  }

  UA_StatusCode list(const std::string& id, std::vector<BrowseItem>& out) {
    out.clear();
    UA_BrowseDescription d;
    UA_BrowseDescription_init(&d);
    if (id.empty()) d.nodeId = UA_NODEID_NUMERIC(0, UA_NS0ID_OBJECTSFOLDER);
    else if (const UA_StatusCode s = UA_NodeId_parse(&d.nodeId, view(id)); s != UA_STATUSCODE_GOOD) return s;
    d.browseDirection = UA_BROWSEDIRECTION_FORWARD;
    d.referenceTypeId = UA_NODEID_NUMERIC(0, UA_NS0ID_HIERARCHICALREFERENCES);
    d.includeSubtypes = true;
    d.nodeClassMask = UA_NODECLASS_OBJECT | UA_NODECLASS_VARIABLE;
    d.resultMask = UA_BROWSERESULTMASK_ALL;
    UA_BrowseRequest q;
    UA_BrowseRequest_init(&q);
    q.nodesToBrowse = &d;
    q.nodesToBrowseSize = 1;
    UA_BrowseResponse a = UA_Client_Service_browse(client_, q);
    UA_StatusCode s = a.responseHeader.serviceResult;
    if (s == UA_STATUSCODE_GOOD && a.resultsSize == 1) s = a.results[0].statusCode;
    UA_ByteString more = UA_BYTESTRING_NULL;
    if (s == UA_STATUSCODE_GOOD && a.resultsSize == 1) take(a.results[0], out, more);
    UA_BrowseResponse_clear(&a);
    UA_BrowseDescription_clear(&d);
    while (s == UA_STATUSCODE_GOOD && more.length && out.size() < kMost) {
      UA_BrowseNextRequest n;
      UA_BrowseNextRequest_init(&n);
      n.continuationPoints = &more;
      n.continuationPointsSize = 1;
      UA_BrowseNextResponse b = UA_Client_Service_browseNext(client_, n);
      UA_ByteString_clear(&more);
      if (b.responseHeader.serviceResult == UA_STATUSCODE_GOOD && b.resultsSize == 1) take(b.results[0], out, more);
      UA_BrowseNextResponse_clear(&b);
    }
    UA_ByteString_clear(&more);
    if (s != UA_STATUSCODE_GOOD) return s;
    if (out.size() > kMost) out.resize(kMost);
    // The server's own diagnostics are in every server: they go last.
    std::stable_partition(out.begin(), out.end(), [](const BrowseItem& i) { return i.id != "i=2253"; });
    return details(out);
  }

  static void take(const UA_BrowseResult& r, std::vector<BrowseItem>& out, UA_ByteString& more) {
    for (size_t i = 0; i < r.referencesSize; ++i) {
      const UA_ReferenceDescription& f = r.references[i];
      if (f.nodeId.serverIndex) continue;
      BrowseItem b;
      UA_String s = UA_STRING_NULL;
      UA_NodeId_print(&f.nodeId.nodeId, &s);
      b.id = text(s);
      UA_String_clear(&s);
      b.name = text(f.displayName.text);
      if (b.name.empty()) b.name = text(f.browseName.name);
      if (std::any_of(out.begin(), out.end(), [&](const BrowseItem& o) { return o.id == b.id; })) continue;
      b.value = f.nodeClass == UA_NODECLASS_VARIABLE;
      b.folder = !b.value;
      out.push_back(std::move(b));
    }
    UA_ByteString_copy(&r.continuationPoint, &more);
  }

  // Value and access of the variables.
  UA_StatusCode details(std::vector<BrowseItem>& out) {
    std::vector<size_t> vars;
    for (size_t i = 0; i < out.size(); ++i) if (out[i].value) vars.push_back(i);
    for (size_t at = 0; at < vars.size(); at += 25) {
      const size_t n = std::min<size_t>(25, vars.size() - at);
      std::vector<UA_ReadValueId> ids(n * 2);
      for (size_t i = 0; i < n * 2; ++i) {
        UA_ReadValueId_init(&ids[i]);
        UA_NodeId_parse(&ids[i].nodeId, view(out[vars[at + i / 2]].id));
        ids[i].attributeId = i % 2 ? UA_ATTRIBUTEID_USERACCESSLEVEL : UA_ATTRIBUTEID_VALUE;
      }
      UA_ReadRequest q;
      UA_ReadRequest_init(&q);
      q.nodesToRead = ids.data();
      q.nodesToReadSize = ids.size();
      UA_ReadResponse a = UA_Client_Service_read(client_, q);
      const UA_StatusCode s = a.responseHeader.serviceResult;
      for (size_t i = 0; s == UA_STATUSCODE_GOOD && i < n && i * 2 + 1 < a.resultsSize; ++i) {
        BrowseItem& b = out[vars[at + i]];
        const UA_DataValue &v = a.results[i * 2], &l = a.results[i * 2 + 1];
        if (l.hasValue && UA_Variant_hasScalarType(&l.value, &UA_TYPES[UA_TYPES_BYTE])) b.writable = *static_cast<UA_Byte*>(l.value.data) & UA_ACCESSLEVELMASK_WRITE;
        double x = 0;
        if (v.hasStatus && UA_StatusCode_isBad(v.status)) b.text = status_text(v.status);
        else if (!v.hasValue) b.text = "empty";
        else if (from_variant(v.value, x, b.text)) {
          signal_type(v.value.type, b.type);
          Signal shown;
          shown.type = b.type;
          b.text = value_text(shown, x);
        }
      }
      UA_ReadResponse_clear(&a);
      for (auto& i : ids) UA_ReadValueId_clear(&i);
      if (s != UA_STATUSCODE_GOOD) return s;
    }
    return UA_STATUSCODE_GOOD;
  }

  static constexpr size_t kMost = 1000;
  Profile p_;
  UA_Client* client_ = nullptr;
  net::TemporaryAddress address_;
};

}  // namespace

std::unique_ptr<Engine> make_client(const Profile& p) { return std::make_unique<Client>(p); }
std::unique_ptr<Browser> make_browser(const Profile& p) { return std::make_unique<UaBrowser>(p); }

}  // namespace fieldrack::opcua
