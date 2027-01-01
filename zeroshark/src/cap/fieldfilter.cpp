// Display filters on decoded fields, in Wireshark's syntax (a subset): comparisons, contains,
// matches, membership, and/or/not, and protocol names on their own.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <regex>
#include <set>
#include <vector>

#include "cap/filter.h"

namespace zeroshark::cap {

namespace {

// Every field name the decoders fill in (see dissect.cpp and dissect_industrial.inc).
const char* const kFields[] = {
    "frame", "frame.len", "frame.cap_len", "frame.number",
    "eth.src", "eth.dst", "eth.addr", "eth.type", "vlan.id", "vlan.priority", "vlan.etype",
    "arp.opcode", "arp.src.hw_mac", "arp.src.proto_ipv4", "arp.dst.hw_mac", "arp.dst.proto_ipv4",
    "ip.src", "ip.dst", "ip.addr", "ip.ttl", "ip.proto", "ip.len", "ip.id", "ip.dsfield.dscp", "ip.flags.df", "ip.flags.mf",
    "ipv6.src", "ipv6.dst", "ipv6.addr", "ipv6.hlim", "ipv6.nxt", "icmp.type", "icmp.code",
    "tcp.srcport", "tcp.dstport", "tcp.port", "tcp.seq_raw", "tcp.ack_raw", "tcp.window_size_value", "tcp.flags",
    "tcp.flags.syn", "tcp.flags.ack", "tcp.flags.fin", "tcp.flags.reset", "tcp.flags.push", "tcp.len", "tcp.payload",
    "udp.srcport", "udp.dstport", "udp.port", "udp.length", "udp.payload",
    "dns.id", "dns.flags.response", "dns.flags.rcode", "dns.qry.name", "dns.qry.type",
    "http.request", "http.response", "http.request.method", "http.request.uri", "http.response.code", "http.host",
    "http.user_agent", "http.content_type", "http.server", "http.location", "http.cookie",
    "tls.handshake.extensions_server_name", "data", "data.data", "data.len",
    "mbtcp.trans_id", "mbtcp.unit_id", "mbtcp.len", "modbus.func_code", "modbus.request", "modbus.response",
    "modbus.exception_code", "modbus.reference_num", "modbus.word_cnt", "modbus.bit_cnt", "modbus.byte_cnt",
    "modbus.regval_uint16", "modbus.bitval", "modbus.data", "modbus.vendor_name", "modbus.product",
    "pn_rt.frame_id", "pn_rt.cycle_counter", "pn_rt.ds", "pn_rt.ds_state", "pn_rt.ds_datavalid", "pn_rt.ds_operate",
    "pn_rt.ds_ok", "pn_rt.transfer_status", "pn_rt.data_len", "pn_rt.data",
    "pn_dcp.service_id", "pn_dcp.service_type", "pn_dcp.xid", "pn_dcp.option", "pn_dcp.suboption", "pn_dcp.ip",
    "pn_dcp.suboption_ip_ip", "pn_dcp.name", "pn_dcp.suboption_device_nameofstation", "pn_dcp.type_of_station",
    "pn_dcp.alias_name", "pn_dcp.suboption_vendor_id", "pn_dcp.suboption_device_id", "pn_dcp.block_error",
    "pn_rta.pdu_type", "pn_io.alarm_type", "pn_io.slot_nr", "pn_io.subslot_nr", "pn_io.opnum", "pn_io.status",
    "pn_io.block_type", "pn_io.index", "pn_io.record_data_length", "pn_io.cminitiator_station_name",
    "pn_io.control_command", "pn_io.im_orderid", "dcerpc.pkt_type", "dcerpc.cn_seqnum",
    "opcua.transport.type", "opcua.transport.endpoint", "opcua.transport.scid", "opcua.transport.seq",
    "opcua.transport.rqid", "opcua.security.policy", "opcua.error", "opcua.service", "opcua.servicenodeid.numeric",
    "opcua.RequestHandle", "opcua.ServiceResult", "opcua.nodeid", "opcua.value", "opcua.UserName",
};

// Words that stand for a longer filter.
struct Macro {
  const char* word;
  const char* expr;
};
const Macro kMacros[] = {
    {"https", "tcp.port == 443"},
    {"smb", "tcp.port in {139 445}"},
    {"rdp", "tcp.port == 3389"},
    {"mqtt", "tcp.port in {1883 8883}"},
    {"broadcast", "eth.dst == ff:ff:ff:ff:ff:ff"},
    {"ssl", "tls"},
    {"bootp", "dhcp"},
    {"ipv4", "ip"},
    {"icmp6", "icmpv6"},
    {"modbus", "mbtcp"},
    {"pn_io", "pn_alarm or pn_cm"},
    {"pnio", "pn_alarm or pn_cm"},
    {"dcerpc", "pn_cm"},
    {"profinet", "pn_rt or pn_dcp or pn_ptcp or pn_alarm or pn_cm"},
    {"pn", "pn_rt or pn_dcp or pn_ptcp or pn_alarm or pn_cm"},
};

std::string lower(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool known_field(const std::string& f) {
  for (const char* k : kFields)
    if (f == k) return true;
  for (int i = 1; i < static_cast<int>(Proto::Count); ++i)
    if (f == proto_filter_name(static_cast<Proto>(i))) return true;
  return false;
}

enum class Op { Exists, Eq, Ne, Gt, Lt, Ge, Le, Contains, Matches };

struct Literal {
  std::string text;          // as typed (without quotes)
  bool quoted = false;
  bool is_num = false;
  int64_t num = 0;
  std::vector<uint8_t> raw;  // bytes to look for in byte fields
  bool is_cidr = false;
  uint32_t net = 0, mask = 0;
  std::shared_ptr<std::regex> re;
};

}  // namespace

struct FieldExpr {
  enum class T { And, Or, Not, Test } t = T::Test;
  std::shared_ptr<const FieldExpr> a, b;
  std::string field;
  Op op = Op::Exists;
  std::vector<Literal> values;  // several for "in {...}"
};

namespace {

struct Tok {
  enum K { Word, Str, Sym, End } k = End;
  std::string s;
};

bool parse_ipv4(const std::string& s, uint32_t& out) {
  unsigned a, b, c, d;
  char tail;
  if (std::sscanf(s.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) != 4) return false;
  if (a > 255 || b > 255 || c > 255 || d > 255) return false;
  out = a << 24 | b << 16 | c << 8 | d;
  return true;
}

// "01:02:0a", "01-02-0a", "0102 0a" (pairs of hex digits with separators) or "0x..." digits.
bool parse_bytes(const std::string& s, std::vector<uint8_t>& out) {
  std::string h;
  for (char c : s) {
    if (c == ':' || c == '-' || c == '.') continue;
    if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
    h += c;
  }
  if (h.empty() || h.size() % 2) return false;
  // A lone pair without separators is more likely a number ("10"); only accept separated bytes.
  if (s.find_first_of(":-.") == std::string::npos) return false;
  out.clear();
  for (size_t i = 0; i < h.size(); i += 2) out.push_back(static_cast<uint8_t>(std::strtoul(h.substr(i, 2).c_str(), nullptr, 16)));
  return true;
}

class Parser {
 public:
  explicit Parser(const std::string& s) : s_(s) { next(); }

