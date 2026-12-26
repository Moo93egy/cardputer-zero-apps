// The OPC DA client. It only uses what every server of version 1.0, 2.0 and 3.0 has: a group, its items,
// and synchronous reads from the server's memory. So no server has to call back.
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <set>
#include <thread>

#include "net/net.h"
#include "opcda/common.h"
#include "opcda/engines.h"

namespace fieldrack::opcda {

using namespace dcom;
using namespace sim;

namespace {

std::string take_address(const Profile& p, net::TemporaryAddress& a) {
  if (!p.set_ip || a.active()) return "";
  const std::string iface = net::resolve(p.iface);
  if (iface.empty()) return "This device has no Ethernet port";
  uint32_t ip = 0;
  parse_ip(p.ip, ip);
  return a.add(iface, ip, p.prefix);
}

// The chosen program on the other computer, started if it isn't running.
std::string open_server(const Profile& p, Remote& c, Ref& server) {
  uint32_t ip = 0;
  Guid clsid;
  if (!host(p, ip)) return "Set the computer's IP address";
  if (!parse_guid(p.opc_class, clsid)) return "Choose the OPC server first";
  std::vector<Ref> refs;
  // Starting a program can take longer than an answer.
  if (const std::string e = c.activate(ip, account(p), clsid, {iid::kServer}, refs, std::max(p.timeout_ms, 5000)); !e.empty()) return e;
  if (!refs[0]) return "This program is no OPC DA server";
  server = refs[0];
  Ref common;
  if (c.query(server, iid::kCommon, common)) {
    NdrWriter w;
    w.wstr(std::string("FieldRack"));
    c.call(common, 7, w);
    c.release(common);
  }
  return "";
}

class Client : public Engine {
 public:
  explicit Client(const Profile& p) : p_(p) { reset(); }
  ~Client() override { stop(); }

