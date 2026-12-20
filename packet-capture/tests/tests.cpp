// Unit tests for the parts without a screen: decoder, colouring, filters, files, drives.
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>

#include "cap/capture.h"
#include "cap/demo.h"
#include "cap/dissect.h"
#include "cap/filter.h"
#include "cap/packets.h"
#include "cap/system.h"

using namespace packetzero::cap;
namespace fs = std::filesystem;

static int g_checks = 0, g_failed = 0;
#define CHECK(cond)                                                     \
  do {                                                                  \
    ++g_checks;                                                         \
    if (!(cond)) {                                                      \
      ++g_failed;                                                       \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                   \
  } while (0)
#define CHECK_HAS(text, part)                                                                    \
  do {                                                                                           \
    ++g_checks;                                                                                  \
    if (std::string(text).find(part) == std::string::npos) {                                     \
      ++g_failed;                                                                                \
      std::fprintf(stderr, "%s:%d: '%s' does not contain '%s'\n", __FILE__, __LINE__, std::string(text).c_str(), part); \
    }                                                                                            \
  } while (0)

static Dissection demo_dissect(int i, bool fields = true) {
  const auto f = demo::frame(static_cast<uint64_t>(i));
  return dissect(f.data.data(), f.data.size(), f.data.size(), link::kEthernet, fields);
}

static void test_demo_frames() {
  Dissection d = demo_dissect(0);
  CHECK(d.top == Proto::Arp);
  CHECK_HAS(d.info, "Who has 192.168.1.1? Tell 192.168.1.42");
  CHECK(std::string(coloring(d).rule) == "ARP");
  d = demo_dissect(1);
  CHECK_HAS(d.info, "192.168.1.1 is at a4:2b:b0:e1:07:9c");
  d = demo_dissect(2);
  CHECK(d.top == Proto::Dns);
  CHECK_HAS(d.info, "Standard query 0x2f10 A api.github.com");
  d = demo_dissect(3);
  CHECK_HAS(d.info, "response");
  CHECK_HAS(d.info, "A 140.82.121.6");
  d = demo_dissect(4);
  CHECK(d.top == Proto::Tcp && d.tcp_syn);
  CHECK_HAS(d.info, "[SYN]");
  CHECK_HAS(d.info, "MSS=1460");
  CHECK(std::string(coloring(d).rule) == "TCP SYN/FIN");
  d = demo_dissect(7);
  CHECK(d.top == Proto::Tls);
  CHECK_HAS(d.info, "Client Hello (SNI=api.github.com)");
  CHECK(std::string(coloring(d).rule) == "TCP");
  bool sni_field = false;
  for (const auto& f : d.fields) sni_field = sni_field || f.text == "Server Name Indication: api.github.com";
  CHECK(sni_field);
  d = demo_dissect(9);
  CHECK_HAS(d.info, "Server Hello, Change Cipher Spec, Application Data");
  d = demo_dissect(12);
  CHECK(d.l4 == Proto::Icmp);
  CHECK_HAS(d.info, "Echo (ping) request");
  CHECK(std::string(coloring(d).rule) == "ICMP");
  d = demo_dissect(14);
  CHECK(d.top == Proto::Mdns);
  CHECK_HAS(d.info, "PTR _googlecast._tcp.local");
  d = demo_dissect(15);
  CHECK(d.top == Proto::Ssdp);
  CHECK_HAS(d.info, "M-SEARCH * HTTP/1.1");
  d = demo_dissect(19);
  CHECK(d.top == Proto::Http);
  CHECK_HAS(d.info, "GET /api/status HTTP/1.1");
  CHECK(std::string(coloring(d).rule) == "HTTP");
  d = demo_dissect(20);
  CHECK_HAS(d.info, "HTTP/1.1 200 OK");
  d = demo_dissect(22);
  CHECK(d.top == Proto::Ntp);
  CHECK_HAS(d.info, "server");
  d = demo_dissect(23);
  CHECK(d.top == Proto::Quic);
  CHECK_HAS(d.info, "Initial");
  d = demo_dissect(25);
  CHECK(d.tcp_rst);
  CHECK(std::string(coloring(d).rule) == "TCP RST");
  d = demo_dissect(26);
  CHECK(d.top == Proto::Icmpv6);
  CHECK_HAS(d.info, "Neighbor Solicitation for fe80::1");
  CHECK(d.src == "fe80::2ecf:67ff:fe12:3456");
  d = demo_dissect(27);  // cycle 0: LLDP
  CHECK(d.top == Proto::Lldp);
  CHECK_HAS(d.info, "switch-office port Port 7");
  d = demo_dissect(28);
  CHECK(d.top == Proto::Dhcp);
  CHECK_HAS(d.info, "DHCP Request");
  CHECK_HAS(d.info, "(cardputer-zero)");
  d = demo_dissect(29);
  CHECK_HAS(d.info, "DHCP ACK");
  d = demo_dissect(31);
  CHECK(d.icmp_error);
  CHECK_HAS(d.info, "Port unreachable");
  CHECK(std::string(coloring(d).rule) == "ICMP errors");
  d = demo_dissect(33);
  CHECK(d.tcp_fin);
}

// Every field points inside the frame; truncated and random frames never read past the end
// (run the tests with -DPACKETZERO_SANITIZE=ON to make that a hard check).
static void test_bounds_and_fuzz() {
  std::mt19937 rng(12345);
  const int linktypes[] = {link::kEthernet, link::kLinuxSll, link::kLinuxSll2, link::kRaw, link::kIPv4, link::kIPv6,
                           link::kNull, link::kRadiotap, link::kIeee80211, 999};
  for (int i = 0; i < 34 * 2; ++i) {
    const auto f = demo::frame(static_cast<uint64_t>(i));
    const Dissection full = dissect(f.data.data(), f.data.size(), f.data.size(), link::kEthernet, true);
    for (const auto& fld : full.fields) CHECK(fld.off + fld.len <= f.data.size());
    for (size_t cut = 0; cut < f.data.size(); cut += 3) {
      std::vector<uint8_t> part(f.data.begin(), f.data.begin() + static_cast<long>(cut));
      const Dissection d = dissect(part.data(), part.size(), f.data.size(), link::kEthernet, true);
      for (const auto& fld : d.fields) CHECK(fld.off + fld.len <= part.size());
    }
    // Flip random bytes.
    for (int round = 0; round < 20; ++round) {
      std::vector<uint8_t> m = f.data;
      for (int k = 0; k < 4; ++k) m[rng() % m.size()] = static_cast<uint8_t>(rng());
      for (int lt : linktypes) {
        const Dissection d = dissect(m.data(), m.size(), m.size(), lt, true);
        for (const auto& fld : d.fields) CHECK(fld.off + fld.len <= m.size());
      }
    }
  }
  for (int round = 0; round < 3000; ++round) {
    std::vector<uint8_t> m(rng() % 200);
    for (auto& b : m) b = static_cast<uint8_t>(rng());
    for (int lt : linktypes) dissect(m.data(), m.size(), m.size(), lt, true);
  }
}

static void test_addresses() {
  const uint8_t a[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
  CHECK(ipv6_str(a) == "2001:db8::1");
  const uint8_t z[16] = {};
  CHECK(ipv6_str(z) == "::");
  const uint8_t b[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1};
  CHECK(ipv6_str(b) == "2001:db8:1:0:1::1");  // only runs of 2+ zero groups become ::
  const uint8_t m[6] = {0x2c, 0xcf, 0x67, 0x12, 0x34, 0x56};
  CHECK(mac_str(m) == "2c:cf:67:12:34:56");
}

static void test_filters() {
  CHECK(to_bpf("dns") == "(port 53)");
  CHECK(to_bpf("ip.addr==10.0.0.1 && tcp.port==443") == "host 10.0.0.1 && tcp port 443");
  CHECK(to_bpf("not arp and not mdns") == "not arp and not (udp port 5353)");
  CHECK(to_bpf("frame.len>1000") == "len > 1000");
  CHECK(to_bpf("ether proto 0x88cc") == "ether proto 0x88cc");
  CHECK(to_bpf("  tcp  ") == "tcp");
  Filter f;
  std::string err;
  CHECK(f.compile("tls", link::kEthernet, err));
  const auto p7 = demo::frame(7), p0 = demo::frame(0);
  const Packet tls = make_packet(8, 0, p7.data.data(), static_cast<uint32_t>(p7.data.size()), static_cast<uint32_t>(p7.data.size()), 1);
  const Packet arp = make_packet(1, 0, p0.data.data(), static_cast<uint32_t>(p0.data.size()), static_cast<uint32_t>(p0.data.size()), 1);
  CHECK(f.match(tls));
  CHECK(!f.match(arp));
  CHECK(f.compile("arp", link::kEthernet, err));
  CHECK(f.match(arp) && !f.match(tls));
  CHECK(f.compile("ip.src==192.168.1.42 and tcp.dstport==443", link::kEthernet, err));
  CHECK(f.match(tls));
  CHECK(!f.compile("tcp port", link::kEthernet, err));
  CHECK(!err.empty());
  CHECK(f.compile("", link::kEthernet, err));
  CHECK(f.empty() && f.match(arp));
}

static void test_store_and_stats() {
  PacketStore s(100);
  Stats st;
  for (int i = 0; i < 250; ++i) {
    const auto f = demo::frame(static_cast<uint64_t>(i));
    Dissection d;
    Packet p = make_packet(static_cast<uint64_t>(i + 1), 1000000LL * i, f.data.data(), static_cast<uint32_t>(f.data.size()),
                           static_cast<uint32_t>(f.data.size()), 1, &d);
    st.add(d, p.len, p.ts_us);
    s.add(std::move(p));
  }
  CHECK(s.size() == 100);
  CHECK(s.dropped() == 150);
  CHECK(s.at(0).number == 151);
  CHECK(s.index_of(151) == 0);
  CHECK(s.index_of(250) == 99);
  CHECK(s.index_of(10) == -1);
  CHECK(st.packets() == 250);
  CHECK(st.hierarchy().count("Ethernet") == 1);
  CHECK(st.hierarchy().at("Ethernet").packets == 250);
  CHECK(st.hierarchy().count("Ethernet/IPv4/TCP/TLS") == 1);
  CHECK(st.conversations().size() > 3);
  CHECK(human_count(1234567) == "1 234 567");
  CHECK(human_bytes(1536) == "1.5 kB");
}

static void test_pcap_roundtrip() {
  PacketStore s;
  for (int i = 0; i < 40; ++i) {
    const auto f = demo::frame(static_cast<uint64_t>(i));
    s.add(make_packet(static_cast<uint64_t>(i + 1), 1700000000000000LL + i * 1000, f.data.data(),
                      static_cast<uint32_t>(f.data.size()), static_cast<uint32_t>(f.data.size()), 1));
  }
  const std::string path = "/tmp/packetzero-test.pcap";
  uint64_t n = 0;
  CHECK(save_pcap(path, 1, 262144, s, nullptr, &n).empty());
  CHECK(n == 40);
  Filter only_dns;
  std::string err;
  only_dns.compile("dns", 1, err);
  CHECK(save_pcap("/tmp/packetzero-test-dns.pcap", 1, 262144, s, &only_dns, &n).empty());
  CHECK(n > 0 && n < 40);
  Capture c;
  CHECK(c.open_file(path).empty());
  std::vector<Arrival> got;
  for (int i = 0; i < 200 && (c.running() || got.size() < 40); ++i) {
    c.take(got, 1000);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  c.take(got, 1000);
  CHECK(got.size() == 40);
  if (got.size() == 40) {
    CHECK(got[7].packet.info.find("api.github.com") != std::string::npos);
    CHECK(got[0].packet.ts_us == 1700000000000000LL);
    CHECK(got[39].packet.data == s.at(39).data);
  }
  CHECK(c.status().ended == "End of file");
  CHECK(!c.open_file("/tmp/does-not-exist.pcap").empty());
  std::remove(path.c_str());
  std::remove("/tmp/packetzero-test-dns.pcap");
}

static void test_demo_capture_records_and_rotates() {
  const std::string dir = "/tmp/packetzero-test-rec";
  fs::remove_all(dir);
  Capture c;
  Options o;
  o.iface = kDemoInterface;
  o.record_dir = dir;
  o.rotate_bytes = 1500;
  o.stop_after_packets = 30;
  CHECK(c.start(o).empty());
  for (int i = 0; i < 400 && c.running(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  c.stop();
  std::vector<Arrival> got;
  c.take(got, 1000);
  CHECK(got.size() == 30);
  const auto st = c.status();
  CHECK(st.ended == "Stopped after 30 packets");
  CHECK(st.files >= 2);
  int files = 0;
  uint64_t bytes = 0;
  for (const auto& e : fs::directory_iterator(dir)) ++files, bytes += fs::file_size(e.path());
  CHECK(files == st.files);
  CHECK(bytes == st.file_bytes);
  // Each rotated file opens on its own.
  for (const auto& e : fs::directory_iterator(dir)) {
    Capture r;
    CHECK(r.open_file(e.path().string()).empty());
  }
  // A capture filter applies to the demo traffic too.
  Capture f;
  Options of;
  of.iface = kDemoInterface;
  of.filter = "arp";
  of.stop_after_packets = 2;
  CHECK(f.start(of).empty());
  for (int i = 0; i < 600 && f.running(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  std::vector<Arrival> arps;
  f.take(arps, 100);
  CHECK(arps.size() == 2);
  for (const auto& a : arps) CHECK(a.packet.top == Proto::Arp);
  Capture bad;
  of.filter = "this is not a filter";
  CHECK(!bad.start(of).empty());
  fs::remove_all(dir);
}

static void test_volumes() {
  std::string dev, mnt, type;
  CHECK(parse_mount_line("/dev/sda1 /media/moo/My\\040Drive exfat rw,relatime 0 0", dev, mnt, type));
  CHECK(dev == "/dev/sda1" && mnt == "/media/moo/My Drive" && type == "exfat");

  const std::string root = "/tmp/packetzero-test-vol";
  fs::remove_all(root);
  fs::create_directories(root + "/home");
  fs::create_directories(root + "/media/T7");
  // /sys/class/block lists disks and partitions side by side.
  for (const char* d : {"sda", "sda1", "sdb", "sdb1", "mmcblk0", "mmcblk0p2"}) fs::create_directories(root + "/sys/" + d);
  std::ofstream(root + "/sys/sdb1/partition") << "1\n";
  std::ofstream(root + "/sys/sdb1/size") << "2048\n";
  std::ofstream(root + "/sys/sda1/partition") << "1\n";
  {
    std::ofstream m(root + "/mounts");
    m << "/dev/mmcblk0p2 / ext4 rw 0 0\n";
    m << "/dev/sda1 " << root << "/media/T7 exfat rw,relatime 0 0\n";
    m << "/dev/vde /mnt/skills squashfs ro 0 0\n";
    m << "tmpfs /run tmpfs rw 0 0\n";
  }
  const auto v = list_volumes(root + "/home", root + "/mounts", root + "/sys");
  CHECK(v.size() == 3);
  if (v.size() == 3) {
    CHECK(v[0].kind == Volume::Kind::Internal && v[0].label == "SD card");
    CHECK(v[0].dir() == root + "/home/Captures");
    CHECK(fs::is_directory(root + "/home/Captures"));
    CHECK(v[1].device == "/dev/sda1" && v[1].mount == root + "/media/T7" && v[1].writable);
    CHECK(v[1].dir() == root + "/media/T7/PacketZero");
    CHECK(v[2].device == "/dev/sdb1" && v[2].mount.empty() && v[2].size == 2048 * 512);
  }
  // Capture files on both.
  std::ofstream(root + "/home/Captures/a.pcap") << "x";
  fs::create_directories(root + "/media/T7/PacketZero");
  std::ofstream(root + "/media/T7/PacketZero/b.pcapng") << "xy";
  std::ofstream(root + "/media/T7/notes.txt") << "no";
  const auto files = list_capture_files(v);
  CHECK(files.size() == 2);
  fs::remove_all(root);
}

static void test_interfaces() {
  const std::string root = "/tmp/packetzero-test-net";
  fs::remove_all(root);
  const auto mk = [&](const std::string& n, const std::string& type, const std::string& carrier, const std::string& speed,
                      const std::string& flags) {
    fs::create_directories(root + "/" + n);
    std::ofstream(root + "/" + n + "/type") << type << "\n";
    std::ofstream(root + "/" + n + "/carrier") << carrier << "\n";
    std::ofstream(root + "/" + n + "/speed") << speed << "\n";
    std::ofstream(root + "/" + n + "/flags") << flags << "\n";
    std::ofstream(root + "/" + n + "/operstate") << (carrier == "1" ? "up" : "down") << "\n";
  };
  mk("zz-eth9", "1", "1", "1000", "0x1003");
  mk("zz-wlan9", "1", "1", "-1", "0x1003");
  fs::create_directories(root + "/zz-wlan9/wireless");
  mk("zz-lo9", "772", "1", "", "0x9");
  const auto list = list_interfaces(root);
  CHECK(!list.empty() && list.back().name == kDemoInterface);
  const Interface* eth = nullptr;
  for (const auto& i : list)
    if (i.name == "zz-eth9") eth = &i;
  CHECK(eth && eth->kind == Interface::Kind::Ethernet && eth->state_label() == "1 Gb/s");
  CHECK(preferred_interface(list) == "zz-eth9" || (list.front().kind == Interface::Kind::Ethernet));
  fs::remove_all(root);
}

int main() {
  test_demo_frames();
  test_bounds_and_fuzz();
  test_addresses();
  test_filters();
  test_store_and_stats();
  test_pcap_roundtrip();
  test_demo_capture_records_and_rotates();
  test_volumes();
  test_interfaces();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
