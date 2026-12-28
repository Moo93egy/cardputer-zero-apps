#pragma once

// Network tap: the Zero sits between two devices. Two Ethernet ports are joined in a Linux bridge
// that forwards everything between them and stays silent itself (no address, no DHCP, no IPv6, no
// STP), and ZeroShark captures on the bridge.
//
// Everything changed on the ports is written to a state file first, so stop(), the app's exit, a
// crash (emergency_restore() from the crash handler) and the next start after a power cut
// (recover()) all put the ports back as they were.

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace zeroshark::cap {

constexpr const char* kTapBridge = "zstap0";

// A wired Ethernet port that can be one side of the tap.
struct TapPort {
  std::string name;     // "eth0" (names can change when adapters are replugged)
  std::string mac;
  std::string driver;   // "r8152", "lan78xx", "smsc95xx"
  std::string product;  // USB product name ("USB 10/100/1000 LAN") when it has one
  std::string maker;    // USB manufacturer ("Realtek", "CoreChips")
  std::string usb_path; // USB port path ("1-1.2")
  bool usb = false;
  bool builtin = false;  // the Zero's own port (see list_tap_ports)
  bool virt = false;     // no hardware behind it (veth: only for tests)
  bool up = false;
  bool carrier = false;
  int speed_mbps = 0;
  std::vector<std::string> ipv4;  // "192.168.1.42/24"
  bool default_route = false;     // the Zero's network connection goes out here
  std::string master;             // already a port of this bridge ("" none)

  std::string kind_label() const;   // "built-in", "USB adapter", "virtual"
  std::string link_label() const;   // "100 Mb/s", "no cable", "down"
  std::string label() const;        // "eth0  built-in  100 Mb/s"
};

// Wired Ethernet ports (not Wi-Fi, bridges, loopback or tunnels), built-in port first.
// allow_virtual is a test mode: then only virtual ports (veth) are listed. `route` is /proc/net/route. The Zero's own port is a USB chip too:
// it is the one that is not on USB, or the CoreChips chip on hub port 1-1.1 (as on the Cardputer
// Zero checked in December 2026); adapters plugged in are on the other hub ports.
std::vector<TapPort> list_tap_ports(const std::string& sysfs = "/sys/class/net", const std::string& route = "/proc/net/route",
                                    bool allow_virtual = false);
// The usual pair: the built-in port and the first USB adapter with a cable (else the first two),
// keeping away from the port that carries the Zero's own network connection.
void default_tap_pair(const std::vector<TapPort>& ports, std::string& a, std::string& b);
// Problems with a pair, one line each, worst first ("eth1 carries the Zero's network connection").
std::vector<std::string> tap_pair_warnings(const std::vector<TapPort>& ports, const std::string& a, const std::string& b);

// What a short passive listen on both ports found (the Zero sends nothing while listening).
struct PortCheck {
  int frames_a = 0, frames_b = 0;
  bool looped = false;        // a port's own address arrived on the other port: plugged into each other
  bool same_network = false;  // the same device was heard on both ports: bridging would make a loop
  std::string detail;         // the address that gave it away
};
// `seen_a` / `seen_b`: source MACs heard on each port; `own_a` / `own_b`: the ports' own MACs.
PortCheck judge_ports(const std::vector<std::string>& seen_a, const std::vector<std::string>& seen_b,
                      const std::string& own_a, const std::string& own_b);

class Tap {
 public:
  enum class Phase { Idle, Preparing, Checking, Running, Failed };
  struct Side {
    uint64_t rx_packets = 0, rx_bytes = 0, tx_packets = 0, tx_bytes = 0, dropped = 0, rx_multicast = 0;
  };
  struct Status {
    Phase phase = Phase::Idle;
    std::string a, b;
    std::string error;                  // why it failed or stopped by itself
    std::vector<std::string> warnings;  // it runs, but ... (NetworkManager would not let go)
    PortCheck check;
    Side side_a, side_b;  // counters since the tap started
    int64_t started_ms = 0;
    int64_t running_s = 0;
  };

  Tap() = default;
  ~Tap();
  Tap(const Tap&) = delete;
  Tap& operator=(const Tap&) = delete;

  // Where the state file lives (the app's data folder). Call once before start().
  void set_state_dir(const std::string& dir);
  // Starts in the background: silences both ports, listens `check_ms` for a loop, then bridges.
  // Returns "" when it started, else why not (already running, same port twice).
  std::string start(const std::string& a, const std::string& b, int check_ms = 3000);
  // Removes the bridge and restores the ports. Safe to call any time.
  void stop();
  Status status() const;
  bool running() const { return phase_.load() == Phase::Running; }
  bool busy() const;  // preparing, checking or running
  // Called about once a second while running: takes away addresses NetworkManager may add back, and
  // stops the tap when a broadcast storm shows a loop. Returns the error when it stopped.
  std::string guard();

  // After a crash or power cut: undoes what the state file in `dir` records. Returns what it did.
  static std::string recover(const std::string& dir);
  // From the crash handler: async-signal-safe (ioctl and write only), takes the bridge apart.
  static void emergency_restore();

 private:
  void run(std::string a, std::string b, int check_ms);
  void fail(const std::string& e);
  Side read_side(const std::string& port) const;

  std::string dir_;
  std::atomic<Phase> phase_{Phase::Idle};
  std::atomic<bool> cancel_{false};
  std::thread worker_;
  mutable std::mutex mu_;
  Status st_;
  Side base_a_, base_b_, last_a_, last_b_;
  int storm_seconds_ = 0;
};

// Bridge plumbing, public for tests and recover(). Each returns "" or an error.
namespace tapsys {
std::string set_up(const std::string& ifname, bool up);
bool is_up(const std::string& ifname);
std::string flush_ipv4(const std::string& ifname);
std::string add_bridge(const std::string& br);
std::string del_bridge(const std::string& br);
std::string add_port(const std::string& br, const std::string& port);
std::string del_port(const std::string& br, const std::string& port);
std::string write_file(const std::string& path, const std::string& value);
std::string read_file(const std::string& path);
// NetworkManager: whether it manages the port (false when nmcli is missing), and switching it.
bool nm_managed(const std::string& port);
std::string nm_set_managed(const std::string& port, bool managed);
}  // namespace tapsys

}  // namespace zeroshark::cap