  std::string start() override {
    if (const std::string e = take_address(p_, address_); !e.empty()) return e;
    log.add("Reading " + where() + " every " + std::to_string(p_.poll_ms) + " ms. Writing is off");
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
    s.level = !connected_ ? (problem_.empty() ? Status::Level::Waiting : Status::Level::Error) : bad_ ? Status::Level::Warning : Status::Level::Ok;
    s.text = connected_ ? "Reading " + where() + (bad_ ? ", " + std::to_string(bad_) + " without a value" : "") : problem_.empty() ? "Connecting to " + where() : problem_;
    s.details = {"Computer: " + p_.server_ip, "Program: " + (p_.opc_name.empty() ? p_.opc_class : p_.opc_name), "Vendor: " + vendor_, "Signed in: " + (p_.user.empty() ? std::string("nobody") : p_.user),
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
    p_.signals = signals;
    reset();
    for (size_t i = 0; i < signals.size(); ++i)
      if (from[i] >= 0 && static_cast<size_t>(from[i]) < old.size()) values_[i] = old[static_cast<size_t>(from[i])];
    ++version_;
    wake_.notify_all();
  }
  bool writes_on() const override { return writes_on_; }
  void set_writes(bool on) override {
    {
      std::lock_guard<std::mutex> l(m_);
      if ((on && !connected_) || writes_on_ == on) return;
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
  struct Item {
    uint32_t handle = 0;   // 0: the server didn't take it
    uint16_t type = 0;
    std::string error;
  };

  std::string where() const { return p_.opc_name.empty() ? p_.server_ip : p_.opc_name; }
  void reset() {
    values_.assign(p_.signals.size(), Value{0, false, "Not read yet", ""});
    queue_.clear();
  }

  void loop() {
    int64_t next_read = 0, next_address = 0, next_items = 0;
    unsigned version = 0;
    std::unique_ptr<Remote> c;
    std::vector<Signal> list;
    while (running_) {
      if (now_ms() >= next_address) address_.keep(), next_address = now_ms() + 1000;
      if (!c) {
        auto fresh = std::make_unique<Remote>();
        std::string why = connect(*fresh);
        if (!running_) break;
        if (!why.empty()) {
          bool tell;
          {
            std::lock_guard<std::mutex> l(m_);
            tell = problem_ != why;
            problem_ = why;
          }
          if (tell) log.add(why);
          std::unique_lock<std::mutex> l(m_);
          wake_.wait_for(l, std::chrono::seconds(5), [this] { return !running_; });
          continue;
        }
        c = std::move(fresh);
        {
          std::lock_guard<std::mutex> l(m_);
          connected_ = true;
          ++connects_;
          problem_.clear();
          version = version_ - 1;
        }
        log.add("Connected to " + where() + (vendor_.empty() ? "" : " (" + vendor_ + ")"));
        next_read = 0;
      }
      std::string error;
      bool renew;
      {
        std::lock_guard<std::mutex> l(m_);
        // An item that the server didn't know may turn up later.
        renew = version != version_ || (now_ms() >= next_items && std::any_of(items_.begin(), items_.end(), [](const Item& i) { return !i.handle; }));
        if (renew) list = p_.signals, version = version_;
      }
      if (renew) {
        error = add_items(*c, list);
        next_items = now_ms() + 15000;
        next_read = 0;
      }
      Write w{};
      bool have = false;
      if (error.empty()) {
        std::unique_lock<std::mutex> l(m_);
        const auto wait = std::clamp<int64_t>(next_read - now_ms(), 0, 200);
        if (queue_.empty() && wait) wake_.wait_for(l, std::chrono::milliseconds(wait), [&] { return !running_ || !queue_.empty() || version != version_; });
        if (version != version_) continue;
        if (!queue_.empty()) w = queue_.front(), queue_.pop_front(), have = writes_on_;
      }
      if (!running_) break;
      if (error.empty() && have) error = write(*c, list, w), next_read = 0;
      if (error.empty() && now_ms() >= next_read) {
        next_read = now_ms() + p_.poll_ms;
        error = read(*c, list, version);
      }
      c->keep_alive();
      if (!error.empty()) c.reset(), items_.clear(), lost(error);
    }
    if (c) {
      NdrWriter w;
      w.u32(group_).u32(0);
      c->release(sync_), c->release(manage_);
      c->call(server_, 7, w);
      c->release(server_);
    }
  }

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

  std::string connect(Remote& c) {
    if (const std::string e = open_server(p_, c, server_); !e.empty()) return e;
    const Reply s = c.call(server_, 6, {});
    if (!s.error.empty()) return s.error;
    NdrReader in = s.read();
    std::string vendor;
    if (in.ptr()) {
      read_time(in), read_time(in), read_time(in);
      in.u16(), in.u32(), in.u32();
      in.u16(), in.u16(), in.u16(), in.u16();
      vendor = in.unique_wstr();
    }
    NdrWriter w;
    w.wstr("FieldRack " + std::to_string(now_ms())).u32(1).u32(static_cast<uint32_t>(p_.poll_ms)).u32(1).ptr(false).ptr(false).u32(0).guid(iid::kItemMgt);
    const Reply r = c.call(server_, 3, w);
    if (!r.error.empty()) return r.error;
    in = r.read();
    group_ = in.u32();
    in.u32();
    const bool there = read_pointer(in, manage_);
    const uint32_t hr = in.u32();
    if (failed(hr) || !there) return "No group: " + error_text(failed(hr) ? hr : kUnexpected);
    if (!c.query(manage_, iid::kSyncIo, sync_)) return "This server can't be read directly";
    std::lock_guard<std::mutex> l(m_);
    vendor_ = vendor;
    return "";
  }

  // Hands the list to the server, after taking back the one before.
  std::string add_items(Remote& c, const std::vector<Signal>& list) {
    std::vector<uint32_t> old;
    for (const auto& i : items_)
      if (i.handle) old.push_back(i.handle);
    if (!old.empty()) {
      NdrWriter w;
      handles(w, old);
      if (const Reply r = c.call(manage_, 5, w); !r.error.empty()) return r.error;
    }
    std::vector<Item> items(list.size());
    for (size_t at = 0; at < list.size(); at += kBatch) {
      const size_t n = std::min(kBatch, list.size() - at);
      NdrWriter w;
      w.u32(static_cast<uint32_t>(n)).u32(static_cast<uint32_t>(n));
      for (size_t i = 0; i < n; ++i) w.ptr().ptr().u32(1).u32(static_cast<uint32_t>(at + i)).u32(0).ptr(false).u16(0).u16(0);
      for (size_t i = 0; i < n; ++i) w.wstr(std::string()).wstr(list[at + i].node.empty() ? list[at + i].name : list[at + i].node);
      const Reply r = c.call(manage_, 3, w);
      if (!r.error.empty()) return r.error;
      NdrReader in = r.read();
      if (in.ptr()) {
        if (in.count(20) != n) return "An unexpected answer";
        std::vector<bool> blob;
        for (size_t i = 0; i < n; ++i) {
          items[at + i].handle = in.u32();
          items[at + i].type = in.u16();
          in.u16(), in.u32(), in.u32();
          blob.push_back(in.ptr());
        }
        for (const bool b : blob)
          if (b) in.skip(in.count(1));
      }
      std::vector<uint32_t> errors;
      if (in.ptr()) errors = read_list(in);
      const uint32_t hr = in.u32();
      if (!in.ok()) return "An unexpected answer";
      for (size_t i = 0; i < n; ++i) {
        const uint32_t e = i < errors.size() ? errors[i] : hr;
        if (failed(e)) items[at + i] = {0, 0, error_text(e)};
      }
    }
    std::lock_guard<std::mutex> l(m_);
    items_ = std::move(items);
    return "";
  }

  static void handles(NdrWriter& w, const std::vector<uint32_t>& h) {
    w.u32(static_cast<uint32_t>(h.size())).u32(static_cast<uint32_t>(h.size()));
    for (const uint32_t x : h) w.u32(x);
  }

  std::string read(Remote& c, const std::vector<Signal>& list, unsigned version) {
    std::vector<Value> got(list.size());
    const int64_t t = now_ms();
    std::vector<size_t> good;
    for (size_t i = 0; i < list.size() && i < items_.size(); ++i) {
      if (items_[i].handle) good.push_back(i);
      else got[i].error = items_[i].error;
    }
    if (good.empty()) {  // still ask something, to see that the server is there
      if (const Reply r = c.call(server_, 6, {}); !r.error.empty()) return r.error;
    }
    for (size_t at = 0; at < good.size(); at += kBatch) {
      const size_t n = std::min(kBatch, good.size() - at);
      std::vector<uint32_t> h;
      for (size_t i = 0; i < n; ++i) h.push_back(items_[good[at + i]].handle);
      NdrWriter w;
      w.u16(1);  // the server's memory, which it keeps as fresh as our group asks
      handles(w, h);
      const Reply r = c.call(sync_, 3, w);
      if (!r.error.empty()) return r.error;
      NdrReader in = r.read();
      std::vector<uint16_t> quality;
      std::vector<Variant> values;
      if (in.ptr()) {
        if (in.count(20) != n) return "An unexpected answer";
        std::vector<bool> there;
        for (size_t i = 0; i < n; ++i) {
          in.u32();
          read_time(in);
          quality.push_back(in.u16());
          in.u16();
          there.push_back(in.ptr());
        }
        for (const bool b : there) values.push_back(b ? read_body(in) : Variant{});
      }
      std::vector<uint32_t> errors;
      if (in.ptr()) errors = read_list(in);
      const uint32_t hr = in.u32();
      if (!in.ok()) return "An answer that FieldRack can't read";
      if (failed(hr) && errors.empty()) return error_text(hr);
      for (size_t i = 0; i < n && i < values.size(); ++i) {
        Value& v = got[good[at + i]];
        const uint32_t e = i < errors.size() ? errors[i] : hr;
        if (failed(e)) {
          v.error = error_text(e);
        } else if ((quality[i] & 0xc0) == 0) {
          v.error = quality_text(quality[i]);
        } else {
          v.good = true;
          v.v = values[i].v;
          if (!values[i].number()) v.text = values[i].text;
        }
      }
    }
    std::vector<std::string> news;
    {
      std::lock_guard<std::mutex> l(m_);
      if (version != version_) return "";
      ++rounds_;
      last_ms_ = now_ms() - t;
      bad_ = static_cast<size_t>(std::count_if(got.begin(), got.end(), [](const Value& v) { return !v.good; }));
      for (size_t i = 0; i < got.size(); ++i)
        if (!got[i].good && got[i].error != values_[i].error) news.push_back(list[i].name + ": " + got[i].error);
      values_ = std::move(got);
    }
    for (size_t i = 0; i < news.size() && i < 10; ++i) log.add(news[i]);
    return "";
  }

  std::string write(Remote& c, const std::vector<Signal>& list, const Write& w) {
    if (w.index >= list.size() || w.index >= items_.size()) return "";
    const Signal& s = list[w.index];
    const Item& item = items_[w.index];
    Variant v;
    std::string failure;
    // The server's own type; a server that doesn't tell it gets the signal's type.
    if (!item.handle) failure = item.error;
    else if (!convert(w.v, item.type == kEmpty ? variant_type(s.type) : item.type, v)) failure = "this type can't be written";
    if (failure.empty()) {
      NdrWriter a;
      handles(a, {item.handle});
      write_variants(a, {v});
      const Reply r = c.call(sync_, 4, a);
      if (!r.error.empty()) return r.error;
      NdrReader in = r.read();
      std::vector<uint32_t> errors;
      if (in.ptr()) errors = read_list(in);
      const uint32_t hr = in.u32();
      const uint32_t e = !in.ok() ? kUnexpected : errors.empty() ? hr : errors[0];
      if (failed(e)) failure = error_text(e);
    }
    log.add(failure.empty() ? "Wrote " + s.name + " = " + (v.number() ? value_text(s, v.v) : v.text) : "Writing " + s.name + " failed: " + failure);
    std::lock_guard<std::mutex> l(m_);
    if (failure.empty()) ++sent_;
    return "";
  }

  static constexpr size_t kBatch = 100;
  Profile p_;
  mutable std::mutex m_;
  std::condition_variable wake_;
  std::vector<Value> values_;
  std::vector<Item> items_;
  std::deque<Write> queue_;
  std::thread thread_;
  net::TemporaryAddress address_;
  std::atomic<bool> running_{false}, writes_on_{false};
  bool connected_ = false;
  std::string problem_, vendor_;
  unsigned version_ = 0;
  size_t bad_ = 0;
  uint64_t rounds_ = 0, sent_ = 0, connects_ = 0;
  int64_t last_ms_ = 0;
  Ref server_, manage_, sync_;
  uint32_t group_ = 0;
};

// Looks through a server's items. A folder's ID is the way to it, one step per line.
class DaBrowser : public Browser {
 public:
  explicit DaBrowser(const Profile& p) : p_(p) {}
  ~DaBrowser() override {
    if (!c_ || !c_->connected()) return;
    if (properties_) c_->release(properties_);
    if (browse_) c_->release(browse_);
    c_->release(server_);
  }

  std::string open(const std::string& id, std::vector<BrowseItem>& out) override {
    if (const std::string e = take_address(p_, address_); !e.empty()) return e;
    for (int attempt = 0;; ++attempt) {
      std::string e = c_ && c_->connected() ? "" : connect();
      if (e.empty()) e = list(id, out);
      if (e.empty() || attempt || (c_ && c_->connected())) return e;
    }
  }

 private:
  std::string connect() {
    c_ = std::make_unique<Remote>();
    server_ = browse_ = properties_ = {};
    depth_ = 0;
    if (const std::string e = open_server(p_, *c_, server_); !e.empty()) return c_.reset(), e;
    if (!c_->query(server_, iid::kBrowse, browse_)) return "This server can't be searched. Type the item IDs by hand";
    if (!c_->query(server_, iid::kProperties, properties_)) properties_ = {};  // version 1.0
    const Reply r = c_->call(browse_, 3, {});
    if (!r.error.empty()) return r.error;
    flat_ = r.read().u16() == 2;
    return "";
  }

  std::string move(uint16_t way, const std::string& to) {
    NdrWriter w;
    w.u16(way).wstr(to);
    const Reply r = c_->call(browse_, 4, w);
    if (!r.error.empty()) return r.error;
    const uint32_t hr = r.read().u32();
    return failed(hr) ? error_text(hr) : "";
  }
  std::string names(uint16_t kind, std::vector<std::string>& out) {
    NdrWriter w;
    w.u16(kind).wstr(std::string()).u16(0).u32(0);
    const Reply r = c_->call(browse_, 5, w);
    if (!r.error.empty()) return r.error;
    NdrReader in = r.read();
    Ref list;
    const bool there = read_pointer(in, list);
    const uint32_t hr = in.u32();
    if (failed(hr)) return error_text(hr);
    if (!there) return "";
    const bool ok = read_strings(*c_, list, out, kMost);
    c_->release(list);
    return ok ? "" : "The list broke off";
  }

  std::string list(const std::string& id, std::vector<BrowseItem>& out) {
    out.clear();
    std::vector<std::string> branches, leaves;
    if (!flat_) {
      // Version 1.0 can't jump, so it goes up and down one by one.
      while (depth_ > 0) {
        if (const std::string e = move(1, ""); !e.empty()) return c_.reset(), e;
        --depth_;
      }
      for (size_t at = 0; at < id.size();) {
        const size_t end = std::min(id.find('\n', at), id.size());
        if (const std::string e = move(2, id.substr(at, end - at)); !e.empty()) return e;
        ++depth_;
        at = end + 1;
      }
      if (const std::string e = names(1, branches); !e.empty()) return e;
    }
    if (const std::string e = names(flat_ ? 3 : 2, leaves); !e.empty() && branches.empty()) return e;
    for (const auto& b : branches) {
      BrowseItem i;
      i.id = (id.empty() ? "" : id + "\n") + b;
      i.name = b;
      i.folder = true;
      out.push_back(i);
    }
    for (const auto& n : leaves) {
      if (out.size() >= kMost) break;
      BrowseItem i;
      i.id = i.name = n;
      i.value = true;
      NdrWriter w;
      w.wstr(n);
      const Reply r = c_->call(browse_, 6, w);
      if (!r.error.empty()) return r.error;
      NdrReader in = r.read();
      if (const std::string full = in.unique_wstr(); in.ok() && !full.empty() && !failed(in.u32())) i.id = full;
      out.push_back(i);
    }
    size_t looked = 0;
    for (auto& i : out)
      if (i.value && properties_ && ++looked <= kLook)
        if (const std::string e = details(i); !e.empty()) return e;
    return "";
  }

  // Type, value and access of one item.
  std::string details(BrowseItem& i) {
    NdrWriter w;
    w.wstr(i.id).u32(3).u32(3).u32(1).u32(2).u32(5);
    const Reply r = c_->call(properties_, 4, w);
    if (!r.error.empty()) return r.fault ? "" : r.error;
    NdrReader in = r.read();
    if (!in.ptr() || in.count(4) != 3) return "";
    bool there[3];
    for (bool& t : there) t = in.ptr();
    Variant v[3];
    for (int k = 0; k < 3; ++k)
      if (there[k] && in.ok()) v[k] = read_body(in);
    if (!in.ok()) return "";
    if (v[0].number()) signal_type(static_cast<uint16_t>(v[0].v), i.type);
    i.writable = v[2].number() && static_cast<int>(v[2].v) & 2;
    if (v[1].number()) {
      signal_type(v[1].type, i.type);
    }
    i.text = text_of(v[1]);
    return "";
  }

  static constexpr size_t kMost = 1000, kLook = 200;
  Profile p_;
  net::TemporaryAddress address_;
  std::unique_ptr<Remote> c_;
  Ref server_, browse_, properties_;
  bool flat_ = true;
  int depth_ = 0;
};

}  // namespace

std::unique_ptr<Engine> make_da_client(const Profile& p) { return std::make_unique<Client>(p); }
std::unique_ptr<Browser> make_browser(const Profile& p) { return std::make_unique<DaBrowser>(p); }

std::string programs(const Profile& p, std::vector<Program>& out) {
  net::TemporaryAddress address;
  if (const std::string e = take_address(p, address); !e.empty()) return e;
  uint32_t ip = 0;
  if (!host(p, ip)) return "Set the computer's IP address first";
  Remote c;
  std::vector<Ref> refs;
  if (const std::string e = c.activate(ip, account(p), kOpcEnum, {iid::kServerList}, refs, 5000); !e.empty())
    return e == hresult_text(kClassNotRegistered) ? "OPCEnum is not installed there. Type the server's class ID by hand" : e;
  if (!refs[0]) return "OPCEnum does not answer as expected";
  std::set<Guid> all;
  const std::vector<Guid> kinds = p.role == Role::AeClient ? std::vector<Guid>{kCategoryAe} : std::vector<Guid>{kCategoryDa1, kCategoryDa2, kCategoryDa3};
  std::string problem;
  for (const Guid& kind : kinds) {  // one by one: with several, a server would need all of them on some versions
    NdrWriter w;
    w.u32(1).u32(1).guid(kind).u32(0).u32(0);
    const Reply r = c.call(refs[0], 3, w);
    if (!r.error.empty()) return r.error;
    NdrReader in = r.read();
    Ref list;
    const bool there = read_pointer(in, list);
    if (const uint32_t hr = in.u32(); failed(hr)) problem = error_text(hr);
    std::vector<Guid> found;
    if (there && read_guids(c, list, found)) all.insert(found.begin(), found.end());
    if (there) c.release(list);
  }
  for (const Guid& g : all) {
    NdrWriter w;
    w.guid(g);
    Program x{guid_text(g), "", ""};
    if (const Reply r = c.call(refs[0], 4, w); r.error.empty()) {
      NdrReader in = r.read();
      x.prog_id = in.unique_wstr();
      x.name = in.unique_wstr();
    }
    out.push_back(x);
  }
  std::sort(out.begin(), out.end(), [](const Program& a, const Program& b) { return a.prog_id < b.prog_id; });
  c.release(refs[0]);
  return out.empty() ? problem.empty() ? "No OPC server of this kind there" : problem : "";
}

}  // namespace fieldrack::opcda
