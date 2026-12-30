#include "router/plan.h"

#include <algorithm>
#include <cctype>

#include "net/ip.h"

namespace zerorouter {
using namespace net;
namespace {
struct Net {
  uint32_t ip = 0;
  int prefix = 24;
};
Net parse(const std::string& s, int without = 24) {
  Net n;
  address_from_text(s, n.ip, n.prefix);
  if (s.find('/') == std::string::npos) n.prefix = without;
  return n;
}
std::string text(const Net& n) { return n.prefix == 32 ? ip_to_text(n.ip) : net_text(n.ip, n.prefix); }
std::string q(const std::string& s) { return "\"" + s + "\""; }
}  // namespace

std::string vlan_iface(const std::string& key) {
  const PortKey k = split_key(key);
  std::string hex;
  for (const char c : k.base) if (c != ':') hex += c;
  return "z" + hex.substr(hex.size() > 6 ? hex.size() - 6 : 0) + "." + std::to_string(k.vlan);  // 12 characters at most, Linux allows 15
}

std::string iface_of(const std::string& key, const std::map<std::string, std::string>& ports) {
  const PortKey k = split_key(key);
  const auto it = ports.find(k.base);
  if (it == ports.end()) return "";
  return k.vlan ? vlan_iface(key) : it->second;
}

std::string host_label(const std::string& name) {
  std::string o;
  for (const unsigned char c : name) {
    if (std::isalnum(c) && c < 128) o += static_cast<char>(std::tolower(c));
    else if (!o.empty() && o.back() != '-') o += '-';
  }
  while (!o.empty() && o.back() == '-') o.pop_back();
  return o.substr(0, 40);
}

std::string address_from_home(const Config& c, const std::string& ip) {
  const uint32_t a = parse(ip).ip;
  const Network* n = network_of(c, a);
  if (!n || n->away.empty()) return ip;
  const Net away = parse(n->away);
  return ip_to_text(away.ip | (a & ~mask_of(away.prefix)));
}

std::vector<std::string> remote_routes(const Config& c) {
  std::vector<std::string> v;
  for (const auto& s : c.remote.shares) {
    if (s.port) continue;
    if (!s.net) v.push_back(address_from_home(c, s.ip) + "/32");
    for (const auto& n : c.networks) {
      const Net x = parse(n.away.empty() ? n.address : n.away);
      if (n.id == s.net) v.push_back(net_text(x.ip, x.prefix));
    }
  }
  return v;
}

std::string nft_rules(const Config& c, const Live& live) {
  const std::string out = iface_of(c.out.port, live.ports);
  std::string r = "table inet zerorouter\ndelete table inet zerorouter\ntable inet zerorouter {\n";
  std::string blocked;
  for (const auto& m : c.machines) if (m.blocked) blocked += (blocked.empty() ? "" : ", ") + m.mac;
  // Who used how much: the kernel counts, the machines' list shows it.
  for (const char* s : {"up", "down"}) r += std::string("  set ") + s + " { type ipv4_addr; size 2048; flags dynamic; counter; }\n";
  if (!blocked.empty()) r += "  set blocked { type ether_addr; elements = { " + blocked + " }; }\n";
  const std::string block = blocked.empty() ? "" : "    iifname \"zr*\" ether saddr @blocked drop\n";
  const std::string web = "tcp dport " + std::to_string(c.web.port);

  // To the Zero itself.
  r += "  chain input {\n    type filter hook input priority filter; policy accept;\n    iifname \"lo\" accept\n" + block;
  std::string guests;
  for (const auto& n : c.networks) if (n.guest) guests += (guests.empty() ? "" : ", ") + q(bridge_of(n));
  if (!guests.empty()) r += "    iifname { " + guests + " } goto guest\n";
  r += "    iifname \"zr*\" accept\n";
  for (const auto& i : {out, live.standby}) if (!i.empty()) r += "    iifname " + q(i) + " goto outside\n";
  if (c.web.on) r += "    " + web + (c.web.tailscale ? " iifname != \"tailscale0\"" : "") + " drop\n";
  r += "  }\n  chain outside {\n    ct state established,related accept\n    meta l4proto { 1, 58 } accept\n    udp sport 67 udp dport 68 accept\n    udp dport 546 accept\n";
  if (c.out.ssh) r += "    tcp dport 22 accept\n    udp dport 5353 accept\n";
  if (c.web.on && c.web.outside) r += "    " + web + " accept\n";
  if (c.dyn.protocol == "ospf") r += "    meta l4proto 89 accept\n";
  if (c.dyn.protocol == "rip") r += "    udp dport 520 accept\n";
  if (c.dyn.protocol == "bgp") r += "    ip saddr " + c.dyn.peer + " tcp dport 179 accept\n";
  r += "    drop\n  }\n";
  if (!guests.empty()) r += "  chain guest {\n    ct state established,related accept\n    meta l4proto 1 accept\n    udp dport { 53, 67 } accept\n    tcp dport 53 accept\n    drop\n  }\n";

  // Through the Zero. What has nothing to do with our ports stays as it was before.
  r += "  chain forward {\n    type filter hook forward priority filter; policy accept;\n" + block;
  std::string other = "    iifname != \"zr*\" oifname != \"zr*\"";
  for (const auto& i : {out, live.standby}) if (!i.empty()) other += " iifname != " + q(i) + " oifname != " + q(i);
  r += other + (live.forwarding_before ? " accept\n" : " drop\n");
  for (const auto& n : c.networks) if (n.limit_up) r += "    iifname " + q(bridge_of(n)) + " limit rate over " + std::to_string(n.limit_up * 125) + " kbytes/second burst " + std::to_string(std::max(64, n.limit_up * 12)) + " kbytes drop\n";
  r += "    iifname \"zr*\" update @up { ip saddr counter }\n    oifname \"zr*\" update @down { ip daddr counter }\n";
  r += "    tcp flags syn / syn,rst tcp option maxseg size set rt mtu\n    iifname \"tailscale0\" oifname \"zr*\" goto remote\n    ct state established,related accept\n";
  if (!out.empty() && (!c.forwards.empty() || !c.maps.empty())) r += "    iifname " + q(out) + " ct status dnat accept\n";
  for (const auto& n : c.networks) {
    const std::string br = q(bridge_of(n));
    r += "    iifname " + br + " oifname " + br + " accept\n";
    if (n.guest) r += "    iifname " + br + " ip daddr { 10.0.0.0/8, 100.64.0.0/10, 169.254.0.0/16, 172.16.0.0/12, 192.168.0.0/16 } drop\n";
    if (!out.empty() && n.internet) r += "    iifname " + br + " oifname " + q(out) + " accept\n";
    if (!out.empty() && n.open) r += "    iifname " + q(out) + " oifname " + br + " accept\n";
    if (n.reach) r += "    iifname " + br + " oifname \"zr*\" accept\n";
  }
  r += "    drop\n  }\n";
  // From home, through Tailscale. Before "established", so that closing it also ends what is open.
  r += "  chain remote {\n";
  if (live.remote) {
    for (const auto& s : c.remote.shares) {
      if (s.net) r += "    oifname \"zr" + std::to_string(s.net) + "\" accept\n";
      else r += "    ip daddr " + s.ip + (s.port ? (s.udp ? " udp dport " : " tcp dport ") + std::to_string(s.port) : "") + " accept\n";
    }
  }
  r += c.tailnet ? "    accept\n  }\n" : "    drop\n  }\n";

  // Other destinations: port forwards and 1:1.
  r += "  chain prerouting {\n    type nat hook prerouting priority dstnat; policy accept;\n";
  std::string snat;
  for (const auto& m : c.maps) {
    const Net o = parse(m.outside, 32), i = parse(m.inside, 32);
    const Network* n = network_of(c, i.ip);
    if (!n) continue;
    const std::string br = q(bridge_of(*n));
    const bool one = o.prefix == 32;
    r += "    iifname != " + br + " ip daddr " + text(o) + (one ? " dnat ip to " + text(i) : " dnat ip prefix to ip daddr map { " + text(o) + " : " + text(i) + " }") + "\n";
    if (!out.empty()) snat += "    iifname " + br + " oifname " + q(out) + " ip saddr " + text(i) + (one ? " snat ip to " + text(o) : " snat ip prefix to ip saddr map { " + text(i) + " : " + text(o) + " }") + "\n";
  }
  if (live.remote) {
    for (const auto& s : c.remote.shares) if (s.port) r += std::string("    iifname \"tailscale0\" fib daddr type local ") + (s.udp ? "udp" : "tcp") + " dport " + std::to_string(s.at) + " dnat ip to " + s.ip + ":" + std::to_string(s.port) + "\n";
    for (const auto& n : c.networks) if (!n.away.empty()) r += "    iifname \"tailscale0\" ip daddr " + n.away + " dnat ip prefix to ip daddr map { " + n.away + " : " + text(Net{parse(n.address).ip & mask_of(parse(n.address).prefix), parse(n.address).prefix}) + " }\n";
  }
  for (const auto& f : c.forwards) {
    if (out.empty()) break;
    r += "    iifname " + q(out) + " fib daddr type local " + (f.udp ? "udp" : "tcp") + " dport " + std::to_string(f.port) + " dnat ip to " + f.ip + ":" + std::to_string(f.to) + "\n";
  }
  r += "  }\n  chain postrouting {\n    type nat hook postrouting priority srcnat; policy accept;\n" + snat;
  if (!out.empty() && c.out.nat) r += "    iifname \"zr*\" oifname " + q(out) + " masquerade\n";
  // Machines answer the Zero, also when they have no router set.
  if (live.remote || c.tailnet) r += "    iifname \"tailscale0\" oifname \"zr*\" masquerade\n";
  for (const auto& n : c.networks) if (n.no_gateway) r += "    iifname != " + q(bridge_of(n)) + " oifname " + q(bridge_of(n)) + " masquerade\n";
  return r + "  }\n}\n";
}

std::string dnsmasq_conf(const Config& c, const Live& live, const std::string& lease_file) {
  const std::string out = iface_of(c.out.port, live.ports);
  std::string r = "# Made by ZeroRouter\nbind-dynamic\nexcept-interface=lo\nno-hosts\nno-resolv\ndomain-needed\nbogus-priv\ncache-size=1000\nlog-facility=-\nquiet-dhcp\ndhcp-authoritative\ndhcp-lease-max=1000\ndhcp-leasefile=" + lease_file + "\n";
  std::vector<std::string> servers = live.dns;
  if (!c.dns.empty()) {
    servers.clear();
    for (size_t at = 0; at < c.dns.size();) {
      const size_t end = std::min(c.dns.find(", ", at), c.dns.size());
      servers.push_back(c.dns.substr(at, end - at)), at = end + 2;
    }
  }
  for (const auto& d : servers) if (!out.empty()) r += "server=" + d + "@" + out + "\n";
  for (const auto& n : c.networks) {
    const std::string br = bridge_of(n);
    r += "interface=" + br + "\ninterface-name=zerorouter.lan," + br + "\n";
    if (!n.dhcp || live.dhcp_paused.count(n.id)) {
      r += "no-dhcp-interface=" + br + "\n";
      continue;
    }
    const Range x = range_of(n);
    const Net own = parse(n.address);
    r += "dhcp-range=set:" + br + "," + ip_to_text(x.first) + "," + ip_to_text(x.last) + "," + ip_to_text(mask_of(own.prefix)) + "," + std::to_string(n.lease) + "\n";
  }
  for (const auto& m : c.machines) {
    if (m.blocked) r += "dhcp-host=" + m.mac + ",ignore\n";
    else if (const std::string h = host_label(m.name); !m.ip.empty()) r += "dhcp-host=" + m.mac + "," + m.ip + (h.empty() ? "" : "," + h) + "\n";
    if (const std::string h = host_label(m.name); !h.empty() && !m.ip.empty()) r += "host-record=" + h + "," + h + ".lan," + m.ip + "\n";
  }
  for (const auto& n : c.names) r += n.ip == "0.0.0.0" ? "address=/" + n.name + "/0.0.0.0\n" : "host-record=" + n.name + "," + n.ip + "\n";
  return r;
}

FrrText frr_conf(const Config& c, const Live& live) {
  const Dynamic& d = c.dyn;
  const std::string out = iface_of(c.out.port, live.ports);
  FrrText t;
  if (d.protocol == "off") return t;
  uint32_t id = live.out_ip;
  if (!id && !c.networks.empty()) id = parse(c.networks[0].address).ip;
  std::vector<std::string> talk;  // ports where neighbours may be
  if (!out.empty()) talk.push_back(out);
  if (d.inside) for (const auto& n : c.networks) talk.push_back(bridge_of(n));
  if (d.protocol == "ospf") {
    t.mark = "router ospf";
    for (const auto& i : talk) {
      t.set += "interface " + i + "\n ip ospf area " + d.area + "\n ip ospf hello-interval " + std::to_string(d.hello) + "\n ip ospf dead-interval " + std::to_string(d.dead) + "\n";
      t.undo += "interface " + i + "\n no ip ospf area\n no ip ospf hello-interval\n no ip ospf dead-interval\n";
      if (!d.key.empty()) {
        t.set += " ip ospf authentication message-digest\n ip ospf message-digest-key 1 md5 " + d.key + "\n";
        t.undo += " no ip ospf authentication\n no ip ospf message-digest-key 1\n";
      }
      t.set += "exit\n", t.undo += "exit\n";
    }
    for (const auto& n : c.networks) {
      if (d.inside || !d.announce) continue;
      const std::string br = bridge_of(n);
      t.set += "interface " + br + "\n ip ospf area " + d.area + "\n ip ospf passive\nexit\n";
      t.undo += "interface " + br + "\n no ip ospf area\n no ip ospf passive\nexit\n";
    }
    t.set += "router ospf\n ospf router-id " + ip_to_text(id) + "\nexit\n";
    t.undo += "no router ospf\n";
  } else if (d.protocol == "rip") {
    t.mark = "router rip";
    if (!d.key.empty()) {
      for (const auto& i : talk) {
        t.set += "interface " + i + "\n ip rip authentication mode md5\n ip rip authentication string " + d.key + "\nexit\n";
        t.undo += "interface " + i + "\n no ip rip authentication mode\n no ip rip authentication string\nexit\n";
      }
    }
    t.set += "router rip\n version 2\n";
    for (const auto& i : talk) t.set += " network " + i + "\n";
    if (!d.inside && d.announce) for (const auto& n : c.networks) t.set += " network " + bridge_of(n) + "\n passive-interface " + bridge_of(n) + "\n";
    t.set += "exit\n", t.undo += "no router rip\n";
  } else {
    const std::string as = std::to_string(d.own_as);
    t.mark = "router bgp " + as;
    t.set = t.mark + "\n bgp router-id " + ip_to_text(id) + "\n no bgp ebgp-requires-policy\n neighbor " + d.peer + " remote-as " + std::to_string(d.peer_as) + "\n";
    if (!d.key.empty()) t.set += " neighbor " + d.peer + " password " + d.key + "\n";
    t.set += " address-family ipv4 unicast\n  neighbor " + d.peer + " activate\n";
    if (d.announce) {
      for (const auto& n : c.networks) {
        const Net x = parse(n.address);
        t.set += "  network " + net_text(x.ip, x.prefix) + "\n";
      }
    }
    t.set += " exit-address-family\nexit\n", t.undo = "no " + t.mark + "\n";
  }
  return t;
}

NmPlan nm_plan(const Config& c, const std::map<std::string, std::string>& ports) {
  NmPlan plan;
  std::set<std::string> cables;  // cables with a job of their own
  using Args = std::vector<std::string>;
  // Settings that are not saved are gone after a restart of the Zero, and so is the router.
  const auto add = [&](const std::string& type, const std::string& name, const std::string& iface, Args more) {
    Args a{"con", "add", "save", c.boot ? "yes" : "no", "type", type, "con-name", "zerorouter-" + name, "ifname", iface, "connection.autoconnect-priority", "100"};
    a.insert(a.end(), more.begin(), more.end());
    plan.add.push_back(a), plan.up.push_back("zerorouter-" + name);
  };
  const auto file_name = [](std::string k) {
    std::replace(k.begin(), k.end(), ':', '-'), std::replace(k.begin(), k.end(), '/', '.');
    return k;
  };
  const auto member = [](const std::string& br) { return Args{"master", br, "slave-type", "bridge"}; };
  const Args no_ip{"ipv4.method", "disabled", "ipv6.method", "disabled"};
  // A port that is not plugged in has no profile. It gets one when it comes, because the plan changes then.
  const auto add_port = [&](const std::string& key, const std::string& name, const Args& more) {
    const PortKey k = split_key(key);
    const std::string iface = iface_of(key, ports);
    if (iface.empty()) return;
    if (!k.vlan) {
      Args a{"802-3-ethernet.mac-address", k.base};
      a.insert(a.end(), more.begin(), more.end());
      cables.insert(k.base);
      return add("ethernet", name, iface, a);
    }
    Args a{"dev", ports.at(k.base), "id", std::to_string(k.vlan)};
    a.insert(a.end(), more.begin(), more.end());
    add("vlan", name, iface, a);
  };

  for (const auto& n : c.networks) {
    const std::string br = bridge_of(n);
    add("bridge", br, br, {"bridge.stp", "no", "ipv4.method", "manual", "ipv4.addresses", n.address, "ipv4.never-default", "yes", "ipv6.method", "disabled"});
    for (const auto& key : n.ports) {
      if (!is_wifi_key(key)) {
        add_port(key, br + "-" + file_name(key), member(br));
        continue;
      }
      const auto h = std::find_if(c.hotspots.begin(), c.hotspots.end(), [&](const Hotspot& x) { return x.port == key; });
      if (h == c.hotspots.end() || !ports.count(key)) continue;
      Args a{"ssid", h->name, "802-11-wireless.mode", "ap", "802-11-wireless.band", h->five ? "a" : "bg", "802-11-wireless-security.key-mgmt", "wpa-psk",
             "802-11-wireless-security.proto", "rsn", "802-11-wireless-security.pairwise", "ccmp", "802-11-wireless-security.psk", h->password};
      if (h->channel || h->five) a.insert(a.end(), {"802-11-wireless.channel", std::to_string(h->channel ? h->channel : 36)});
      if (h->hidden) a.insert(a.end(), {"802-11-wireless.hidden", "yes"});
      const Args m = member(br);
      a.insert(a.end(), m.begin(), m.end());
      add("wifi", br + "-" + key, ports.at(key), a);
    }
  }
  const Outside& o = c.out;
  // The built-in Wi-Fi keeps the profile that the person made, unless a network to join is given.
  const auto join = [&](const std::string& key, const std::string& name, const char* metric) {
    if (o.wifi_name.empty() || !ports.count(key)) return;
    Args a{"ssid", o.wifi_name, "ipv6.method", "disabled", "ipv4.route-metric", metric};
    if (!o.main) a.insert(a.end(), {"ipv4.dns-priority", "200"});
    if (!o.wifi_password.empty()) a.insert(a.end(), {"802-11-wireless-security.key-mgmt", "wpa-psk", "802-11-wireless-security.psk", o.wifi_password});
    add("wifi", name, ports.at(key), a);
  };
  if (is_wifi_key(o.port)) join(o.port, "outside", o.main ? "50" : "20700");
  if (is_wifi_key(o.backup)) join(o.backup, "backup", o.main ? "60" : "20710");
  else if (!o.backup.empty()) add_port(o.backup, "backup", {"ipv6.method", "disabled", "ipv4.method", "auto", "ipv4.route-metric", o.main ? "60" : "20710"});
  if (!o.port.empty() && !is_wifi_key(o.port)) {
    Args a{"ipv6.method", "disabled", "ipv4.route-metric", o.main ? "50" : "20700"};
    if (!o.main) a.insert(a.end(), {"ipv4.dns-priority", "200"});
    if (o.fixed) {
      a.insert(a.end(), {"ipv4.method", "manual", "ipv4.addresses", o.address});
      if (!o.gateway.empty()) a.insert(a.end(), {"ipv4.gateway", o.gateway});
      if (!o.dns.empty()) a.insert(a.end(), {"ipv4.dns", o.dns});
    } else {
      a.insert(a.end(), {"ipv4.method", "auto"});
    }
    add_port(o.port, "outside", a);
  }
  // The cable below a VLAN, when it has no job itself: up, but without an address.
  std::set<std::string> below;
  const auto need = [&](const std::string& key) {
    const PortKey k = split_key(key);
    if (k.vlan && !cables.count(k.base) && ports.count(k.base)) below.insert(k.base);
  };
  need(o.port), need(o.backup);
  for (const auto& n : c.networks) for (const auto& k : n.ports) need(k);
  for (const auto& b : below) add_port(b, "below-" + file_name(b), no_ip);
  return plan;
}

std::vector<uint32_t> extra_addresses(const Config& c, const Live& live) {
  std::vector<uint32_t> v;
  if (!live.out_ip) return v;
  for (const auto& m : c.maps) {
    const Net o = parse(m.outside, 32);
    if (((o.ip ^ live.out_ip) & mask_of(live.out_prefix)) != 0 || o.prefix < 27) continue;
    const uint32_t count = o.prefix == 32 ? 1 : 1u << (32 - o.prefix);
    for (uint32_t k = 0; k < count; ++k) {
      const uint32_t a = o.ip + k;
      const uint32_t host = a & ~mask_of(live.out_prefix);
      if (a != live.out_ip && host != 0 && host != ~mask_of(live.out_prefix)) v.push_back(a);
    }
  }
  std::sort(v.begin(), v.end());
  v.erase(std::unique(v.begin(), v.end()), v.end());
  return v;
}

}  // namespace zerorouter
