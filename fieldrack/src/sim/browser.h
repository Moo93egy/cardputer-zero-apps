#pragma once

#include <memory>
#include <string>
#include <vector>

#include "sim/profile.h"

namespace fieldrack::sim {

// Looks through what an OPC server offers. Blocking: use it on a worker thread, one call at a time.
struct BrowseItem {
  std::string id, name;
  bool folder = false;      // has something inside
  bool value = false;       // can become a signal
  bool writable = false;
  Type type = Type::F64;
  std::string text;         // its value now, or its data type when that isn't a number
};
class Browser {
 public:
  virtual ~Browser() = default;
  // Connects when needed. `id` "": the top. "" or what is wrong.
  virtual std::string open(const std::string& id, std::vector<BrowseItem>& out) = 0;
};
std::unique_ptr<Browser> make_browser(const Profile& p);  // nullptr: this role has none

}  // namespace fieldrack::sim
