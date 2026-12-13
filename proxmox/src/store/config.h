#pragma once

#include <ctime>
#include <string>
#include <vector>

namespace proxzero::store {

// One Proxmox VE server (or cluster: any node of it).
struct Server {
  enum class Auth { Password = 0, Token = 1 };
  std::string id;
  std::string name;      // shown in the list; empty: the host
  std::string host;      // "192.168.1.10", "pve.lan:8006" or a full https:// URL
  Auth auth = Auth::Password;
  std::string username = "root";
  std::string realm = "pam";  // pam, pve, or an LDAP/AD/OpenID realm id
  bool remember_password = false;
  std::string password;       // only kept when remember_password is on
  std::string token_id;       // user@realm!tokenname
  std::string token_secret;   // UUID
  // A certificate the person accepted (self-signed): its key pin and fingerprint.
  std::string pin;
  std::string fingerprint;
  // The last ticket (password sign-in), so starting the app again within 2 hours needs no new sign in
  // (and no new 2FA code).
  std::string ticket;
  std::string csrf;
  long long ticket_time = 0;

  // "https://host:8006"
  std::string base_url() const;
  std::string display_name() const;
  // user@realm (password sign-in) or the token id.
  std::string user_id() const;
};

struct Config {
  std::vector<Server> servers;
  std::string last_server;     // id; opened by itself at start
  int refresh_s = 5;           // how often lists and status pages update
  bool confirm_actions = true; // ask before Stop, Reset, Reboot, Shutdown, Delete, Rollback
  bool clock_24h = true;
  bool show_templates = false;

  Server* find(const std::string& id);
  const Server* find(const std::string& id) const;
};

// $PROXZERO_HOME, else $HOME/.config/proxzero, else the home of the user, else /tmp/proxzero. Created if missing.
std::string config_dir();

// A missing file gives defaults; a damaged one gives defaults and sets `damaged`.
Config load(const std::string& dir, bool* damaged);
// Atomic write, mode 0600 (it holds secrets).
bool save(const std::string& dir, const Config& c);

std::string new_id();

}  // namespace proxzero::store
