#pragma once

#include <string>
#include <vector>

namespace zeroshark::store {

struct Config {
  std::string iface;            // last interface ("" = pick the Ethernet port)
  std::string capture_filter;   // BPF / shortcuts
  std::vector<std::string> recent_filters;
  std::string save_device;      // "" = SD card, else the volume's device (/dev/sda1)
  bool record = true;           // write packets to a file while capturing
  bool promiscuous = true;
  int snaplen_choice = 0;       // 0 full (262144), 1 1518, 2 256 (headers), 3 96
  int memory_choice = 1;        // packets kept in memory: 0 10k, 1 50k, 2 100k, 3 200k
  int rotate_choice = 3;        // new file every: 0 never, 1 10 MB, 2 50 MB, 3 100 MB, 4 500 MB, 5 1 GB
  int stop_choice = 0;          // stop after: 0 never, 1 1 min, 2 10 min, 3 1 h, 4 1000 packets, 5 10000 packets
  int time_choice = 0;          // 0 seconds since start, 1 time of day, 2 since previous packet
  bool autoscroll = true;
  std::string tap_a, tap_b;     // the network tap's two ports ("" = the usual pair)
  int theme_choice = 0;         // 0 light (Wireshark's), 1 dark

  int snaplen() const;
  size_t memory_limit() const;
  unsigned long long rotate_bytes() const;
  unsigned long long stop_packets() const;
  unsigned stop_seconds() const;
  void remember_filter(const std::string& f);
};

// $ZEROSHARK_HOME, else $HOME/.config/zeroshark, else /tmp/zeroshark. Created if missing.
std::string config_dir();
// The person's home folder (captures go to <home>/Captures on the SD card).
std::string home_dir();

Config load(const std::string& dir, bool* damaged);
bool save(const std::string& dir, const Config& c);

}  // namespace zeroshark::store
