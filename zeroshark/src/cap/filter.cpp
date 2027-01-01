#include "cap/filter.h"

#include <pcap/pcap.h>

#include <cctype>
#include <regex>
#include <vector>

namespace zeroshark::cap {

namespace {

struct Alias {
  const char* word;
  const char* bpf;
};

const Alias kAliases[] = {
    {"dns", "port 53"},
    {"mdns", "udp port 5353"},
    {"llmnr", "udp port 5355"},
    {"http", "tcp port 80 or tcp port 8080 or tcp port 8000"},
    {"tls", "tcp port 443 or tcp port 8443 or tcp port 993 or tcp port 995 or tcp port 465"},
    {"https", "tcp port 443"},
    {"ssl", "tcp port 443"},
    {"dhcp", "udp port 67 or udp port 68"},
    {"bootp", "udp port 67 or udp port 68"},
    {"dhcpv6", "udp port 546 or udp port 547"},
    {"ntp", "udp port 123"},
    {"ssh", "tcp port 22"},
    {"quic", "udp port 443"},
    {"ssdp", "udp port 1900"},
    {"snmp", "udp port 161 or udp port 162"},
    {"syslog", "port 514"},
    {"nbns", "udp port 137"},
    {"smb", "tcp port 445 or tcp port 139"},
    {"rdp", "tcp port 3389"},
    {"mqtt", "tcp port 1883 or tcp port 8883"},
    {"lldp", "ether proto 0x88cc"},
    {"eapol", "ether proto 0x888e"},
    {"stp", "ether dst 01:80:c2:00:00:00"},
    {"ipv4", "ip"},
    {"ipv6", "ip6"},
    {"icmpv6", "icmp6"},
    {"vlan", "vlan"},
    {"broadcast", "broadcast"},
};

std::string lower(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

}  // namespace

std::string to_bpf(const std::string& in) {
  std::string s = in;
  // Wireshark-style field tests first.
  struct Rule {
    std::regex re;
    const char* fmt;
  };
  static const std::vector<Rule> rules = [] {
    std::vector<Rule> r;
    const auto add = [&r](const char* field, const char* f) {
      r.push_back({std::regex(std::string("\\b") + field + "\\s*==\\s*([^\\s()&|!]+)", std::regex::icase), f});
    };
    add("ip\\.addr", "host $1");
    add("ip\\.src", "src host $1");
    add("ip\\.dst", "dst host $1");
    add("ipv6\\.addr", "ip6 host $1");
    add("ipv6\\.src", "ip6 src host $1");
    add("ipv6\\.dst", "ip6 dst host $1");
    add("eth\\.addr", "ether host $1");
    add("eth\\.src", "ether src $1");
    add("eth\\.dst", "ether dst $1");
    add("tcp\\.port", "tcp port $1");
    add("udp\\.port", "udp port $1");
    add("tcp\\.srcport", "tcp src port $1");
    add("tcp\\.dstport", "tcp dst port $1");
    add("udp\\.srcport", "udp src port $1");
    add("udp\\.dstport", "udp dst port $1");
    add("vlan\\.id", "vlan $1");
    r.push_back({std::regex("\\bframe\\.len\\s*(>=|<=|>|<|==)\\s*(\\d+)", std::regex::icase), "len $1 $2"});
    r.push_back({std::regex("\\btcp\\.flags\\.syn\\s*==\\s*1", std::regex::icase), "tcp[tcpflags] & tcp-syn != 0"});
    r.push_back({std::regex("\\btcp\\.flags\\.reset\\s*==\\s*1", std::regex::icase), "tcp[tcpflags] & tcp-rst != 0"});
    return r;
  }();
  for (const auto& r : rules) s = std::regex_replace(s, r.re, r.fmt);
  s = std::regex_replace(s, std::regex("\\blen ==\\s"), "len = ");

  // Then protocol words, one token at a time (only outside things like "ether proto" or "port").
  std::string out;
  std::string prev;
  size_t i = 0;
  while (i < s.size()) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (std::isalnum(c) || c == '_' || c == '.' || c == ':' || c == '-') {
      size_t j = i;
      while (j < s.size() && (std::isalnum(static_cast<unsigned char>(s[j])) || s[j] == '_' || s[j] == '.' ||
                              s[j] == ':' || s[j] == '-'))
        ++j;
      const std::string word = s.substr(i, j - i);
      const std::string lw = lower(word);
      const char* rep = nullptr;
      if (prev != "proto" && prev != "port" && prev != "host" && prev != "net") {
        for (const auto& a : kAliases)
          if (lw == a.word) rep = a.bpf;
      }
      if (rep) out += std::string("(") + rep + ")";
      else out += word;
      prev = lw;
      i = j;
    } else {
      out += s[i];
      if (!std::isspace(c)) prev.clear();
      ++i;
    }
  }
  // Trim.
  const size_t b = out.find_first_not_of(" \t");
  const size_t e = out.find_last_not_of(" \t");
  return b == std::string::npos ? std::string() : out.substr(b, e - b + 1);
}

Filter::Filter() : prog_(std::make_unique<bpf_program>()) {}

Filter::~Filter() {
  if (have_) pcap_freecode(prog_.get());
}

bool Filter::compile(const std::string& expr, int linktype, std::string& error, Kind kind) {
  std::string trimmed = expr;
  while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) trimmed.pop_back();
  while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) trimmed.erase(0, 1);
  if (trimmed.empty()) {
    if (have_) pcap_freecode(prog_.get());
    have_ = false;
    expr_.clear();
    bpf_.clear();
    fields_.reset();
    return true;
  }
  // Display filters: Wireshark's field syntax first, BPF when it is not that.
  std::string field_error;
  if (kind == Kind::Display) {
    if (auto f = parse_field_filter(trimmed, field_error)) {
      if (have_) pcap_freecode(prog_.get());
      have_ = false;
      fields_ = std::move(f);
      linktype_ = linktype;
      expr_ = trimmed;
      bpf_.clear();
      return true;
    }
  }
  const std::string bpf = to_bpf(trimmed);
  pcap_t* dead = pcap_open_dead(linktype, 262144);
  if (!dead) {
    error = "cannot create a filter";
    return false;
  }
  bpf_program p{};
  if (pcap_compile(dead, &p, bpf.c_str(), 1, PCAP_NETMASK_UNKNOWN) != 0) {
    error = pcap_geterr(dead);
    // A display filter that looks like the field syntax gets that parser's message.
    if (kind == Kind::Display && !field_error.empty() &&
        (trimmed.find('.') != std::string::npos || trimmed.find("==") != std::string::npos ||
         trimmed.find("contains") != std::string::npos || trimmed.find('"') != std::string::npos))
      error = field_error;
    else if (kind == Kind::Capture && (trimmed.find("contains") != std::string::npos ||
                                       trimmed.find("matches") != std::string::npos ||
                                       parse_field_filter(trimmed, field_error) != nullptr))
      error = "This only works as a display filter (/ on the packet list); capture filters use pcap syntax";
    pcap_close(dead);
    return false;
  }
  pcap_close(dead);
  if (have_) pcap_freecode(prog_.get());
  fields_.reset();
  *prog_ = p;
  have_ = true;
  expr_ = trimmed;
  bpf_ = bpf;
  return true;
}

bool Filter::match(const Packet& p) const {
  if (fields_) {
    const Dissection d = dissect(p.data.data(), p.data.size(), p.len, linktype_, false, true);
    return match_fields(*fields_, d, p.number, p.data.data(), p.data.size());
  }
  if (!have_) return true;
  pcap_pkthdr h{};
  h.caplen = static_cast<bpf_u_int32>(p.data.size());
  h.len = p.len;
  h.ts.tv_sec = static_cast<time_t>(p.ts_us / 1000000);
  h.ts.tv_usec = static_cast<suseconds_t>(p.ts_us % 1000000);
  return pcap_offline_filter(prog_.get(), &h, p.data.data()) != 0;
}

const bpf_program* Filter::program() const { return have_ ? prog_.get() : nullptr; }

}  // namespace zeroshark::cap