  std::shared_ptr<FieldExpr> parse(std::string& err, int depth = 0) {
    depth_ = depth;
    auto e = parse_or();
    if (!e) {
      err = err_.empty() ? "not a display filter" : err_;
      return nullptr;
    }
    if (tok_.k != Tok::End) {
      err = "unexpected \"" + tok_.s + "\"";
      return nullptr;
    }
    return e;
  }

 private:
  void next() {
    while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    tok_ = Tok{};
    if (i_ >= s_.size()) return;
    const char c = s_[i_];
    if (c == '"') {
      std::string v;
      ++i_;
      while (i_ < s_.size() && s_[i_] != '"') {
        if (s_[i_] == '\\' && i_ + 1 < s_.size()) {
          const char n = s_[i_ + 1];
          if (n == 'x' && i_ + 3 < s_.size()) {
            v += static_cast<char>(std::strtoul(s_.substr(i_ + 2, 2).c_str(), nullptr, 16));
            i_ += 4;
            continue;
          }
          v += n == 'n' ? '\n' : n == 'r' ? '\r' : n == 't' ? '\t' : n;
          i_ += 2;
          continue;
        }
        v += s_[i_++];
      }
      if (i_ >= s_.size()) {
        err_ = "a quote is not closed";
        tok_ = {Tok::Sym, "\""};
        bad_ = true;
        return;
      }
      ++i_;
      tok_ = {Tok::Str, v};
      return;
    }
    static const char* const kTwo[] = {"&&", "||", "==", "!=", ">=", "<="};
    for (const char* t : kTwo)
      if (s_.compare(i_, 2, t) == 0) {
        tok_ = {Tok::Sym, t};
        i_ += 2;
        return;
      }
    if (std::strchr("()!<>~{},", c)) {
      tok_ = {Tok::Sym, std::string(1, c)};
      ++i_;
      return;
    }
    size_t j = i_;
    while (j < s_.size() && !std::isspace(static_cast<unsigned char>(s_[j])) && !std::strchr("()!=<>&|~\"{},", s_[j])) ++j;
    if (j == i_) {
      tok_ = {Tok::Sym, std::string(1, c)};
      ++i_;
      return;
    }
    tok_ = {Tok::Word, s_.substr(i_, j - i_)};
    i_ = j;
  }

