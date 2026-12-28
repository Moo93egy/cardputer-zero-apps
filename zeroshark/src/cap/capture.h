#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "cap/packets.h"

namespace zeroshark::cap {

// The pseudo interface that plays built-in sample traffic (demo, store screenshots, smoke tests).
constexpr const char* kDemoInterface = "demo";

struct Options {
  std::string iface;
  std::string filter;          // capture filter (BPF or the shortcuts of to_bpf)
  bool promiscuous = true;
  int snaplen = 262144;
  std::string record_dir;      // empty: keep packets in memory only
  uint64_t rotate_bytes = 0;   // start a new file after this many bytes (0: one file)
  uint64_t stop_after_packets = 0;
  uint32_t stop_after_seconds = 0;
};

struct Arrival {
  Packet packet;
  Dissection summary;
};

// A running capture: a live interface (libpcap), the demo traffic, or a saved file being read.
// The reader runs on its own thread; the UI takes the decoded packets with take().
class Capture {
 public:
  struct Status {
    bool running = false;
    bool live = false;
    std::string source;       // interface name or file path
    uint64_t received = 0;    // packets seen by this capture
    uint64_t kernel_drops = 0;  // pcap_stats ps_drop + ps_ifdrop
    uint64_t queue_drops = 0;   // dropped because the screen fell behind (still in the file)
    std::string file;         // the file being written ("" when not recording)
    uint64_t file_bytes = 0;  // bytes written to all files of this capture
    int files = 0;            // files written (rotation)
    std::string error;        // set when the capture or the recording stopped on an error
    std::string ended;        // why a capture ended by itself ("end of file", "stop after 1000 packets")
  };

  Capture() = default;
  ~Capture();
  Capture(const Capture&) = delete;
  Capture& operator=(const Capture&) = delete;

  // Returns "" on success, else a message for the person.
  std::string start(const Options& o);
  std::string open_file(const std::string& path);
  void stop();  // waits for the reader thread (at most ~0.2 s)

  bool running() const { return running_; }
  int linktype() const { return linktype_; }
  int snaplen() const { return snaplen_; }
  // Moves up to `max` new packets into `out`. UI thread.
  size_t take(std::vector<Arrival>& out, size_t max);
  Status status() const;

 private:
  void run_live(void* pcap, Options o);
  void run_demo(Options o);
  void run_file(void* pcap);
  void deliver(int64_t ts_us, const uint8_t* data, uint32_t caplen, uint32_t len);
  bool open_record_file(void* pcap_for_dump);
  void close_record();
  void record(const void* hdr, const uint8_t* data);
  void join();

  std::thread thread_;
  std::atomic<bool> stop_{false};
  // The live pcap handle while run_live() reads it: stop() breaks its wait. In immediate mode
  // libpcap 1.10 keeps polling an idle interface and pcap_next_ex() does not return on its own.
  std::atomic<void*> live_{nullptr};
  std::mutex live_mu_;
  std::atomic<bool> running_{false};
  int linktype_ = 1;
  int snaplen_ = 262144;
  uint64_t next_number_ = 1;

  mutable std::mutex mu_;
  std::deque<Arrival> queue_;
  Status status_;

  // Recording (reader thread only).
  void* dump_pcap_ = nullptr;  // pcap_t used to open the dump files
  void* dumper_ = nullptr;     // pcap_dumper_t
  std::string record_dir_, record_base_;
  uint64_t rotate_bytes_ = 0;
  uint64_t file_bytes_ = 0, total_file_bytes_ = 0;
  int file_index_ = 0;
  int64_t last_flush_us_ = 0;
};

// "eth0_2026-12-20_19-21-33" (no extension), safe as a file name on FAT/exFAT.
std::string capture_base_name(const std::string& iface, int64_t when_s);

// Writes packets to a classic .pcap file (what desktop Wireshark opens). `filter` picks packets
// (nullptr: all). Returns "" or an error.
class Filter;
std::string save_pcap(const std::string& path, int linktype, int snaplen, const PacketStore& store,
                      const Filter* filter, uint64_t* written = nullptr);

}  // namespace zeroshark::cap
