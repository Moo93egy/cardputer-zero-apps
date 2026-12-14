#pragma once

#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "net/http.h"
#include "net/tls.h"
#include "pve/model.h"
#include "store/config.h"

namespace proxzero::pve {

using json = nlohmann::json;
using Params = std::vector<std::pair<std::string, std::string>>;

// What a password sign-in needs next.
struct LoginStep {
  bool signed_in = false;
  bool need_tfa = false;
  // Second factors the account offers (from the challenge): "totp", "recovery", "yubico", "webauthn", "u2f".
  std::vector<std::string> tfa_types;
};

// Talks to one Proxmox VE server over its REST API (/api2/json). Safe to call from several threads:
// the ticket is guarded by a mutex.
class Client {
 public:
  Client(net::Http& http, store::Server server);

  // A copy of the server with the current ticket (the app saves it so a restart needs no new sign-in).
  store::Server server() const;
  std::string base_url() const { return base_; }

  // --- TLS ---------------------------------------------------------------------------------------
  // Reads the server's certificate without trusting it (to show it to the person).
  Result<net::CertInfo> fetch_certificate();
  // Pins a certificate the person accepted.
  void trust(const net::CertInfo& cert);
  net::TlsPolicy tls() const;

  // --- Sign in -----------------------------------------------------------------------------------
  // Password sign-in. May ask for a second factor (need_tfa).
  Result<LoginStep> login(const std::string& password);
  // Sends the second factor: type is "totp", "recovery" or "yubico".
  Result<LoginStep> submit_tfa(const std::string& type, const std::string& code);
  // API tokens and saved tickets: checks they still work (GET /version). Value: "8.3.2".
  Result<std::string> check();
  // Renews the ticket when it is older than an hour (tickets last two hours). Cheap otherwise.
  void keep_alive();
  bool has_session() const;
  void forget_session();

  // Headers that sign a request (Cookie + CSRF, or the API token).
  std::vector<std::pair<std::string, std::string>> auth_headers(bool write) const;

  // --- Raw API -----------------------------------------------------------------------------------
  // path: "/nodes/pve1/status" (relative to /api2/json). Value: the "data" member.
  Result<json> get(const std::string& path, const Params& query = {});
  Result<json> post(const std::string& path, const Params& form = {});
  Result<json> put(const std::string& path, const Params& form = {});
  Result<json> del(const std::string& path, const Params& query = {});

  // --- Typed calls -------------------------------------------------------------------------------
  Result<std::string> version();
  Result<std::vector<Resource>> resources();
  Result<ClusterInfo> cluster_status();
  Result<NodeStatus> node_status(const std::string& node);
  Result<std::string> node_power(const std::string& node, const std::string& command);  // reboot, shutdown
  Result<GuestStatus> guest_status(const std::string& node, const std::string& type, int vmid);
  // start, stop, shutdown, reboot, reset (VM), suspend, resume. Value: the task's UPID.
  Result<std::string> guest_action(const std::string& node, const std::string& type, int vmid, const std::string& action,
                                   const Params& extra = {});
  Result<Pairs> guest_config(const std::string& node, const std::string& type, int vmid);
  Result<std::string> migrate(const std::string& node, const std::string& type, int vmid, const std::string& target,
                              bool online);
  Result<std::string> clone(const std::string& node, const std::string& type, int vmid, int newid,
                            const std::string& name, bool full);
  Result<int> next_free_id();
  Result<std::string> set_template(const std::string& node, const std::string& type, int vmid);
  Result<std::string> destroy(const std::string& node, const std::string& type, int vmid, bool purge);

  // Tasks of the cluster (node empty) or of one node, newest first. vmid 0: all.
  Result<std::vector<Task>> tasks(const std::string& node, int vmid, int limit, bool errors_only = false);
  Result<TaskLog> task_log(const std::string& node, const std::string& upid, int start, int limit);
  Result<Task> task_status(const std::string& node, const std::string& upid);
  Result<std::string> stop_task(const std::string& node, const std::string& upid);

  Result<std::vector<Snapshot>> snapshots(const std::string& node, const std::string& type, int vmid);
  Result<std::string> snapshot_create(const std::string& node, const std::string& type, int vmid, const std::string& name,
                                      const std::string& description, bool vmstate);
  Result<std::string> snapshot_rollback(const std::string& node, const std::string& type, int vmid, const std::string& name);
  Result<std::string> snapshot_delete(const std::string& node, const std::string& type, int vmid, const std::string& name);

  Result<std::vector<StorageInfo>> storages(const std::string& node, const std::string& content = "");
  Result<std::vector<Volume>> storage_content(const std::string& node, const std::string& storage,
                                              const std::string& content = "", int vmid = 0);
  Result<std::string> delete_volume(const std::string& node, const std::string& storage, const std::string& volid);
  // vzdump. mode: snapshot, suspend, stop. compress: zstd, lzo, gzip, 0.
  Result<std::string> backup(const std::string& node, int vmid, const std::string& storage, const std::string& mode,
                             const std::string& compress, const std::string& notes, bool protect);
  // Restores a backup onto vmid (a new id, or the same id with force to overwrite).
  Result<std::string> restore(const std::string& node, const std::string& type, int vmid, const std::string& volid,
                              const std::string& target_storage, bool force, bool start);

  // path: "nodes/pve1" or "nodes/pve1/qemu/100". timeframe: hour, day, week, month, year.
  Result<std::vector<RrdPoint>> rrd(const std::string& path, const std::string& timeframe, bool max);

  Result<std::vector<Service>> services(const std::string& node);
  Result<std::string> service_action(const std::string& node, const std::string& service, const std::string& action);
  Result<std::vector<Update>> updates(const std::string& node);
  Result<std::string> refresh_updates(const std::string& node);
  Result<std::vector<std::string>> syslog(const std::string& node, int limit);
  Result<std::vector<std::string>> cluster_log(int limit);

  // Console proxies. path: "nodes/pve1" (node shell), "nodes/pve1/lxc/101", "nodes/pve1/qemu/100" (serial).
  Result<ConsoleTicket> termproxy(const std::string& path);
  Result<ConsoleTicket> vncproxy(const std::string& path);
  // wss:// address of a console proxy.
  std::string console_url(const ConsoleTicket& t) const;

 private:
  Result<json> call(const std::string& method, const std::string& path, const Params& params);
  Result<LoginStep> take_ticket(const json& data);
  Error error_of(const net::HttpResponse& r) const;

  net::Http& http_;
  std::string base_;
  mutable std::mutex mutex_;
  store::Server server_;
  std::string user_;       // user@realm of the ticket
  std::string challenge_;  // TFA challenge ticket
};

std::string form_encode(const Params& params);
// Guest API path: "/nodes/pve1/qemu/100"
std::string guest_path(const std::string& node, const std::string& type, int vmid);
// Reads a number that Proxmox may send as a number or a string. def when missing or not a number.
double num(const json& j, const char* key, double def = 0);
std::string text(const json& j, const char* key, const std::string& def = "");

// Parsers (also used by tests).
std::vector<Resource> parse_resources(const json& data);
ClusterInfo parse_cluster_status(const json& data);
NodeStatus parse_node_status(const json& data);
GuestStatus parse_guest_status(const json& data);
std::vector<Task> parse_tasks(const json& data);
std::vector<Snapshot> parse_snapshots(const json& data);
std::vector<RrdPoint> parse_rrd(const json& data);
// The TFA kinds a challenge ticket offers ("PVE:user@pam:...::!tfa!{...}").
std::vector<std::string> tfa_types_of(const std::string& challenge_ticket);

}  // namespace proxzero::pve
