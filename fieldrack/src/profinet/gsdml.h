#pragma once

#include <string>
#include <vector>

#include "sim/profile.h"

// GSDML: the XML file that describes a PROFINET device to a controller. FieldRack writes one for
// its own device role and reads other makers' files for its controller role.
namespace fieldrack::profinet {

constexpr uint32_t kDapIdent = 1;  // the head module in slot 0

// The modules FieldRack's device offers: inputs, outputs or both, of 1 to 64 bytes.
const std::vector<sim::PnModule>& catalog();
bool catalog_module(uint32_t ident, sim::PnModule& m);

std::string own_gsdml();
std::string own_gsdml_name();  // "GSDML-V2.4-FieldRack-Simulator-20261225.xml"

struct GsdModule {
  sim::PnModule module;
  std::vector<sim::Signal> points;  // a signal for each data item, named as in the file
  std::string order;
  std::vector<int> allowed, fixed;  // slots
  std::string unsupported;          // why it can't be used ("PROFIsafe")
};
struct GsdHead {                    // a device access point: one variant of the device
  std::string name, order;
  sim::PnStation station;           // only slot 0 filled in
  std::vector<int> slots;           // the slots modules can go in
  std::vector<GsdModule> modules;
};
struct Gsdml {
  std::string vendor_name, info;
  std::vector<GsdHead> heads;
};
// Signals for the modules a controller configuration plugs, from the data items in the file.
std::vector<sim::Signal> signals_for(const GsdHead& h, const std::vector<sim::PnModule>& plugged);
bool parse_gsdml(const std::string& xml, Gsdml& g, std::string& error);

}  // namespace fieldrack::profinet
