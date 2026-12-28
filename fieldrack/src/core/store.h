#pragma once

#include <string>
#include <vector>

#include "sim/profile.h"

// The saved configurations: one JSON file each in ~/FieldRack/configs, so they can be copied,
// shared and edited on a computer.
namespace fieldrack::store {

struct Entry {
  std::string path;
  sim::Profile profile;
  std::string error;  // why the file can't be used
};

std::string config_dir();                 // $FIELDRACK_HOME/configs or ~/FieldRack/configs
std::vector<Entry> list();                // by name
std::string save(Entry& e);               // "" or the error; gives a new entry its file name
bool remove(const Entry& e);
// "Tank", "Tank 2", "Tank 3": a name no other configuration has.
std::string free_name(const std::string& wanted, const std::vector<Entry>& all);

}  // namespace fieldrack::store