  bool is(const char* sym) const { return tok_.k == Tok::Sym && tok_.s == sym; }
  bool word(const char* w) const { return tok_.k == Tok::Word && lower(tok_.s) == w; }

  std::shared_ptr<FieldExpr> parse_or() {
    auto l = parse_and();
    while (l && (is("||") || word("or"))) {
      next();
      auto r = parse_and();
      if (!r) return nullptr;
      auto n = std::make_shared<FieldExpr>();
      n->t = FieldExpr::T::Or;
      n->a = l;
      n->b = r;
      l = n;
    }
    return l;
  }

  std::shared_ptr<FieldExpr> parse_and() {
    auto l = parse_unary();
    while (l && (is("&&") || word("and"))) {
      next();
      auto r = parse_unary();
      if (!r) return nullptr;
      auto n = std::make_shared<FieldExpr>();
      n->t = FieldExpr::T::And;
      n->a = l;
      n->b = r;
      l = n;
    }
    return l;
  }

  std::shared_ptr<FieldExpr> parse_unary() {
    if (bad_) return nullptr;
    if (is("!") || word("not")) {
      next();
      auto e = parse_unary();
      if (!e) return nullptr;
      auto n = std::make_shared<FieldExpr>();
      n->t = FieldExpr::T::Not;
      n->a = e;
      return n;
    }
    if (is("(")) {
      next();
      auto e = parse_or();
      if (!e) return nullptr;
      if (!is(")")) {
        err_ = "a bracket is not closed";
        return nullptr;
      }
      next();
      return e;
    }
    return parse_test();
  }

