#pragma once

#include <string>
#include <vector>

namespace portalpass {

// Makes text safe for a report the person carries home. It removes the secrets it is given, every
// value in a URL query, session ids in paths, long random-looking tokens and half of each hardware address.
class Redactor {
 public:
  void add_secret(const std::string& s);  // a user name, id or password that was typed
  std::string text(const std::string& s) const;
  std::string url(const std::string& s) const;  // "https://h/login?mac=<17>&token=<32>"

 private:
  std::vector<std::string> secrets_;
};

// "AA:BB:CC:DD:EE:FF" becomes "AA:BB:CC:xx:xx:xx" (also with '-').
std::string mask_macs(const std::string& s);

}  // namespace portalpass
