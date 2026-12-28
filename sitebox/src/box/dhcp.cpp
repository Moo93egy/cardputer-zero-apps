#include "box/dhcp.h"

#include <algorithm>
#include <cstring>

#include "core/log.h"

namespace sitebox {
using nlohmann::json;
using namespace net;
namespace {
#include "box/makers.inc"

enum : uint8_t { kBootp = 0, kDiscover = 1, kOffer, kRequest, kDecline, kAck, kNak, kRelease, kInform };
constexpr uint32_t kCookie = 0x63825363;
constexpr uint32_t kEverybody = 0xFFFFFFFFu;
constexpr int64_t kLookMs = 400, kOfferMs = 60000, kTakenMs = 600000, kCheckedMs = 60000;

std::string printable(const std::string& s, size_t most) {
  std::string o;
  for (const char c : s) if (static_cast<unsigned char>(c) >= 32 && static_cast<unsigned char>(c) < 127 && o.size() < most) o += c;
  return o;
}
void option(std::string& o, uint8_t code, const std::string& data) {
  if (data.empty() || data.size() > 255) return;
  o += static_cast<char>(code), o += static_cast<char>(data.size()), o += data;
}
std::string bytes(uint32_t v) {
  std::string s;
  put32(s, v);
  return s;
}
}  // namespace

std::string maker_of(const std::string& mac) {
  uint8_t m[6];
  if (!mac_to_bytes(mac, m)) return "";
  const uint32_t p = static_cast<uint32_t>(m[0]) << 16 | static_cast<uint32_t>(m[1]) << 8 | m[2];
  const auto* e = std::lower_bound(std::begin(kPrefixes), std::end(kPrefixes), p, [](const auto& a, uint32_t v) { return a.prefix < v; });
  return e != std::end(kPrefixes) && e->prefix == p ? kMakers[e->maker] : "";
}

void Dhcp::configure(const Config& c, uint32_t own, int prefix) {
  if (own != own_ || prefix != prefix_) {
    taken_.clear(), checked_.clear(), waiting_.clear();
    if (own_) for (auto& [mac, e] : entries_) e.until = 0, e.acked = false;  // another network
  }
  config_ = c, own_ = own, prefix_ = prefix, range_ = range_of(c, own, prefix);
  full_ = false;
}

bool Dhcp::parse(const uint8_t* p, size_t n, Request& r) const {
  // op 1: a question; htype 1, hlen 6: Ethernet.
  if (n < 236 || p[0] != 1 || p[1] != 1 || p[2] != 6) return false;
  if (get32(p + 24) != 0) return false;  // through a relay, so not from this cable
  r.xid = get32(p + 4), r.flags = get16(p + 10), r.client = get32(p + 12);
  r.chaddr.assign(reinterpret_cast<const char*>(p + 28), 16);
  r.mac = mac_from_text(mac_to_text(p + 28));
  if (r.mac.empty()) return false;
  if (n < 240 || get32(p + 236) != kCookie) return true;  // plain BOOTP
  uint8_t overload = 0;
  const auto read = [&](size_t at, size_t end) {
    while (at < end && p[at] != 255) {
      const uint8_t code = p[at++];
      if (code == 0) continue;
      if (at >= end) return;
      const size_t len = p[at++];
      if (at + len > end) return;
      const uint8_t* d = p + at;
      const std::string text(reinterpret_cast<const char*>(d), len);
      switch (code) {
        case 12: r.name = printable(text, 40); break;
        case 50: if (len == 4) r.asked = get32(d); break;
        case 52: if (len == 1) overload = d[0]; break;
        case 53: if (len == 1) r.type = d[0]; break;
        case 54: if (len == 4) r.server = get32(d); break;
        case 55: r.wants = text, r.has_wants = true; break;
        case 60: r.vendor = printable(text, 60); break;
        case 82: r.relay = text; break;
        default: break;
      }
      at += len;
    }
  };
  read(240, n);
  if (overload & 1) read(108, 236);
  if (overload & 2) read(44, 108);
  return true;
}

const Device* Dhcp::known(const std::string& mac) const {
  for (const auto& d : config_.devices) if (d.mac == mac) return &d;
  return nullptr;
}

// May this device have this address?
bool Dhcp::usable(uint32_t ip, const std::string& mac, int64_t now) const {
  if (!in_network(ip) || ip == own_) return false;
  uint32_t v = 0;
  for (const auto& d : config_.devices) if (!d.ip.empty() && ip_from_text(d.ip, v) && v == ip && d.mac != mac) return false;
  for (const auto& [m, e] : entries_) if (m != mac && e.ip == ip && e.until > now) return false;
  const auto t = taken_.find(ip);
  return t == taken_.end() || t->second <= now;
}

uint32_t Dhcp::choose(const Request& r, int64_t now) const {
  uint32_t ip = 0;
  if (const Device* d = known(r.mac); d && ip_from_text(d->ip, ip)) return usable(ip, r.mac, now) ? ip : 0;
  const auto in_range = [&](uint32_t a) { return a >= range_.first && a <= range_.last && usable(a, r.mac, now); };
  if (const auto e = entries_.find(r.mac); e != entries_.end() && e->second.ip && in_range(e->second.ip)) return e->second.ip;
  if (r.asked && in_range(r.asked)) return r.asked;
  // First an address nobody had, then the one that was not used for the longest time.
  uint32_t oldest = 0;
  int64_t oldest_seen = 0;
  for (uint32_t a = range_.first; a <= range_.last && a - range_.first < 65536; ++a) {
    if (!in_range(a)) continue;
    const auto had = std::find_if(entries_.begin(), entries_.end(), [&](const auto& e) { return e.second.ip == a; });
    if (had == entries_.end()) return a;
    if (!oldest || had->second.seen < oldest_seen) oldest = a, oldest_seen = had->second.seen;
  }
  return oldest;
}

void Dhcp::packet(const uint8_t* p, size_t n, int64_t now, int64_t unix_now) {
  Request r;
  if (!own_ || !parse(p, n, r)) return;
  if (r.type == kOffer || r.type == kAck || r.type == kNak || r.type > kInform) return;
  const bool is_new = !entries_.count(r.mac);
  remember_limit();
  Entry& e = entries_[r.mac];
  e.seen = unix_now, e.bootp = r.type == kBootp;
  if (!r.name.empty()) e.name = r.name;
  if (!r.vendor.empty()) e.vendor = r.vendor;
  if (is_new) log::info("dhcp: new device %s %s", r.mac.c_str(), r.name.c_str());
  uint32_t set = 0;
  const Device* d = known(r.mac);
  if (d) ip_from_text(d->ip, set);

  switch (r.type) {
    case kBootp:
      // BOOTP has no end: a device keeps its address for ever. So it gets one only when a person chose it.
      if (set && usable(set, r.mac, now)) offer(r, now, 0);
      break;
    case kDiscover:
      offer(r, now, 0);
      break;
    case kRequest: {
      if (r.server && r.server != own_) {
        // It took another server's offer.
        if (!e.acked) e.ip = 0, e.until = 0;
        waiting_.erase(r.mac);
        if (other_server) other_server();
        break;
      }
      const uint32_t want = r.client ? r.client : r.asked;
      const bool ours = want && (set ? want == set : (want >= range_.first && want <= range_.last) || want == e.ip) && usable(want, r.mac, now);
      if (ours) give(r, want, now);
      else {
        e.ip = 0, e.until = 0, e.acked = false;
        reply(r, kNak, 0);
      }
      break;
    }
    case kDecline:
      if (r.asked && r.asked == e.ip) {
        taken_[r.asked] = now + kTakenMs, checked_.erase(r.asked);
        e.problem = "it says that another machine has " + ip_to_text(r.asked);
        e.ip = 0, e.until = 0, e.acked = false;
      }
      break;
    case kRelease:
      if (r.client == e.ip) e.until = 0, e.acked = false;
      break;
    case kInform:
      if (r.client) reply(r, kAck, 0);
      break;
    default: break;
  }
}

// Before an address is offered, the Zero looks whether a machine with a fixed address already has it.
void Dhcp::offer(const Request& r, int64_t now, int tries) {
  Entry& e = entries_[r.mac];
  if (tries == 0 && waiting_.count(r.mac) && waiting_[r.mac].r.xid == r.xid) return;  // it asks again while we look
  const uint32_t ip = choose(r, now);
  full_ = false;
  if (!ip) {
    const Device* d = known(r.mac);
    if (d && !d->ip.empty()) e.problem = d->ip + " is in use by another machine";
    else e.problem = "no free address is left", full_ = true;
    return;
  }
  const auto c = checked_.find(ip);
  const bool sure = (e.ip == ip && e.until > now) || (c != checked_.end() && c->second > now);
  if (!sure && poke) {
    poke(ip);
    waiting_[r.mac] = {r, ip, now + kLookMs, tries};
    return;
  }
  if (r.type == kBootp) return give(r, ip, now);
  if (e.ip != ip) e.acked = false;
  e.ip = ip, e.problem.clear();
  if (!e.acked) e.until = now + kOfferMs;
  reply(r, kOffer, ip);
}

void Dhcp::tick(int64_t now, int64_t unix_now) {
  (void)unix_now;
  std::vector<Waiting> due;
  for (auto it = waiting_.begin(); it != waiting_.end();) {
    if (it->second.due > now) ++it;
    else due.push_back(std::move(it->second)), it = waiting_.erase(it);
  }
  if (due.empty()) return;
  const auto there = neighbours ? neighbours() : std::map<uint32_t, std::string>{};
  for (const auto& w : due) {
    const auto who = there.find(w.ip);
    if (who != there.end() && who->second != w.r.mac) {
      log::warn("dhcp: %s is used by %s", ip_to_text(w.ip).c_str(), who->second.c_str());
      taken_[w.ip] = now + kTakenMs;
      const Device* d = known(w.r.mac);
      if (d && !d->ip.empty()) entries_[w.r.mac].problem = d->ip + " is in use by " + who->second;
      else if (w.tries < 20) offer(w.r, now, w.tries + 1);
      continue;
    }
    checked_[w.ip] = now + kCheckedMs;
    offer(w.r, now, w.tries + 1);
  }
}

void Dhcp::give(const Request& r, uint32_t ip, int64_t now) {
  Entry& e = entries_[r.mac];
  const bool fresh = e.ip != ip || !e.acked;
  e.ip = ip, e.acked = true, e.problem.clear();
  // Half a minute more than the device is told, for one that is late.
  e.until = r.type == kBootp ? INT64_MAX : now + (config_.lease + 30) * 1000LL;
  reply(r, r.type == kBootp ? static_cast<uint8_t>(kBootp) : static_cast<uint8_t>(kAck), ip);
  if (fresh) {
    log::info("dhcp: %s has %s", r.mac.c_str(), ip_to_text(ip).c_str());
    if (changed) changed();
  }
}

void Dhcp::reply(const Request& r, uint8_t type, uint32_t ip) {
  const auto wants = [&](uint8_t code) { return !r.has_wants || r.wants.find(static_cast<char>(code)) != std::string::npos; };
  const bool boot = type != kNak && links.tftp && !config_.bootfile.empty();
  std::string p;
  p += '\2', p += '\1', p += '\6', p += '\0';
  put32(p, r.xid), put16(p, 0), put16(p, r.flags);
  put32(p, type == kAck ? r.client : 0), put32(p, ip), put32(p, boot ? own_ : 0), put32(p, 0);
  p += r.chaddr;
  std::string sname(64, '\0'), file(128, '\0');
  if (boot) file.replace(0, config_.bootfile.size(), config_.bootfile);
  p += sname + file;
  put32(p, kCookie);
  if (type != kBootp) option(p, 53, std::string(1, static_cast<char>(type))), option(p, 54, bytes(own_));
  if (type != kNak) {
    if (type != kBootp && ip) option(p, 51, bytes(static_cast<uint32_t>(config_.lease))), option(p, 58, bytes(static_cast<uint32_t>(config_.lease / 2))), option(p, 59, bytes(static_cast<uint32_t>(config_.lease * 7 / 8)));
    option(p, 1, bytes(mask_of(prefix_)));
    uint32_t v = 0;
    if (wants(3) && ip_from_text(config_.router, v)) option(p, 3, bytes(v));
    if (wants(6) && ip_from_text(config_.dns, v)) option(p, 6, bytes(v));
    if (wants(28)) option(p, 28, bytes(own_ | ~mask_of(prefix_)));
    if (links.log && wants(7)) option(p, 7, bytes(own_));
    if (links.time && wants(42)) option(p, 42, bytes(own_));
    if (boot && wants(66)) option(p, 66, ip_to_text(own_));
    if (boot && wants(67)) option(p, 67, config_.bootfile);
    if (boot && r.has_wants && wants(150)) option(p, 150, bytes(own_));
  }
  option(p, 82, r.relay);  // goes back as it came (RFC 3046)
  p += '\xFF';
  if (p.size() < 300) p.resize(300, '\0');
  if (send) send(p, type != kNak && r.client ? r.client : kEverybody);
}

void Dhcp::forget(const std::string& mac) {
  entries_.erase(mac), waiting_.erase(mac);
  if (changed) changed();
}

void Dhcp::remember_limit() {
  if (entries_.size() < 1000) return;
  // Somebody makes hardware addresses up. The oldest one without an address goes.
  auto oldest = entries_.end();
  for (auto it = entries_.begin(); it != entries_.end(); ++it)
    if (!it->second.acked && !waiting_.count(it->first) && (oldest == entries_.end() || it->second.seen < oldest->second.seen)) oldest = it;
  entries_.erase(oldest == entries_.end() ? entries_.begin() : oldest);
}

int Dhcp::active(int64_t now) const {
  return static_cast<int>(std::count_if(entries_.begin(), entries_.end(), [&](const auto& e) { return e.second.acked && e.second.until > now; }));
}

json Dhcp::devices(int64_t now) const {
  json out = json::array();
  const auto add = [&](const std::string& mac, const Entry& e, const Device* d) {
    const bool has = e.acked && e.until > now;
    const std::string state = !e.problem.empty() ? "problem" : has ? "has" : e.seen && e.bootp && (!d || d->ip.empty()) ? "asks" : e.seen && e.ip && !e.acked && e.until > now ? "offered" : "away";
    out.push_back({{"mac", mac}, {"name", d && !d->name.empty() ? d->name : e.name}, {"own_name", e.name}, {"vendor", e.vendor}, {"maker", maker_of(mac)},
                   {"ip", has || !d || d->ip.empty() ? (e.ip ? ip_to_text(e.ip) : "") : d->ip}, {"set", d ? d->ip : ""}, {"listed", d != nullptr},
                   {"state", state}, {"problem", e.problem}, {"bootp", e.bootp}, {"seen", e.seen}});
  };
  for (const auto& [mac, e] : entries_) add(mac, e, known(mac));
  for (const auto& d : config_.devices) if (!entries_.count(d.mac)) add(d.mac, {}, &d);
  return out;
}

json Dhcp::save() const {
  json out = json::array();
  for (const auto& [mac, e] : entries_) if (e.ip) out.push_back({{"mac", mac}, {"ip", ip_to_text(e.ip)}, {"name", e.name}, {"vendor", e.vendor}, {"seen", e.seen}});
  return out;
}

void Dhcp::load(const json& j) {
  if (!j.is_array()) return;
  for (const auto& d : j) {
    if (!d.is_object() || entries_.size() >= 1000) continue;
    const std::string mac = mac_from_text(d.value("mac", ""));
    Entry e;
    if (mac.empty() || !ip_from_text(d.value("ip", ""), e.ip)) continue;
    e.name = d.value("name", ""), e.vendor = d.value("vendor", ""), e.seen = d.value("seen", int64_t{0});
    entries_[mac] = e;
  }
}

}  // namespace sitebox
