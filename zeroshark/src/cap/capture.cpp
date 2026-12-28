#include "cap/capture.h"

#include <pcap/pcap.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <ctime>

#include "cap/demo.h"
#include "cap/filter.h"
#include "core/log.h"

namespace zeroshark::cap {

namespace {

constexpr size_t kMaxQueue = 20000;

int64_t now_us() {
  timeval tv{};
  gettimeofday(&tv, nullptr);
  return static_cast<int64_t>(tv.tv_sec) * 1000000 + tv.tv_usec;
}

pcap_t* P(void* p) { return static_cast<pcap_t*>(p); }
pcap_dumper_t* D(void* p) { return static_cast<pcap_dumper_t*>(p); }

std::string permission_help() {
  return "No permission to capture. Reinstall ZeroShark, or run once over SSH: "
         "sudo setcap cap_net_raw,cap_net_admin=eip /usr/share/APPLaunch/bin/zeroshark";
}

}  // namespace

std::string capture_base_name(const std::string& iface, int64_t when_s) {
  std::string name;
  for (char c : iface) name += (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') ? c : '_';
  if (name.empty()) name = "capture";
  const time_t t = static_cast<time_t>(when_s);
  tm lt{};
  localtime_r(&t, &lt);
  char buf[40];
  strftime(buf, sizeof buf, "_%Y-%m-%d_%H-%M-%S", &lt);
  return name + buf;
}

Capture::~Capture() { stop(); }

void Capture::join() {
  if (thread_.joinable()) thread_.join();
}

void Capture::stop() {
  stop_ = true;
  {
    std::lock_guard<std::mutex> lk(live_mu_);
    if (void* p = live_.load()) pcap_breakloop(P(p));
  }
  join();
  stop_ = false;
  running_ = false;
  std::lock_guard<std::mutex> lk(mu_);
  status_.running = false;
}

std::string Capture::start(const Options& o) {
  stop();
  {
    std::lock_guard<std::mutex> lk(mu_);
    queue_.clear();
    status_ = Status();
    status_.source = o.iface;
    status_.live = true;
  }
  next_number_ = 1;
  snaplen_ = o.snaplen > 0 ? o.snaplen : 262144;
  record_dir_ = o.record_dir;
  rotate_bytes_ = o.rotate_bytes;
  file_bytes_ = total_file_bytes_ = 0;
  file_index_ = 0;
  record_base_ = capture_base_name(o.iface, now_us() / 1000000);

  if (o.iface == kDemoInterface) {
    linktype_ = DLT_EN10MB;
    Filter f;
    std::string err;
    if (!f.compile(o.filter, linktype_, err)) return "Capture filter: " + err;
    if (!record_dir_.empty()) {
      pcap_t* dead = pcap_open_dead(DLT_EN10MB, snaplen_);
      dump_pcap_ = dead;
      if (!open_record_file(dead)) {
        std::string e = status().error;
        pcap_close(dead);
        dump_pcap_ = nullptr;
        return e;
      }
    }
    running_ = true;
    {
      std::lock_guard<std::mutex> lk(mu_);
      status_.running = true;
    }
    thread_ = std::thread([this, o] { run_demo(o); });
    return {};
  }

  char errbuf[PCAP_ERRBUF_SIZE] = {0};
  pcap_t* p = pcap_create(o.iface.c_str(), errbuf);
  if (!p) return std::string("Cannot open ") + o.iface + ": " + errbuf;
  pcap_set_snaplen(p, snaplen_);
  pcap_set_promisc(p, o.promiscuous ? 1 : 0);
  pcap_set_timeout(p, 100);
  pcap_set_immediate_mode(p, 1);
  pcap_set_buffer_size(p, 4 * 1024 * 1024);
  const int rc = pcap_activate(p);
  if (rc < 0) {
    std::string msg;
    if (rc == PCAP_ERROR_PERM_DENIED || rc == PCAP_ERROR_PROMISC_PERM_DENIED) msg = permission_help();
    else if (rc == PCAP_ERROR_NO_SUCH_DEVICE) msg = "Interface " + o.iface + " is gone (cable or adapter unplugged?)";
    else if (rc == PCAP_ERROR_IFACE_NOT_UP) msg = "Interface " + o.iface + " is down";
    else msg = std::string("Cannot start capture on ") + o.iface + ": " + pcap_geterr(p);
    pcap_close(p);
    return msg;
  }
  if (rc > 0) log::warn("pcap_activate warning on %s: %s", o.iface.c_str(), pcap_geterr(p));
  linktype_ = pcap_datalink(p);
  if (!o.filter.empty()) {
    Filter f;
    std::string err;
    if (!f.compile(o.filter, linktype_, err)) {
      pcap_close(p);
      return "Capture filter: " + err;
    }
    if (pcap_setfilter(p, const_cast<bpf_program*>(f.program())) != 0) {
      std::string e = pcap_geterr(p);
      pcap_close(p);
      return "Capture filter: " + e;
    }
  }
  if (!record_dir_.empty()) {
    dump_pcap_ = p;
    if (!open_record_file(p)) {
      std::string e = status().error;
      pcap_close(p);
      dump_pcap_ = nullptr;
      return e;
    }
  }
  log::info("capture started on %s (linktype %d, filter '%s')", o.iface.c_str(), linktype_, o.filter.c_str());
  running_ = true;
  {
    std::lock_guard<std::mutex> lk(mu_);
    status_.running = true;
  }
  thread_ = std::thread([this, p, o] { run_live(p, o); });
  return {};
}

std::string Capture::open_file(const std::string& path) {
  stop();
  {
    std::lock_guard<std::mutex> lk(mu_);
    queue_.clear();
    status_ = Status();
    status_.source = path;
    status_.live = false;
  }
  next_number_ = 1;
  record_dir_.clear();
  char errbuf[PCAP_ERRBUF_SIZE] = {0};
  pcap_t* p = pcap_open_offline(path.c_str(), errbuf);
  if (!p) return std::string("Cannot open the file: ") + errbuf;
  linktype_ = pcap_datalink(p);
  snaplen_ = pcap_snapshot(p);
  running_ = true;
  {
    std::lock_guard<std::mutex> lk(mu_);
    status_.running = true;
  }
  thread_ = std::thread([this, p] { run_file(p); });
  return {};
}

bool Capture::open_record_file(void* pcap_for_dump) {
  ++file_index_;
  std::string name = record_base_;
  if (rotate_bytes_ > 0) {
    char n[16];
    snprintf(n, sizeof n, "_%03d", file_index_);
    name += n;
  }
  const std::string path = record_dir_ + "/" + name + ".pcap";
  mkdir(record_dir_.c_str(), 0755);
  pcap_dumper_t* d = pcap_dump_open(P(pcap_for_dump), path.c_str());
  std::lock_guard<std::mutex> lk(mu_);
  if (!d) {
    status_.error = "Cannot write " + path + ": " + pcap_geterr(P(pcap_for_dump));
    log::error("%s", status_.error.c_str());
    return false;
  }
  dumper_ = d;
  file_bytes_ = 24;  // the pcap file header
  total_file_bytes_ += 24;
  status_.file = path;
  status_.files = file_index_;
  status_.file_bytes = total_file_bytes_;
  log::info("recording to %s", path.c_str());
  return true;
}

void Capture::close_record() {
  if (dumper_) {
    pcap_dump_flush(D(dumper_));
    pcap_dump_close(D(dumper_));
    // Make sure the data is on the card or drive before someone pulls it out.
    sync();
  }
  dumper_ = nullptr;
}

void Capture::record(const void* hdr, const uint8_t* data) {
  if (!dumper_) return;
  const auto* h = static_cast<const pcap_pkthdr*>(hdr);
  pcap_dump(static_cast<u_char*>(dumper_), h, data);
  file_bytes_ += 16 + h->caplen;
  total_file_bytes_ += 16 + h->caplen;
  const int64_t now = now_us();
  bool failed = false;
  if (now - last_flush_us_ > 1000000) {
    last_flush_us_ = now;
    failed = pcap_dump_flush(D(dumper_)) != 0;
  }
  if (failed) {
    const int e = errno;
    pcap_dump_close(D(dumper_));
    dumper_ = nullptr;
    std::lock_guard<std::mutex> lk(mu_);
    status_.error = std::string("Recording stopped: ") +
                    (e == ENOSPC ? "the drive is full" : e == EIO || e == ENODEV ? "the drive was removed" : strerror(e)) +
                    ". Packets on screen are kept.";
    log::error("%s", status_.error.c_str());
    return;
  }
  {
    std::lock_guard<std::mutex> lk(mu_);
    status_.file_bytes = total_file_bytes_;
  }
  if (rotate_bytes_ > 0 && file_bytes_ >= rotate_bytes_) {
    pcap_dump_flush(D(dumper_));
    pcap_dump_close(D(dumper_));
    dumper_ = nullptr;
    open_record_file(dump_pcap_);
  }
}

void Capture::deliver(int64_t ts_us, const uint8_t* data, uint32_t caplen, uint32_t len) {
  Arrival a;
  a.packet = make_packet(next_number_++, ts_us, data, caplen, len, linktype_, &a.summary);
  std::lock_guard<std::mutex> lk(mu_);
  ++status_.received;
  if (queue_.size() >= kMaxQueue) {
    ++status_.queue_drops;
    return;
  }
  queue_.push_back(std::move(a));
}

void Capture::run_live(void* pv, Options o) {
  pcap_t* p = P(pv);
  live_ = pv;
  if (stop_) pcap_breakloop(p);  // stop() came before live_ was set
  const int64_t started = now_us();
  uint64_t count = 0;
  std::string ended;
  while (!stop_) {
    pcap_pkthdr* h = nullptr;
    const u_char* data = nullptr;
    const int rc = pcap_next_ex(p, &h, &data);
    if (rc == 1) {
      record(h, data);
      deliver(static_cast<int64_t>(h->ts.tv_sec) * 1000000 + h->ts.tv_usec, data, h->caplen, h->len);
      ++count;
      if (o.stop_after_packets && count >= o.stop_after_packets) {
        ended = "Stopped after " + std::to_string(count) + " packets";
        break;
      }
    } else if (rc == 0) {
      // timeout: check the time limit and the statistics
    } else if (rc == PCAP_ERROR_BREAK) {
      break;  // stop()
    } else {
      std::lock_guard<std::mutex> lk(mu_);
      status_.error = std::string("Capture stopped: ") + (rc == PCAP_ERROR ? pcap_geterr(p) : "end of data") +
                      " (cable unplugged or interface removed?)";
      log::error("%s", status_.error.c_str());
      break;
    }
    if (o.stop_after_seconds && now_us() - started >= int64_t(o.stop_after_seconds) * 1000000) {
      ended = "Stopped after " + std::to_string(o.stop_after_seconds) + " s";
      break;
    }
    static thread_local int64_t last_stats = 0;
    const int64_t n = now_us();
    if (n - last_stats > 500000) {
      last_stats = n;
      pcap_stat st{};
      if (pcap_stats(p, &st) == 0) {
        std::lock_guard<std::mutex> lk(mu_);
        status_.kernel_drops = st.ps_drop + st.ps_ifdrop;
      }
    }
  }
  close_record();
  {
    std::lock_guard<std::mutex> lk(live_mu_);
    live_ = nullptr;
    pcap_close(p);
  }
  dump_pcap_ = nullptr;
  std::lock_guard<std::mutex> lk(mu_);
  status_.running = false;
  if (!ended.empty()) status_.ended = ended;
  running_ = false;
}

void Capture::run_demo(Options o) {
  Filter f;
  std::string err;
  f.compile(o.filter, linktype_, err);
  const int64_t started = now_us();
  int64_t next = started;
  uint64_t i = 0, count = 0;
  std::string ended;
  while (!stop_) {
    demo::Frame fr = demo::frame(i++);
    next += fr.gap_us;
    while (!stop_ && now_us() < next) usleep(static_cast<useconds_t>(std::min<int64_t>(20000, next - now_us())));
    if (stop_) break;
    const int64_t ts = now_us();
    const uint32_t len = static_cast<uint32_t>(fr.data.size());
    const uint32_t caplen = std::min<uint32_t>(len, static_cast<uint32_t>(snaplen_));
    Packet probe;
    probe.data.assign(fr.data.begin(), fr.data.begin() + caplen);
    probe.len = len;
    if (!f.match(probe)) continue;
    pcap_pkthdr h{};
    h.ts.tv_sec = static_cast<time_t>(ts / 1000000);
    h.ts.tv_usec = static_cast<suseconds_t>(ts % 1000000);
    h.caplen = caplen;
    h.len = len;
    record(&h, fr.data.data());
    deliver(ts, fr.data.data(), caplen, len);
    ++count;
    if (o.stop_after_packets && count >= o.stop_after_packets) {
      ended = "Stopped after " + std::to_string(count) + " packets";
      break;
    }
    if (o.stop_after_seconds && now_us() - started >= int64_t(o.stop_after_seconds) * 1000000) {
      ended = "Stopped after " + std::to_string(o.stop_after_seconds) + " s";
      break;
    }
  }
  close_record();
  if (dump_pcap_) pcap_close(P(dump_pcap_));
  dump_pcap_ = nullptr;
  std::lock_guard<std::mutex> lk(mu_);
  status_.running = false;
  if (!ended.empty()) status_.ended = ended;
  running_ = false;
}

void Capture::run_file(void* pv) {
  pcap_t* p = P(pv);
  std::string ended = "End of file";
  while (!stop_) {
    {
      // Let the screen catch up instead of filling memory.
      std::unique_lock<std::mutex> lk(mu_);
      if (queue_.size() > kMaxQueue / 2) {
        lk.unlock();
        usleep(5000);
        continue;
      }
    }
    pcap_pkthdr* h = nullptr;
    const u_char* data = nullptr;
    const int rc = pcap_next_ex(p, &h, &data);
    if (rc == 1) {
      deliver(static_cast<int64_t>(h->ts.tv_sec) * 1000000 + h->ts.tv_usec, data, h->caplen, h->len);
    } else {
      if (rc == PCAP_ERROR) {
        std::lock_guard<std::mutex> lk(mu_);
        status_.error = std::string("The file is damaged or cut short: ") + pcap_geterr(p);
      }
      break;
    }
  }
  pcap_close(p);
  std::lock_guard<std::mutex> lk(mu_);
  status_.running = false;
  status_.ended = ended;
  running_ = false;
}

size_t Capture::take(std::vector<Arrival>& out, size_t max) {
  std::lock_guard<std::mutex> lk(mu_);
  size_t n = 0;
  while (n < max && !queue_.empty()) {
    out.push_back(std::move(queue_.front()));
    queue_.pop_front();
    ++n;
  }
  return n;
}

Capture::Status Capture::status() const {
  std::lock_guard<std::mutex> lk(mu_);
  return status_;
}

std::string save_pcap(const std::string& path, int linktype, int snaplen, const PacketStore& store, const Filter* filter,
                      uint64_t* written) {
  pcap_t* dead = pcap_open_dead(linktype, snaplen > 0 ? snaplen : 262144);
  if (!dead) return "cannot create the file";
  pcap_dumper_t* d = pcap_dump_open(dead, path.c_str());
  if (!d) {
    std::string e = pcap_geterr(dead);
    pcap_close(dead);
    return e;
  }
  uint64_t n = 0;
  for (size_t i = 0; i < store.size(); ++i) {
    const Packet& p = store.at(i);
    if (filter && !filter->match(p)) continue;
    pcap_pkthdr h{};
    h.ts.tv_sec = static_cast<time_t>(p.ts_us / 1000000);
    h.ts.tv_usec = static_cast<suseconds_t>(p.ts_us % 1000000);
    h.caplen = static_cast<bpf_u_int32>(p.data.size());
    h.len = p.len;
    pcap_dump(reinterpret_cast<u_char*>(d), &h, p.data.data());
    ++n;
  }
  const bool flush_failed = pcap_dump_flush(d) != 0;
  const int e = errno;
  pcap_dump_close(d);
  pcap_close(dead);
  sync();
  if (flush_failed) return e == ENOSPC ? "the drive is full" : strerror(e);
  if (written) *written = n;
  return {};
}

}  // namespace zeroshark::cap
