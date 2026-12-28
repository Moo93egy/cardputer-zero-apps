#pragma once

#include <map>
#include <string>
#include <vector>

namespace portalpass::store {

// A saved sign-in. It is only offered on the same Wi-Fi name, for a form that is sent to the same address.
struct Login {
  std::string network;                        // Wi-Fi name
  std::string origin;                         // "https://portal.example:8443", where the form goes
  std::map<std::string, std::string> values;  // field name -> value, as typed
  bool automatic = false;                     // send it without asking (encrypted portals only)
};

struct Config {
  std::vector<Login> logins;
  std::map<std::string, std::string> pins;  // "host:port" -> key of a certificate the person accepted
  bool phone_page = false;                  // ask portals for their phone page
  int zoom = 75;                            // percent, full browser

  Login* find(const std::string& network, const std::string& origin);
};

// $PORTALPASS_HOME, else ~/.config/portalpass, else /tmp/portalpass. Created if missing.
std::string config_dir();
// ~/PortalPass, where reports go ($PORTALPASS_HOME/reports in tests). Created if missing.
std::string reports_dir();

// A missing file gives defaults; a damaged one gives defaults and sets `damaged`.
Config load(const std::string& dir, bool* damaged);
// Atomic, readable only by this user (it holds passwords).
bool save(const std::string& dir, const Config& c);
bool write_private(const std::string& path, const std::string& text);
// Keeps the newest `keep` reports.
void prune_reports(const std::string& dir, size_t keep);

}  // namespace portalpass::store