  std::shared_ptr<FieldExpr> parse_test() {
    if (tok_.k != Tok::Word) {
      err_ = tok_.k == Tok::End ? "the filter ends too early" : "unexpected \"" + tok_.s + "\"";
      return nullptr;
    }
    const std::string f = lower(tok_.s);
    for (const auto& m : kMacros)
      if (f == m.word && depth_ < 4) {
        next();
        Parser sub(m.expr);
        std::string e;
        auto n = sub.parse(e, depth_ + 1);
        if (!n) err_ = e;
        return n;
      }
    if (!known_field(f)) {
      err_ = "unknown field \"" + tok_.s + "\"";
      return nullptr;
    }
    next();
    auto n = std::make_shared<FieldExpr>();
    n->field = f;
    Op op = Op::Exists;
    if (is("==") || word("eq")) op = Op::Eq;
    else if (is("!=") || word("ne")) op = Op::Ne;
    else if (is(">") || word("gt")) op = Op::Gt;
    else if (is("<") || word("lt")) op = Op::Lt;
    else if (is(">=") || word("ge")) op = Op::Ge;
    else if (is("<=") || word("le")) op = Op::Le;
    else if (word("contains")) op = Op::Contains;
    else if (is("~") || word("matches")) op = Op::Matches;
    else if (word("in")) {
      next();
      if (!is("{")) {
        err_ = "\"in\" needs a list in { }";
        return nullptr;
      }
      next();
      while (!is("}")) {
        if (is(",")) {
          next();
          continue;
        }
        Literal l;
        if (!literal(l, Op::Eq)) return nullptr;
        n->values.push_back(std::move(l));
      }
      next();
      if (n->values.empty()) {
        err_ = "the list is empty";
        return nullptr;
      }
      n->op = Op::Eq;
      return n;
    }
    if (op == Op::Exists) return n;
    next();
    Literal l;
    if (!literal(l, op)) return nullptr;
    n->op = op;
    n->values.push_back(std::move(l));
    return n;
  }

  bool literal(Literal& l, Op op) {
    if (tok_.k != Tok::Word && tok_.k != Tok::Str) {
      err_ = "a value is missing";
      return false;
    }
    l.text = tok_.s;
    l.quoted = tok_.k == Tok::Str;
    next();
    if (!l.quoted) {
      const std::string t = lower(l.text);
      char* end = nullptr;
      const long long v = std::strtoll(t.c_str(), &end, 0);
      if (end && *end == 0 && !t.empty()) {
        l.is_num = true;
        l.num = v;
      } else if (t == "true" || t == "false") {
        l.is_num = true;
        l.num = t == "true";
      }
      const size_t slash = t.find('/');
      uint32_t ip = 0;
      if (slash != std::string::npos && parse_ipv4(t.substr(0, slash), ip)) {
        const int bits = std::atoi(t.c_str() + slash + 1);
        if (bits >= 0 && bits <= 32) {
          l.is_cidr = true;
          l.mask = bits == 0 ? 0 : 0xFFFFFFFFu << (32 - bits);
          l.net = ip & l.mask;
        }
      }
      if (!parse_bytes(t, l.raw)) l.raw.assign(l.text.begin(), l.text.end());
      // MAC addresses are kept as "aa:bb:..." text by the decoder.
      if (t.size() == 17 && (t[2] == ':' || t[2] == '-')) {
        l.text = t;
        std::replace(l.text.begin(), l.text.end(), '-', ':');
      }
    } else {
      l.raw.assign(l.text.begin(), l.text.end());
    }
    if (op == Op::Matches) {
      try {
        l.re = std::make_shared<std::regex>(l.text, std::regex::icase | std::regex::ECMAScript);
      } catch (const std::regex_error&) {
        err_ = "the pattern after \"matches\" is not valid";
        return false;
      }
    }
    return true;
  }

