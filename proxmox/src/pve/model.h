#pragma once

#include <cmath>
#include <limits>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

namespace proxzero::pve {

enum class ErrorKind {
  None,
  Network,     // no answer
  Untrusted,   // TLS certificate not trusted (self-signed, or another key than the pinned one)
  Auth,        // 401: wrong password, expired ticket, bad token
  Permission,  // 403
  NotFound,    // 404, 501
  Server,      // any other error answer; message has Proxmox's text
  Parse,       // not the JSON we expect
};

struct Error {
  ErrorKind kind = ErrorKind::None;
  std::string message;
  int status = 0;
  bool pin_changed = false;  // Untrusted: the server shows another certificate than the one accepted
};

template <typename T>
struct Result {
  T value{};
  Error error;
  bool ok() const { return error.kind == ErrorKind::None; }
  static Result fail(Error e) {
    Result r;
    r.error = std::move(e);
    return r;
  }
  static Result of(T v) {
    Result r;
    r.value = std::move(v);
    return r;
  }
};

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// One line of /cluster/resources.
struct Resource {
  std::string id;      // "qemu/100", "lxc/101", "node/pve1", "storage/pve1/local"
  std::string type;    // node, qemu, lxc, storage, pool, sdn
  std::string node;
  std::string name;    // guest name or node name
  std::string status;  // running, stopped, paused, online, offline, available, unknown
  std::string storage;
  std::string plugintype;  // storage type (dir, lvmthin, zfspool, pbs, ...)
  std::string content;     // storage content types
  std::string pool;
  std::string tags;        // "a;b;c"
  std::string lock;        // backup, snapshot, migrate, ...
  std::string hastate;
  int vmid = 0;
  bool is_template = false;
  bool shared = false;
  double cpu = 0, maxcpu = 0, mem = 0, maxmem = 0, disk = 0, maxdisk = 0;
  double netin = 0, netout = 0, diskread = 0, diskwrite = 0;
  long long uptime = 0;

  bool is_guest() const { return type == "qemu" || type == "lxc"; }
  bool running() const { return status == "running"; }
  // "VM" or "CT"
  const char* kind_short() const { return type == "lxc" ? "CT" : "VM"; }
};

struct ClusterNode {
  std::string name;
  std::string ip;
  bool online = false;
  bool local = false;
  int nodeid = 0;
};

struct ClusterInfo {
  bool is_cluster = false;
  std::string name;  // cluster name, or the node name for a single node
  bool quorate = true;
  int version = 0;
  std::vector<ClusterNode> nodes;
};

struct NodeStatus {
  double cpu = 0;  // 0..1
  int cpus = 0;
  int sockets = 0;
  std::string cpu_model;
  double loadavg[3] = {0, 0, 0};
  double iowait = 0;
  double mem_used = 0, mem_total = 0;
  double swap_used = 0, swap_total = 0;
  double root_used = 0, root_total = 0;
  long long uptime = 0;
  std::string kernel;
  std::string pve_version;
  std::string boot_mode;
};

struct GuestStatus {
  std::string type;  // qemu, lxc
  std::string node;
  int vmid = 0;
  std::string name;
  std::string status;     // running, stopped
  std::string qmpstatus;  // running, paused, prelaunch, suspended (VM)
  std::string lock;
  std::string tags;
  std::string ha_state;
  bool agent = false;     // QEMU guest agent enabled
  bool is_template = false;
  int cpus = 0;
  double cpu = 0, mem = 0, maxmem = 0, disk = 0, maxdisk = 0, swap = 0, maxswap = 0;
  double netin = 0, netout = 0, diskread = 0, diskwrite = 0;
  long long uptime = 0;
  long long pid = 0;
  std::string running_machine;  // VM: machine type
  bool paused() const { return qmpstatus == "paused" || qmpstatus == "suspended" || status == "paused"; }
  bool running() const { return status == "running"; }
};

struct Task {
  std::string upid;
  std::string node;
  std::string type;    // qmstart, vzdump, ...
  std::string id;      // vmid or other object
  std::string user;
  std::string status;  // empty while running; "OK", "WARNINGS: 1" or an error text when done
  long long start = 0;
  long long end = 0;
  bool running() const { return status.empty() || status == "running"; }
  bool failed() const { return !running() && status != "OK" && status.rfind("WARNINGS", 0) != 0; }
};

struct TaskLog {
  std::vector<std::string> lines;
  int total = 0;
  std::string status;      // running, stopped
  std::string exitstatus;  // OK or the error
};

struct Snapshot {
  std::string name;
  std::string description;
  std::string parent;
  long long time = 0;
  bool vmstate = false;  // VM: with RAM
  bool current() const { return name == "current"; }
};

struct StorageInfo {
  std::string storage;
  std::string type;
  std::string content;  // "images,rootdir,backup,iso,vztmpl,snippets"
  bool active = true;
  bool enabled = true;
  bool shared = false;
  double used = 0, total = 0, avail = 0;
  bool has(const std::string& c) const;
};

struct Volume {
  std::string volid;    // "local:backup/vzdump-qemu-100-2026_12_01-03_00_01.vma.zst"
  std::string content;  // backup, iso, vztmpl, images, rootdir, snippets, import
  std::string format;
  std::string notes;
  double size = 0;
  long long ctime = 0;
  int vmid = 0;
  bool is_protected = false;
  std::string verification;  // PBS: ok, failed, none
  // The part after "storage:" without the folder ("vzdump-qemu-100-....vma.zst").
  std::string short_name() const;
};

// One sample of /rrddata. Missing values are NaN.
struct RrdPoint {
  long long time = 0;
  double cpu = kNaN, maxcpu = kNaN;
  double mem = kNaN, maxmem = kNaN;
  double netin = kNaN, netout = kNaN;
  double diskread = kNaN, diskwrite = kNaN;
  double loadavg = kNaN, iowait = kNaN;     // nodes
  double swapused = kNaN, rootused = kNaN;  // nodes
};

struct Service {
  std::string name;
  std::string description;
  std::string state;        // running, stopped
  std::string unit_state;   // enabled, disabled, masked
};

struct Update {
  std::string package;
  std::string old_version;
  std::string version;
  std::string title;
};

// A key = value list (guest config, DNS, ...), in the server's order.
using Pairs = std::vector<std::pair<std::string, std::string>>;

// What a console proxy hands back.
struct ConsoleTicket {
  int port = 0;
  std::string ticket;
  std::string user;
  std::string upid;
  std::string password;  // VNC: password for VNC authentication (generate-password)
  std::string path;      // the API path the proxy belongs to, e.g. "nodes/pve1/lxc/101"
};

// Parses a UPID "UPID:node:pid:pstart:starttime:type:id:user@realm:".
bool parse_upid(const std::string& upid, Task& out);

// Human names for task types ("qmstart" -> "VM start"), like the web UI's task list.
std::string task_title(const Task& t);

}  // namespace proxzero::pve