  const std::string s_;
  size_t i_ = 0;
  Tok tok_;
  std::string err_;
  bool bad_ = false;
  int depth_ = 0;
};

bool equal_icase(const std::string& a, const std::string& b) {
  return a.size() == b.size() &&
         std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
}

bool contains_icase(const std::string& hay, const std::string& needle) {
  if (needle.empty()) return true;
  auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(), [](char x, char y) {
    return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
  });
  return it != hay.end();
}

// One field value against one literal.
bool test_one(const Value& v, Op op, const Literal& l, const uint8_t* frame, size_t caplen) {
  const bool raw_field = v.text.empty() && v.len > 0;
  const uint8_t* rb = frame + std::min<size_t>(v.off, caplen);
  const size_t rl = std::min<size_t>(v.len, caplen - std::min<size_t>(v.off, caplen));
  switch (op) {
    case Op::Exists: return true;
    case Op::Contains:
      if (raw_field) return !l.raw.empty() && std::search(rb, rb + rl, l.raw.begin(), l.raw.end()) != rb + rl;
      return contains_icase(v.text, l.text);
    case Op::Matches: {
      if (!l.re) return false;
      const std::string hay = raw_field ? std::string(reinterpret_cast<const char*>(rb), rl) : v.text;
      return std::regex_search(hay, *l.re);
    }
    default: break;
  }
  int cmp;
  if (v.is_num && l.is_num) {
    cmp = v.num < l.num ? -1 : v.num > l.num ? 1 : 0;
  } else if (l.is_cidr) {
    uint32_t ip = 0;
    if (!parse_ipv4(v.text, ip)) return false;
    cmp = (ip & l.mask) == l.net ? 0 : 1;
    if (op != Op::Eq && op != Op::Ne) return false;
  } else if (raw_field) {
    const bool same = rl == l.raw.size() && std::equal(rb, rb + rl, l.raw.begin());
    if (op == Op::Eq) return same;
    if (op == Op::Ne) return !same;
    return false;
  } else if (v.is_num) {
    return false;  // a number field against text that is not a number
  } else {
    if (equal_icase(v.text, l.text)) cmp = 0;
    else cmp = lower(v.text) < lower(l.text) ? -1 : 1;
  }
  switch (op) {
    case Op::Eq: return cmp == 0;
    case Op::Ne: return cmp != 0;
    case Op::Gt: return cmp > 0;
    case Op::Lt: return cmp < 0;
    case Op::Ge: return cmp >= 0;
    case Op::Le: return cmp <= 0;
    default: return false;
  }
}

bool eval(const FieldExpr& e, const Dissection& d, uint64_t number, const uint8_t* frame, size_t caplen) {
  switch (e.t) {
    case FieldExpr::T::And: return eval(*e.a, d, number, frame, caplen) && eval(*e.b, d, number, frame, caplen);
    case FieldExpr::T::Or: return eval(*e.a, d, number, frame, caplen) || eval(*e.b, d, number, frame, caplen);
    case FieldExpr::T::Not: return !eval(*e.a, d, number, frame, caplen);
    case FieldExpr::T::Test: break;
  }
  if (e.field == "frame.number") {
    Value v;
    v.is_num = true;
    v.num = static_cast<int64_t>(number);
    v.text = std::to_string(number);
    if (e.op == Op::Exists) return true;
    if (e.op == Op::Ne) return !test_one(v, Op::Eq, e.values[0], frame, caplen);
    for (const auto& l : e.values)
      if (test_one(v, e.op, l, frame, caplen)) return true;
    return false;
  }
  if (e.op == Op::Exists) {
    for (Proto p : d.stack)
      if (e.field == proto_filter_name(p)) return true;
    for (const auto& v : d.values)
      if (v.name == e.field) return true;
    return false;
  }
  // "!=" is true when the field is there and no occurrence is equal (Wireshark's "!==" / "~=").
  if (e.op == Op::Ne) {
    bool any = false;
    for (const auto& v : d.values) {
      if (v.name != e.field) continue;
      any = true;
      for (const auto& l : e.values)
        if (test_one(v, Op::Eq, l, frame, caplen)) return false;
    }
    return any;
  }
  for (const auto& v : d.values) {
    if (v.name != e.field) continue;
    for (const auto& l : e.values)
      if (test_one(v, e.op, l, frame, caplen)) return true;
  }
  return false;
}

}  // namespace

std::shared_ptr<const FieldExpr> parse_field_filter(const std::string& expr, std::string& error) {
  Parser p(expr);
  return p.parse(error);
}

bool match_fields(const FieldExpr& e, const Dissection& d, uint64_t number, const uint8_t* frame, size_t caplen) {
  static const uint8_t kNone = 0;
  return eval(e, d, number, frame ? frame : &kNone, frame ? caplen : 0);
}

}  // namespace zeroshark::cap
